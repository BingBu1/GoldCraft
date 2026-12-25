# One explicit update-and-start action. Normal updates and restores are
# still governed by the original lifecycle. This script is dot-sourced.
function Test-ExistingLobby([string]$Root) {
    $processes=@(Get-UpdateProcesses $Root)
    $lobby=@($processes | Where-Object {$_.Name -eq 'RoomHost.exe'})
    if(!$lobby.Count){return $false}
    if($lobby.Count -ne 1 -or (Get-UpdateRole $Root 'cs')){
        throw 'Mixed services at this server root. No process was stopped.'
    }
    Confirm-RoomFiles $Root
    $svc=$lobby[0]
    if($svc.CommandLine -notmatch '(?i)\s--serve\s*$' -or !(Test-RoomReady $Root $svc.ProcessId)){
        throw 'A room service is already starting, closing or unmanaged. Nothing was stopped.'
    }
    foreach($child in $processes){
        if($child.ProcessId -eq $svc.ProcessId){continue}
        if($child.Name -ne 'hlds.exe' -or $child.ParentProcessId -ne $svc.ProcessId){
            throw 'Unexpected server at this root. No process was stopped.'
        }
    }
    return $true
}

function Complete-RoomSwitch($Context) {
    if(!$Context -or $Context.NoRestart){throw 'Missing server operation lock.'}
    $rootPath=$Context.Root
    try {
        Assert-UpdateStopped $rootPath
        Confirm-RoomFiles $rootPath
        $service=Under $rootPath 'RoomHost.exe'
        Write-Host '正在检查房间服务、地图、更新签名和端口。'
        & $service --check $rootPath | Out-Host
        if($LASTEXITCODE -ne 0){throw 'Room preflight failed. No conflicting program was terminated.'}
        if($Context.StartupGate){$Context.StartupGate.Dispose();$Context.StartupGate=$null}
        Write-Host '正在准备房间和更新下载。首次开服需要复制游戏文件，请等待就绪提示。'
        Restart-UpdateRoom $rootPath
    } catch {
        $cause=$_
        # Do not start a second service after a timeout. If startup failed
        # cleanly, restore a previously managed server via its own entry.
        if(($Context.Roles.Count -or $Context.Rooms) -and !@(Get-UpdateProcesses $rootPath).Count){
            Write-Warning '切换未完成，尝试恢复本次正常停止的服务。'
            End-ServerUpdate $Context $true
            $Context=$null
        }
        throw $cause
    } finally {
        if($Context){
            if($Context.StartupGate){$Context.StartupGate.Dispose()}
            if($Context.Gate){$Context.Gate.Dispose()}
        }
    }
}
