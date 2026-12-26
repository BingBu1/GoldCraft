param(
    [Parameter(Mandatory=$true)][string]$TargetDirectory,
    [Parameter(Mandatory=$true)][ValidatePattern('^[0-9a-f]{64}$')][string]$GameHash,
    [Parameter(Mandatory=$true)][ValidatePattern('^(none|[0-9a-f]{64})$')][string]$Before,
    [switch]$NoRestart
)
# Windows-only first activation. Subsequent releases publish while the lobby runs.
. (Join-Path $PSScriptRoot 'Files.ps1')
# Automatic server lifecycle v2
. (Join-Path $PSScriptRoot 'Lifecycle.ps1') -CsOnly -Rooms

$target=Plain $TargetDirectory
$old='@OLD_HOST@'
$new='@NEW_HOST@'
$after='@APP_HASH@'
$files=@{
    'RoomHost.exe'=@{sha256=$new;priorSha256=@($old)}
    'Start-Rooms.cmd'=@{sha256='@START_HASH@';priorSha256=@()}
}
$runtime=Under $target 'RoomHost.exe'
$replacement=Under $PSScriptRoot 'RoomHost.exe'
$release=Under $PSScriptRoot 'app.json'
$manifest=Under $target 'cs/launcher-public/manifest.json'
$app=Under $target 'cs/launcher-public/app.json'
$vault=Under $target '.bingsang-current-update/launcher-http-v1'
$backup=Under $vault ('room-'+$old+'.bak')
$previous=Under $vault ('app-'+$Before+'.bak')

function AppHash {
    if(![IO.File]::Exists($app)){return 'none'}
    return Hash $app
}
function Check-Activation {
    Confirm-RoomFiles $target
    if((Hash $runtime) -cne $old -or (Hash $replacement) -cne $new -or (Hash $release) -cne $after -or
       (Hash $manifest) -cne $GameHash -or (AppHash) -cne $Before){
        throw 'Activation inputs changed. Repeat the preflight.'
    }
}
function Save-Source([string]$Path,[string]$Copy,[string]$Expected) {
    if(![IO.File]::Exists($Copy)){Atomic $Copy $Path $null}
    if((Hash $Copy) -cne $Expected){throw 'The original file could not be backed up.'}
}
function Check-Lobby([string]$Path) {
    & $Path --check $target
    if($LASTEXITCODE -ne 0){throw 'The server failed its own lobby check.'}
}

Check-Activation
if(Get-UpdateRole $target 'cs'){throw 'The standalone server is active. This installer only manages a room service.'}
Save-Source $runtime $backup $old
if($Before -cne 'none'){Save-Source $app $previous $Before}

$context=$null
$safeToStart=$false
try {
    $context=Begin-ServerUpdate $target -NoRestart:$NoRestart
    $safeToStart=$true
    Assert-UpdateStopped $target
    Check-Activation
    Check-Lobby $replacement
    $safeToStart=$false
    try {
        Atomic $runtime $replacement $null
        if((Hash $runtime) -cne $new){throw 'The installed host did not match the release.'}
        Check-Lobby $runtime
        if((Hash $manifest) -cne $GameHash -or (AppHash) -cne $Before){throw 'Channel changed during activation.'}
        if($Before -cne $after){Atomic $app $release $null}
        if((AppHash) -cne $after){throw 'The new launcher manifest did not verify.'}
        $safeToStart=$true
    }catch{
        $cause=$_
        $current=AppHash
        if($current -cne $Before){
            if($current -cne $after){throw 'Launcher manifest changed outside activation. Check the retained backup.'}
            if($Before -ceq 'none'){[IO.File]::Delete($app)}
            else{Atomic $app $previous $null}
        }
        if((Hash $runtime) -ceq $new){Atomic $runtime $backup $null}
        if((Hash $runtime) -cne $old -or (AppHash) -cne $Before -or (Hash $manifest) -cne $GameHash){
            throw 'Incomplete recovery. Check the retained originals before starting.'
        }
        Check-Lobby $runtime
        $safeToStart=$true
        throw $cause
    }
}finally{
    End-ServerUpdate $context $safeToStart
}
