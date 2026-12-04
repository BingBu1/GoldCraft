param([switch]$CsOnly)
$script:updateServerRoles = [ordered]@{cs='cs/hlds.exe'}
if (!$CsOnly) { $script:updateServerRoles['minecraft']='runtime/java/bin/java.exe' }
# Shared by server patch installers. Uses the existing package's graceful
# stop/start scripts; never kills a game or guesses a process by name alone.
function Get-UpdateProcesses([string]$Root) {
    $games = @(foreach ($image in $script:updateServerRoles.Values) { Under $Root $image })
    $scripts=Under $Root 'scripts'
    $hosts=@('Run-Server.ps1','Start-Servers.ps1','Start-Scenario.ps1','Stop-Servers.ps1','Send-Console.ps1')
    $processNames = @('powershell.exe','pwsh.exe') + @($games | ForEach-Object { [IO.Path]::GetFileName($_) })
    $filter = ($processNames | ForEach-Object { "Name='$_'" }) -join ' OR '
    foreach($p in Get-CimInstance Win32_Process -Filter $filter -Property ProcessId,ParentProcessId,Name,ExecutablePath,CommandLine){
        if($p.ProcessId -eq $PID){continue}
        if($p.ExecutablePath -in $games){$p;continue}
        if($p.Name -notin @('powershell.exe','pwsh.exe')){continue}
        # Match the script actually executed by -File. A path supplied to an
        # operator's status tool or to the updater itself is just an argument.
        if($p.CommandLine -notmatch '(?i)\s-(?:File|f)\s+(?:"([^"]+)"|(\S+))'){continue}
        $entry=$Matches[1]
        if(!$entry){$entry=$Matches[2]}
        if([IO.Path]::GetDirectoryName($entry) -eq $scripts -and [IO.Path]::GetFileName($entry) -in $hosts){$p}
    }
}
function Assert-UpdateStopped([string]$Root) {
    $running=@(Get-UpdateProcesses $Root)
    if($running.Count){throw "Server process or supervisor is still running (PID $($running.ProcessId -join ', '))."}
}
function Get-UpdateRole([string]$Root,[string]$Role) {
    $path=Under $Root ('.state/'+$Role+'.json')
    if(!(Test-Path -LiteralPath $path -PathType Leaf)){return $null}
    $record=Text $path|ConvertFrom-Json
    if($record.role -cne $Role -or $record.runId -cnotmatch '^[a-f0-9]{24}$' -or
       $record.startTicks -notmatch '^\d+$' -or $record.pid -le 0){throw "Invalid $Role process record; no process was stopped."}
    $process=Get-Process -Id $record.pid -ErrorAction SilentlyContinue
    if(!$process){return $null}
    try {
        $started=$process.StartTime
        if(!$started){
            if($process.HasExited){return $null}
            throw "Cannot verify the start time of the recorded $Role process."
        }
        if($started.ToUniversalTime().Ticks.ToString() -cne [string]$record.startTicks){return $null}
        $expected=Under $Root $script:updateServerRoles[$Role]
        if(!$process.Path -or ![string]::Equals((Plain $process.Path),$expected,[StringComparison]::OrdinalIgnoreCase)){
            throw "Unexpected $Role executable; no process was stopped."
        }
        return $record
    }finally{$process.Dispose()}
}
function Invoke-UpdateServerScript([string]$Root,[string]$Name,[int]$TimeoutSeconds,[switch]$Hidden,[switch]$Diagnostics) {
    $path=Under $Root ('scripts/'+$Name)
    if(!(Test-Path -LiteralPath $path -PathType Leaf)){throw "Missing original server script: scripts/$Name"}
    $shell=Join-Path $env:SystemRoot 'System32/WindowsPowerShell/v1.0/powershell.exe'
    $arguments='-NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass -File "'+$path+'"'
    if($Hidden){$arguments+=' -Hidden'}
    if($Diagnostics){$arguments+=' -Diagnostics'}
    # File redirection cannot keep the updater waiting on a pipe inherited by a
    # long-lived server supervisor. Two fixed log pairs replace previous runs.
    $stdout=Under $Root ('.bingsang-current-update/'+$Name+'.out.log')
    $stderr=Under $Root ('.bingsang-current-update/'+$Name+'.err.log')
    $process=Start-Process -FilePath $shell -ArgumentList $arguments -WorkingDirectory $Root -WindowStyle Hidden `
        -RedirectStandardOutput $stdout -RedirectStandardError $stderr -PassThru
    try {
        # WinPS 5.1 can otherwise release its cached process handle before
        # ExitCode is read for a fast helper; retain it before waiting.
        $null=$process.Handle
        $watch=[Diagnostics.Stopwatch]::StartNew();$nextMessage=10
        while(!$process.WaitForExit(250)){
            if($watch.Elapsed.TotalSeconds -ge $TimeoutSeconds){
                throw "$Name timed out. Update stopped; no server process was forcibly killed. Inspect the original consoles before retrying."
            }
            if($watch.Elapsed.TotalSeconds -ge $nextMessage){Write-Host "Waiting for $Name...";$nextMessage+=10}
        }
        $exitCode=$process.ExitCode
        if($null -eq $exitCode -or $exitCode -ne 0){
            # Original startup errors may contain local addresses. Keep them in
            # the operator console, never in a distributable package receipt.
            foreach($log in @($stdout,$stderr)){
                try{
                    $stream=[IO.File]::Open($log,'Open','Read','ReadWrite')
                    $reader=New-Object IO.StreamReader($stream,[Console]::OutputEncoding,$true)
                    try{$output=$reader.ReadToEnd();if($output){Write-Host $output.TrimEnd()}}
                    finally{$reader.Dispose()}
                }catch [IO.IOException]{Write-Host "Startup diagnostics: $log"}
            }
            throw "$Name failed with exit code $exitCode."
        }
    }finally{$process.Dispose()}
}
function Begin-ServerUpdate([string]$Root,[switch]$NoRestart) {
    $context=[pscustomobject]@{Root=$Root;Roles=@();Gate=$null;StartupGate=$null;NoRestart=[bool]$NoRestart;Hidden=$false;Diagnostics=$false}
    $stopCompleted=$false
    try {
        $folder=Under $Root '.bingsang-current-update'
        [IO.Directory]::CreateDirectory($folder)|Out-Null
        $context.Gate=[IO.File]::Open((Under $folder 'automatic-operation.lock'),'OpenOrCreate','ReadWrite','None')
        $state=Under $Root '.state'
        [IO.Directory]::CreateDirectory($state)|Out-Null
        $context.StartupGate=[IO.File]::Open((Under $state 'startup.lock'),'OpenOrCreate','ReadWrite','None')
        foreach($role in $script:updateServerRoles.Keys){
            $record=Get-UpdateRole $Root $role
            if($record){$context.Roles+=@([pscustomobject]@{Name=$role;Before=$record})}
        }
        $processes=@(Get-UpdateProcesses $Root)
        if(!$context.Roles.Count){
            if($processes.Count){throw 'Unmanaged server or supervisor is running. No process was stopped; use its original shutdown command.'}
            return $context
        }
        foreach($name in @('Stop-Servers.ps1','Start-Servers.ps1')){
            if(!(Test-Path -LiteralPath (Under $Root ('scripts/'+$name)) -PathType Leaf)){throw "Missing original scripts/$name; cannot automatically restart safely."}
        }
        $parents=@(foreach($record in $context.Roles){
            $game=$processes|Where-Object {$_.ProcessId -eq $record.Before.pid}
            if(!$game){throw 'Server identity changed before shutdown'}
            $processes|Where-Object {$_.ProcessId -eq $game.ParentProcessId}
        })
        if($parents.Count -eq $context.Roles.Count){
            $context.Hidden=@($parents|Where-Object {$_.CommandLine -notmatch '(?i)\s-Hidden(?=\s|$)'}).Count -eq 0
            $context.Diagnostics=@($parents|Where-Object {$_.CommandLine -match '(?i)\s-Diagnostics(?=\s|$)'}).Count -gt 0
        }
        Write-Host 'Preflight passed. Saving and stopping the running servers...'
        $stopFailure=$null
        try {
            Invoke-UpdateServerScript $Root 'Stop-Servers.ps1' 150
            $stopCompleted=$true
        }catch{
            $stopFailure=$_
            foreach($role in $context.Roles){
                if(Get-UpdateRole $Root $role.Name){throw $stopFailure}
            }
        }
        # Stop-Servers waits for game PIDs. Give their supervisors time to close
        # console handles and role locks too, without repeatedly scanning payloads.
        $watch=[Diagnostics.Stopwatch]::StartNew()
        while(@(Get-UpdateProcesses $Root).Count){
            if($watch.Elapsed.TotalSeconds -gt 15){throw 'Server supervisor did not exit; update stopped before replacement.'}
            Start-Sleep -Milliseconds 250
        }
        if($stopFailure){
            # Older Stop-Servers scripts can lose StartTime while observing an
            # already exiting game. Retry only after every original supervisor
            # recorded a clean exit for this run and released its process.
            foreach($role in $context.Roles){
                $path=Under $Root ('.state/'+$role.Name+'-exit.json')
                if(!(Test-Path -LiteralPath $path -PathType Leaf)){throw $stopFailure}
                $exitRecord=Text $path|ConvertFrom-Json
                $code=$exitRecord.exitCode
                if($exitRecord.runId -cne $role.Before.runId -or ($code -isnot [int] -and $code -isnot [long]) -or $code -ne 0){
                    throw $stopFailure
                }
            }
            Write-Host 'All recorded servers exited cleanly. Confirming shutdown with the original stop script...'
            Invoke-UpdateServerScript $Root 'Stop-Servers.ps1' 150
            Assert-UpdateStopped $Root
            $stopCompleted=$true
        }
        return $context
    }catch{
        if($stopCompleted -and !@(Get-UpdateProcesses $Root).Count){End-ServerUpdate $context $true}
        else{
            if($context.StartupGate){$context.StartupGate.Dispose()}
            if($context.Gate){$context.Gate.Dispose()}
        }
        throw
    }
}
function End-ServerUpdate($Context,[bool]$SafeToStart) {
    if(!$Context){return}
    $previous=@{}
    try {
        if(!$Context.Roles.Count){return}
        if(!$SafeToStart){Write-Warning 'Recovery is incomplete. Servers remain stopped; original backups were retained.';return}
        if($Context.NoRestart){Write-Host 'Servers remain stopped as requested (-NoRestart).';return}
        # Original supervisors poll the role file while its replacement is
        # being published. Retire only the positively identified stopped run
        # under the original startup lock, so the new run publishes into an
        # empty slot. Keep its previous record recoverable across a failure.
        foreach($role in $Context.Roles){
            $path=Under $Context.Root ('.state/'+$role.Name+'.json')
            if(![IO.File]::Exists($path)){continue}
            $record=Text $path|ConvertFrom-Json
            if($record.runId -cne $role.Before.runId -or $record.pid -ne $role.Before.pid -or
               $record.startTicks -cne $role.Before.startTicks -or (Get-UpdateRole $Context.Root $role.Name)){
                throw "The recorded $($role.Name) process changed before restart."
            }
            $saved=Under $Context.Root ('.bingsang-current-update/'+$role.Name+'.previous-run.json')
            if([IO.File]::Exists($saved)){[IO.File]::Replace($path,$saved,[NullString]::Value)}
            else{[IO.File]::Move($path,$saved)}
            $previous[$path]=$saved
        }
        if($Context.StartupGate){$Context.StartupGate.Dispose();$Context.StartupGate=$null}
        Write-Host 'Verified files are ready. Restarting through the original server startup script...'
        Invoke-UpdateServerScript $Context.Root 'Start-Servers.ps1' 240 -Hidden:$Context.Hidden -Diagnostics:$Context.Diagnostics
        foreach($role in $Context.Roles){
            $now=Get-UpdateRole $Context.Root $role.Name
            if(!$now -or ($now.pid -eq $role.Before.pid -and $now.startTicks -eq $role.Before.startTicks)){
                throw "The original startup script did not restore $($role.Name). Files are retained; inspect its console."
            }
        }
        Write-Host 'The previously running servers have restarted.'
    }finally{
        try{
            foreach($path in $previous.Keys){
                if(![IO.File]::Exists($path)){
                    try{[IO.File]::Move($previous[$path],$path)}
                    catch [IO.IOException]{if(![IO.File]::Exists($path)){throw}}
                }
            }
        }finally{
            if($Context.StartupGate){$Context.StartupGate.Dispose();$Context.StartupGate=$null}
            if($Context.Gate){$Context.Gate.Dispose()}
        }
    }
}
