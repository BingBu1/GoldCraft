"""Create a one-file operator tool without replacing the issued server ZIP.

Preserve the payload, release ID, signed game files and rollback transaction.
Only the operator entry and its local bootstrap helper change.
"""
from pathlib import Path
import argparse
import hashlib
import json
import os
import re
import runpy
import subprocess
import zipfile

from package import DIRECTORY, ROOT, digest, folder, once, put, utf

HERE = Path(__file__).resolve().parent
SERVER = '793dfd687057f2fec37089614129a652b7efb0690a6dc1d09b91390197f98edf'
OLD_SETUP = 'ed94db942a9fd5f5e2b892f1d84d229c30a8ae2314205cbd4ff4ae9783228ffa'
APP = '冰桑一键更新开服.exe'


def integrate(src, setup):
    src = once(src, OLD_SETUP, setup)
    src = once(src, '[switch]$CoinAdminPassfile)', '[switch]$CoinAdminPassfile,[switch]$OpenRooms)')
    src = once(src, "$lifecycle=$null;$safeToStart=$false", """$lifecycle=$null;$safeToStart=$false;$roomInstalled=$false
. (Join-Path $PSScriptRoot 'OpenLobby.ps1')
if($OpenRooms -and ($NoRestart -or $Restore -or $Plan)){throw 'Invalid automatic start options.'}""")
    src = once(src, "if($CoinAdminPassfile){$coinArgs+='--admin-passfile'}",
               "if($CoinAdminPassfile){$coinArgs+='--admin-passfile'}else{$coinArgs+='--remember-admin'}")
    src = once(src, "if($coinInstalled){Write-Host '旧库首次启用自动补字段时需本机管理员授权，保留原账本和道具。以后普通新增字段由 mp.dll 开服时处理。'}",
               "if($coinInstalled){Write-Host '正在核对原账本。已开通的账本不会请求管理员密码。'}")
    src = once(src, '永久金币和四种道具库已核验。开服后请在服务端控制台输入 csol_coin_status 查看连接状态。',
               '永久金币和四种道具库已核验。')
    src = once(src, '如需密码，请在接下来的提示中输入数据库管理员密码。输入时屏幕不显示字符。',
               '如果是首次建库，请使用本机 PostgreSQL 管理员。')
    src = once(src, '        & $coinSetup @coinArgs', """        if(!$CoinAdminPassfile){Write-Host '首次授权使用当前 Windows 用户的本机凭据。仅缺少或已失效时隐藏输入，核验成功后由 Windows 保管。'}
        & $coinSetup @coinArgs""")
    src = once(src, "    if(!$coinNew -and !$rows.Count -and (!$journal -or $journal.status -ne 'prepared')){Write-Host 'Already current. No files copied.';exit 0}",
               """    if(!$rows.Count -and (!$journal -or $journal.status -ne 'prepared')){
        if($OpenRooms){
            if(Test-ExistingLobby $target){
                Write-Host '房间大厅已经运行，保留当前服务和对局。'
                exit 0
            }
        }elseif(!$coinNew){Write-Host 'Already current. No files copied.';exit 0}
    }""")
    src = once(src, "    if(!$rows.Count){Write-Host 'Already current. No files copied.';exit 0}",
               "    if(!$rows.Count){$roomInstalled=$true;Write-Host 'Already current. No files copied.';exit 0}")
    src = once(src, "    Write-Host '首次切换到房间模式时，先正常关闭原单服，再运行服根的 Start-Rooms.cmd。玩家请使用新版冰桑启动器。'",
               "    $roomInstalled=$true")
    src = once(src, "    try{End-ServerUpdate $lifecycle $safeToStart}", """    try{
        if($OpenRooms -and $roomInstalled -and $safeToStart){Complete-RoomSwitch $lifecycle}
        else{End-ServerUpdate $lifecycle $safeToStart}
    }""")
    return src


def payment_upgrade(src, setup):
    """Retain the issued R14 installer and extend its existing stop and rollback transaction."""
    src = once(src, '[switch]$OpenRooms)', '[switch]$OpenRooms,[switch]$UpgradeCoins)')
    marker = ". (Join-Path $PSScriptRoot 'OpenLobby.ps1')"
    src = once(src, marker, marker + "\n. (Join-Path $PSScriptRoot 'CoinUpgrade.ps1')")
    src = once(src, f"    if((Hash $coinSetup) -cne '{setup}')",
               f"    $coinSetupPin='{setup}'\n    if((Hash $coinSetup) -cne $coinSetupPin)")
    marker = '    if($Plan){\n        [ordered]@{release=$manifest.release;'
    src = once(src, marker, '    $coinUpgrade=Test-CoinUpgrade\n' + marker)
    src = once(src, 'coinFolderPresent=$coinInstalled}', 'coinFolderPresent=$coinInstalled;coinUpgradeRequired=$coinUpgrade}')
    # Existing ledgers are never passed to the create path. An upgrade is
    # authorized before shutdown and performed after the second file check.
    start = src.index('    }elseif($EnableCoins){\n')
    stop = src.index('    }elseif($env:GOLDCRAFT_CSO_PERSISTENCE_ROOT){', start)
    original = src[start:stop]
    create_part = original.split('    }elseif($coinInstalled){\n')[0]
    create_part = once(create_part, "        if($coinInstalled){Write-Host '正在核对原账本。已开通的账本不会请求管理员密码。'}\n", '')
    create_part = once(create_part, """        & $coinSetup @coinArgs
        if($LASTEXITCODE -ne 0){throw 'Coin setup failed before any server stop or file replacement. Keep existing database and private files.'}""",
                       "        Invoke-CoinSetup -Options $coinArgs")
    src = once(src, original, """    }elseif($coinInstalled){
        if(!$coinUpgrade){Write-Host '永久金币、道具、附魔扣款和退款已核验。'}
""" + create_part)
    src = once(src, "Existing external database configuration retained. No new database created.",
               '已保留外置账本。若未开通扣款，请由管理员在停服备份后执行 002_coin_debit.sql。')
    src = once(src, "    if(!$rows.Count -and (!$journal -or $journal.status -ne 'prepared')){",
               "    if(!$coinUpgrade -and !$coinNew -and !$rows.Count -and (!$journal -or $journal.status -ne 'prepared')){")
    src = once(src, "    if(!$rows.Count){$roomInstalled=$true;", "    if(!$rows.Count){Invoke-CoinUpgrade;$roomInstalled=$true;")
    src = once(src, "        $journal.status='installed';Json $journalPath $journal",
               "        Invoke-CoinUpgrade\n        $journal.status='installed';Json $journalPath $journal")
    return src


def create(server, setup, output, *, upgrade=None):
    setup = setup.absolute()
    if setup.resolve() != setup or not setup.is_relative_to(ROOT/'build'):
        raise ValueError('Use the workspace coin setup build')
    receipt = json.loads((setup.parent/'receipt.json').read_bytes())
    if (not receipt['success'] or receipt['sha256'] != digest(setup) or
            str(ROOT/'tools/coin-store/local_admin.hpp') not in receipt['inputs'] or
            any(digest(Path(path)) != sha for path, sha in receipt['inputs'].items())):
        raise ValueError('Build the verified Windows Credential Manager integration first')
    return assemble(server, setup, output, receipt['sha256'], upgrade)


def assemble(server, setup, output, setup_sha, upgrade):
    """Package a verified build or an explicitly pinned, previously issued setup binary."""
    server, setup = server.absolute(), setup.absolute()
    if server.resolve() != server or digest(server) != SERVER:
        raise ValueError('Expected the original verified R14 server ZIP')
    if setup.resolve() != setup or not setup.is_relative_to(ROOT/'build') or digest(setup) != setup_sha:
        raise ValueError('Coin setup does not match the approved build')
    build = folder(output)
    work = folder(build/DIRECTORY)
    with zipfile.ZipFile(server) as archive:
        files = {entry.split('/')[1]: archive.read(entry) for entry in archive.namelist()
                 if entry.startswith(DIRECTORY+'/') and entry.count('/') == 1}
        if len(files) != len(archive.infolist()) or len(files) != 20:
            raise ValueError('Unexpected package layout')
    # A cumulative release can replace the sealed payload and the two
    # installer pins. All other inputs come from the immutable R14 ZIP.
    extra = upgrade(files, build) if upgrade else None
    src = files['Update-Server.ps1'].decode('utf-8-sig').replace('\r\n', '\n')
    default, = re.findall(r"\$TargetDirectory='([^']+)'", src)
    manifest = json.loads(files['update-manifest.json'].decode('utf-8-sig'))
    pins = {x['path']: x['sha256'] for x in manifest['files']}
    if extra is not None and extra.get('deltaBase'):
        if (manifest.get('deltaBase') != extra['deltaBase'] or
                {row['path'] for row in manifest['requiredBaseline']} & pins.keys()):
            raise ValueError('Inconsistent incremental inventory')
        pins.update({row['path']: row['sha256'] for row in manifest['requiredBaseline']})
    if extra is None:
        if manifest['release'] != '20261225-R14' or len(pins) != 604:
            raise ValueError('Unexpected game release')
        link, = [p for p in pins if p.endswith('/RoomLink.dll')]
    else:
        if (not extra['verified'] or extra['previous'] != SERVER or extra['release'] != manifest['release']
                or len(manifest['files']) != extra['files'] or manifest['managedSequence'] != extra['sequence']
                or manifest['sourceRevision'] != extra['source']):
            raise ValueError('Unexpected cumulative release')
        for name, sha in extra['sealed'].items():
            if hashlib.sha256(files[name]).hexdigest() != sha:
                raise ValueError('Seal mismatch')
        # Old content-addressed libraries remain installed for rollback.
        link = 'cs/launcher-public/blobs/'+extra['link']+'/RoomLink.dll'
        ui = 'cs/launcher-public/blobs/'+extra['ui']+'/CSOLSupport.dll'
        if pins.get(ui) != extra['ui']:
            raise ValueError('Missing weapon library')
    if link not in pins or link != 'cs/launcher-public/blobs/'+pins[link]+'/RoomLink.dll':
        raise ValueError('Missing room library')
    files['CoinSetup.exe'] = setup.read_bytes()
    src = integrate(src, setup_sha)
    if extra and extra.get('coinUpgrade'):
        if not extra.get('resourceClient') or b'one_coin_refund_per_debit' not in files['CoinSetup.exe']:
            raise ValueError('Expected the matching resource client and debit-aware operator tool')
        src = payment_upgrade(src, setup_sha)
        files['CoinUpgrade.ps1'] = utf((HERE/'CoinUpgrade.ps1').read_text('utf-8-sig'))
    files['Update-Server.ps1'] = utf(src)
    files['OpenLobby.ps1'] = utf((HERE/'OpenLobby.ps1').read_text('utf-8-sig'))
    # Only the updater, its required files and license texts travel in the EXE.
    for name, data in files.items():
        if name.endswith(('.ps1', '.exe', '.cab', '.xml', '.json')) or name.startswith('LICENSE-'):
            put(work/name, data)
    runpy.run_path(str(ROOT/'tools/server-update-lifecycle/package.py'))['enable'](work, refresh_sums=True)
    for name in ['update-manifest.json', 'data.cab', 'release-public-key.xml']:
        if (work/name).read_bytes() != files[name]:
            raise ValueError('A game payload changed')
    package = build/'installer.zip'
    with zipfile.ZipFile(package, 'x', zipfile.ZIP_DEFLATED, compresslevel=6) as z:
        for path in sorted(work.iterdir()):
            z.write(path, path.name, compress_type=zipfile.ZIP_STORED if path.suffix in ('.cab', '.bin') else zipfile.ZIP_DEFLATED)
    with zipfile.ZipFile(package) as z:
        if z.testzip() or any(z.read(p.name) != p.read_bytes() for p in work.iterdir()):
            raise ValueError('Embedded payload changed')
    metadata = dict(package=digest(package), default=default, manifest=pins['cs/launcher-public/manifest.json'],
                    link=pins[link], room=pins['RoomHost.exe'], version=manifest['release'].split('-', 1)[1])
    if extra is not None:
        metadata['ui'] = extra['ui']
        if extra.get('coinUpgrade'):
            metadata['resourceClient'] = extra['resourceClient']
        if 'launcher' in extra:
            metadata['launcher'] = extra['launcher']
        elif manifest.get('launcherPolicy') == 'preserve':
            if 'launcher.json' in files or any(work.glob('*.bin')):
                raise ValueError('Unexpected embedded player')
            metadata['launcherPolicy'] = 'preserve'
    meta = put(build/'release.json', json.dumps(metadata, sort_keys=True).encode('utf-8'))
    source = HERE/'OneClick.cs'
    compiler = Path(os.environ['SystemRoot'])/'Microsoft.NET/Framework64/v4.0.30319/csc.exe'
    exe = build/APP
    inputs = {str(p.relative_to(ROOT)): digest(p) for p in [source, Path(__file__), HERE/'OpenLobby.ps1',
              HERE/'package.py', ROOT/'tools/server-update-lifecycle/package.py',
              ROOT/'tools/server-update-lifecycle/Lifecycle.ps1', ROOT/'tools/coin-store/local_admin.hpp',
              ROOT/'tools/coin-store/setup.cpp', ROOT/'tools/coin-store/build.py']}
    if extra is not None:
        inputs.update(extra['tools'])
    env = dict(os.environ, TEMP=str(build), TMP=str(build))
    with (build/'compile.log').open('xb') as log:
        subprocess.run([compiler, '/nologo', '/codepage:65001', '/target:exe', '/platform:x64', '/optimize+',
                        '/checked+', '/warnaserror+', '/reference:System.IO.Compression.dll',
                        '/reference:System.Web.Extensions.dll', '/resource:'+str(package)+',installer',
                        '/resource:'+str(meta)+',release', '/out:'+str(exe), source], cwd=build,
                       env=env, stdout=log, stderr=subprocess.STDOUT, creationflags=subprocess.CREATE_NO_WINDOW,
                       check=True, timeout=120)
    if (any(digest(ROOT/key) != sha for key, sha in inputs.items()) or digest(server) != SERVER or
            digest(setup) != setup_sha or digest(package) != metadata['package'] or
            exe.stat().st_size < package.stat().st_size):
        raise ValueError('Input drift')
    info = dict(verified=True, release=manifest['release'], sourceServer=SERVER, sha256=digest(exe),
                bytes=exe.stat().st_size, package=digest(package), setup=setup_sha, inputs=inputs,
                manifest=digest(work/'update-manifest.json'), payload=digest(work/'data.cab'))
    put(build/'verified.json', json.dumps(info, indent=2).encode('utf8'))
    print('Built', APP, info['bytes'], info['sha256'])


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ['server', 'setup', 'output']:
        parser.add_argument('--'+key, type=Path, required=True)
    a = parser.parse_args()
    create(a.server, a.setup, a.output)
