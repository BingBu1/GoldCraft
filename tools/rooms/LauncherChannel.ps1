# Game-only releases leave the independently signed launcher in place.
# Legacy paired releases share one stop and one rollback journal.
$script:appName='cs/launcher-public/app.json'
$script:appFiles=@{}
$script:appLock=$null

function Read-Launcher([string]$Path) {
    if((Get-Item -LiteralPath $Path -Force).Length -gt 32768){throw 'Oversized launcher manifest'}
    $v=Read-NightfallPublication $Path
    if($v.product -cne 'BingSang.Launcher.win-x64.v1' -or $v.bundleId -cne $manifest.bundleId -or
       ([version]$v.version).ToString(4) -cne $v.version -or $v.bytes -le 0 -or $v.bytes -gt 256MB -or
       $v.sha256 -cnotmatch '^[0-9a-f]{64}$' -or @($v.parts).Count -ne [Math]::Ceiling($v.bytes/4MB)){
        throw 'Invalid or incompatible launcher channel'
    }
    foreach($part in $v.parts){
        if($part -cnotmatch '^[0-9a-f]{64}$'){throw 'Invalid launcher part name'}
    }
    return $v
}

function Launcher-Part([string]$Id) {return 'cs/launcher-public/parts/'+$Id+'.bin'}

function Check-LauncherParts($App,[bool]$Embedded) {
    $whole=[Security.Cryptography.IncrementalHash]::CreateHash([Security.Cryptography.HashAlgorithmName]::SHA256)
    $chunk=[Security.Cryptography.IncrementalHash]::CreateHash([Security.Cryptography.HashAlgorithmName]::SHA256)
    $buffer=$script:nightfallHashBuffer
    $remaining=[long]$App.bytes
    try{
        foreach($id in $App.parts){
            $name=Launcher-Part $id
            $path=if($Embedded){Under $package ($id+'.bin')}else{Under $target $name}
            $size=[Math]::Min([long]4MB,$remaining)
            $stream=[IO.File]::OpenRead($path)
            try{
                if($stream.Length -ne $size){throw "Launcher part size mismatch: $name"}
                while(($n=$stream.Read($buffer,0,$buffer.Length)) -gt 0){
                    $chunk.AppendData($buffer,0,$n)
                    $whole.AppendData($buffer,0,$n)
                }
            }finally{$stream.Dispose()}
            if([BitConverter]::ToString($chunk.GetHashAndReset()).Replace('-','').ToLowerInvariant() -cne $id){
                throw "Corrupt launcher part: $name"
            }
            $remaining-=$size
        }
        if($remaining -ne 0 -or [BitConverter]::ToString($whole.GetHashAndReset()).Replace('-','').ToLowerInvariant() -cne $App.sha256){
            throw 'Launcher reconstruction failed'
        }
    }finally{$chunk.Dispose();$whole.Dispose()}
}

function Open-LauncherChannel {
    if((Hash (Under $package 'release-public-key.xml')) -cne '0b2d4fb9163980b5a5c4cf3af61539c76a0bf8c8f1153b87b1328fe20118c8fb'){
        throw 'Unexpected launcher public key'
    }
    $script:keepLauncher=$null -ne $manifest.PSObject.Properties['launcherPolicy']
    if($keepLauncher){
        if($manifest.launcherPolicy -cne 'preserve' -or $manifest.PSObject.Properties['launcherSha256'] -or
           (Test-Path -LiteralPath (Under $package 'launcher.json'))){throw 'Unexpected launcher payload'}
    }else{
        $source=Under $package 'launcher.json'
        if((Hash $source) -cne $manifest.launcherSha256){throw 'Damaged embedded launcher manifest'}
        $script:appRelease=Read-Launcher $source
        $script:appFiles[$appName]=$manifest.launcherSha256
        foreach($id in $appRelease.parts){$script:appFiles[(Launcher-Part $id)]=$id}
    }
    if(!$Plan){
        $vault=Under $target '.bingsang-current-update'
        [void][IO.Directory]::CreateDirectory($vault)
        $script:appLock=[IO.File]::Open((Under $vault 'launcher-publish.lock'),'OpenOrCreate','ReadWrite','None')
    }
}

function Get-LauncherChanges {
    $dest=Under $target $appName
    if([IO.Directory]::Exists($dest)){throw 'A directory occupies the launcher manifest path'}
    $before=Hash $dest
    if($keepLauncher){
        if($before){
            $current=Read-Launcher $dest
            Check-LauncherParts $current $false
            Write-Host "已校验并保留现有启动器 $($current.version)。"
        }
        return
    }
    if($before){
        $current=Read-Launcher $dest
        if($current.version -ceq $appRelease.version -and $before -cne $manifest.launcherSha256){
            throw 'Two different launcher manifests have the same version'
        }
        Check-LauncherParts $current $false
        if([version]$current.version -ge [version]$appRelease.version){
            Write-Host "保留已发布的启动器 $($current.version)。"
            return
        }
    }
    Check-LauncherParts $appRelease $true
    foreach($name in $appFiles.Keys){
        if($name -ceq $appName){continue}
        $part=Under $target $name
        if([IO.Directory]::Exists($part)){throw 'Launcher part path is not a file'}
        $existing=Hash $part
        if($existing -ceq $appFiles[$name]){continue}
        if($existing){throw "Launcher part conflict: $name"}
        [pscustomobject]@{path=$name;existed=$false;before=$null;after=$appFiles[$name];kind='launcher'}
    }
    [pscustomobject]@{path=$appName;existed=($null -ne $before);before=$before;after=$manifest.launcherSha256;kind='launcher'}
}

function Launcher-Source([string]$Name){
    if(!$appFiles.ContainsKey($Name)){throw 'Unlisted launcher file'}
    if($Name -ceq $appName){return Under $package 'launcher.json'}
    return Under $package ($appFiles[$Name]+'.bin')
}

function Check-LauncherJournal($Row) {
    if($keepLauncher -or !$appFiles.ContainsKey($Row.path) -or $Row.after -cne $appFiles[$Row.path]){
        throw 'Unrecognized launcher rollback entry'
    }
    if($Row.existed){
        if($Row.path -cne $appName){throw 'A launcher block cannot replace a different block'}
        $previous=Read-Launcher (Under $state ('files/'+$appName))
        if([version]$previous.version -ge [version]$appRelease.version){throw 'Invalid launcher backup version'}
    }
}

# A newer publication may share parts with this one. Preserve its entire
# channel, including blocks used by players already downloading the old app.
function Restore-Release([string]$Root,[string]$Backup,$Journal) {
    $app=Under $Root $appName
    if(!$keepLauncher -and $Journal.status -ceq 'installed' -and [IO.File]::Exists($app)){
        $active=Read-Launcher $app
        if([version]$active.version -gt [version]$appRelease.version){
            Check-LauncherParts $active $false
            $remaining=@($Journal.files | Where-Object {$_.kind -cne 'launcher'})
            if(!$remaining.Count){
                $Journal.status='restored'
                Json (Under $Backup 'transaction.json') $Journal
                return
            }
            $Journal.files=$remaining
            Write-Host '保留后续独立发布的启动器和分块。'
        }
    }
    Restore-Files $Root $Backup $Journal
}
