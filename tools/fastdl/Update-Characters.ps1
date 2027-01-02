param([string]$TargetDirectory, [switch]$Plan, [switch]$Restore, [switch]$NoRestart)
. (Join-Path $PSScriptRoot 'Files.ps1')
# Automatic server lifecycle v2
. (Join-Path $PSScriptRoot 'Lifecycle.ps1') -CsOnly -Rooms
$lifecycle=$null
$safeToStart=$false
$work=$null
$release='R17e-Characters-1'
function Get-Models {
    foreach($row in $manifest.files){
        $current=Hash (Under $target $row.path)
        if($current -cne $row.after -and $current -cne $row.before){
            throw "角色文件缺失或已自定义，保留现有文件 $($row.path)"
        }
        if($current -ceq $row.before){$row}
    }
}
function Verify-Backup {
    foreach($row in $manifest.files){
        if((Hash (Under $state ('files/'+$row.path))) -cne $row.before){throw "原件备份校验未通过 $($row.path)"}
    }
}
function Open-Transaction {
    if(!(Test-Path -LiteralPath $journalPath)){return 'new'}
    $saved=(Text $journalPath | ConvertFrom-Json)
    if($saved.release -cne $release -or $saved.manifest -cne $checksum -or
       $saved.status -cnotin @('prepared','installed','restored')){throw '安装记录与此包不匹配'}
    Verify-Backup
    return $saved.status
}
function Save-Transaction([string]$status){
    Json $journalPath ([ordered]@{release=$release;manifest=$checksum;status=$status})
}
function Restore-Models {
    Verify-Backup
    [void]@(Get-Models)
    foreach($row in $manifest.files){
        $path=Under $target $row.path
        $now=Hash $path
        if($now -ceq $row.before){continue}
        if($now -cne $row.after){throw "文件在恢复时被改动，保留备份 $($row.path)"}
        Atomic $path (Under $state ('files/'+$row.path)) $null
        if((Hash $path) -cne $row.before){throw "恢复后文件校验未通过 $($row.path)"}
    }
    Save-Transaction 'restored'
}
function Check-Host {
    foreach($pin in $manifest.host){
        if((Hash (Under $target $pin.path)) -cne $pin.sha256){throw "未检测到匹配的 R17e 服端 $($pin.path)"}
    }
}
try{
    if(!$TargetDirectory){$TargetDirectory=Read-Host '输入含 cs 文件夹的 R17e 服根路径'}
    $entered=$TargetDirectory.Trim().Trim('"')
    if($entered -notmatch '^[a-zA-Z]:[\\/]'){throw '请指定本地服根的绝对路径'}
    $target=(Plain $entered).TrimEnd('\')
    $package=(Plain $PSScriptRoot).TrimEnd('\')
    if($target -eq $package -or $package.StartsWith($target+'\',[StringComparison]::OrdinalIgnoreCase) -or
       $target.StartsWith($package+'\',[StringComparison]::OrdinalIgnoreCase)){throw '请把补丁解压到服根以外的独立文件夹'}
    $manifestPath=Under $package 'characters.json'
    $checksum=Hash $manifestPath
    if($checksum -cne '@MANIFEST@'){throw '人物清单校验失败'}
    $manifest=Text $manifestPath | ConvertFrom-Json
    $packer=Under $package 'CharacterPack.exe'
    if($manifest.release -cne $release -or $manifest.files.Count -ne 150 -or
       (Hash $packer) -cne $manifest.tool){throw '请重新解压完整补丁'}
    $all=@{};$files=@{}
    foreach($pin in $manifest.host){$all[$pin.path]=$pin}
    Check-Host
    $state=Under $target ('.bingsang-current-update/'+$release)
    $journalPath=Under $state 'transaction.json'
    $status=Open-Transaction
    $todo=@(Get-Models)
    if($Restore -and $status -eq 'new'){throw '找不到本补丁的恢复记录'}
    if($todo.Count -ne 150 -and $status -eq 'new'){throw '检测到手工替换的人物文件，缺少本次安装的原版备份'}
    $count=if($Restore){150-$todo.Count}else{$todo.Count}
    if($Plan){
        [ordered]@{release=$release;status=$status;checked=150;changes=$count;restore=[bool]$Restore;applied=$false}|ConvertTo-Json
        exit 0
    }
    if(!$count -and $status -ne 'prepared'){Write-Host '人物文件已符合目标版本。';exit 0}
    if(!$Restore -and $todo.Count){
        $work=Under $package ('work-'+[Guid]::NewGuid().ToString('N'))
        [IO.Directory]::CreateDirectory($work)|Out-Null
        $i=0
        foreach($row in $todo){
            $from=Under $target $row.path
            $next=Under $work ([IO.Path]::GetFileName($from))
            $job=[Diagnostics.ProcessStartInfo]::new()
            $job.FileName=$packer
            $job.WorkingDirectory=$work
            $job.UseShellExecute=$false
            $job.CreateNoWindow=$true
            $job.Arguments='--extended --allow-unsupported-tracks --compact-tagged "'+$next+'" "'+$from+'"'
            $worker=[Diagnostics.Process]::Start($job)
            try{$worker.WaitForExit();$result=$worker.ExitCode}finally{$worker.Dispose()}
            if($result -ne 0 -or (Hash $next) -cne $row.after){throw "精简结果校验失败 $($row.path)"}
            if((++$i % 25) -eq 0){Write-Host "已生成 $i / $($todo.Count)"}
        }
    }
    $lifecycle=Begin-ServerUpdate $target -NoRestart:$NoRestart
    $safeToStart=$status -ne 'prepared'
    Assert-UpdateStopped $target
    Check-Host
    $latest=Open-Transaction
    $now=@(Get-Models)
    if($latest -ne $status -or (@($now | ForEach-Object {$_.path}) -join '|') -cne (@($todo | ForEach-Object {$_.path}) -join '|')){throw '预检期间文件已变化，请重新检查'}
    if($Restore){
        $safeToStart=$false
        Restore-Models
        $safeToStart=$true
        Write-Host '原版人物已恢复。'
        exit 0
    }
    if($status -eq 'new'){
        Write-Host '正在备份原版人物。'
        foreach($row in $todo){
            $save=Under $state ('files/'+$row.path)
            Atomic $save (Under $target $row.path) $null
        }
        Verify-Backup
    }
    Save-Transaction 'prepared'
    $safeToStart=$false
    try{
        foreach($row in $todo){
            $dest=Under $target $row.path
            $next=Under $work ([IO.Path]::GetFileName($dest))
            if((Hash $dest) -cne $row.before -or (Hash $next) -cne $row.after){throw "替换前文件变化 $($row.path)"}
            Atomic $dest $next $null
        }
        if(@(Get-Models).Count){throw '精简后复核失败'}
        Save-Transaction 'installed'
        $safeToStart=$true
    }catch{
        Restore-Models
        $safeToStart=$true
        throw
    }
    Write-Host '150 个精简版人物已通过校验。外置下载站请同步同一套模型。'
}finally{
    try{End-ServerUpdate $lifecycle $safeToStart}
    finally{
        if($work){
            foreach($row in $manifest.files){
                $temp=Under $work ([IO.Path]::GetFileName($row.path))
                if([IO.File]::Exists($temp)){[IO.File]::Delete($temp)}
            }
            [IO.Directory]::Delete((Plain $work),$false)
        }
    }
}
