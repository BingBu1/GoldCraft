# Windows 5.1. The payload is a single system-readable LZX cabinet.
function Open-CompactPayload([string]$PackagePath, [string]$Expected) {
    $cab = Under $PackagePath 'data.cab'
    if ((Hash $cab) -cne $Expected) { throw 'Damaged release data.cab. Extract the ZIP again.' }
    $base = (Plain ([IO.Path]::GetTempPath())).TrimEnd('\')
    $dir = Under $base ('IceCS-' + [Guid]::NewGuid().ToString('N'))
    [void][IO.Directory]::CreateDirectory($dir)
    $script:compactDirectory = $dir
    $script:compactBase = $base
    $expand = [IO.Path]::Combine([Environment]::SystemDirectory, 'expand.exe')
    & $expand $cab '-F:*' $dir | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "Cannot unpack release data (Windows expand returned $LASTEXITCODE)." }
}
function Payload-Source([string]$Name) {
    $row = $script:compactFiles[$Name]
    if (!$row -or $row.sha256 -cnotmatch '^[0-9a-f]{64}$') { throw 'Unknown payload record' }
    return Under $script:compactDirectory ($row.sha256 + '.bin')
}
function Close-CompactPayload {
    if (!$script:compactDirectory) { return }
    $dir = Plain $script:compactDirectory
    if ([IO.Path]::GetDirectoryName($dir) -cne $script:compactBase -or
        [IO.Path]::GetFileName($dir) -cnotmatch '^IceCS-[0-9a-f]{32}$') { throw 'Unexpected scratch directory' }
    foreach ($f in [IO.Directory]::EnumerateFiles($dir)) {
        if ([IO.Path]::GetFileName($f) -cnotmatch '^[0-9a-f]{64}\.bin$') { throw 'Unexpected scratch entry' }
        [IO.File]::Delete((Plain $f))
    }
    [IO.Directory]::Delete($dir,$false)
}
