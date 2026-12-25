"""Build a fresh cumulative room update from the immutable R13g ZIP.

Uses reviewed local x86 binaries, an already signed client manifest, and a
clean output path. No server root, admin account or private key is read here.
"""
from pathlib import Path
import argparse
import csv
import hashlib
import io
import json
import os
import re
import runpy
import subprocess as sp
import zipfile

import managed

ROOT = Path(__file__).resolve().parents[2]
BASE = 'e9e2470115a43f06c4d9b36ae04dc8963cae4f2c4309f1194b610e20841bbcc7'
RELEASE = '20261225-R14'
DIRECTORY = 'CS-R14'
NAME = 'BingSang-CS-R14-20261225.zip'
MP = 'cs/cstrike/dlls/mp.dll'
MANIFEST = 'cs/launcher-public/manifest.json'
ENTRIES = {'Start-Rooms.cmd': '--serve', 'Stop-Rooms.cmd': '--stop', 'Check-Rooms.cmd': '--check'}
LABELS = {'RoomHost.exe': '房间大厅和独立专服管理', 'Start-Rooms.cmd': '房间模式启动入口',
          'Stop-Rooms.cmd': '房间模式正常停服', 'Check-Rooms.cmd': '房间模式只读检查'}


def digest(path):
    with path.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def put(path, data):
    if path.resolve() != path or not path.is_relative_to(ROOT/'build'):
        raise ValueError('Unsafe package destination')
    with path.open('xb') as f:
        f.write(data)
    return path


def folder(path):
    path = path.absolute()
    if path.resolve() != path or not path.is_relative_to(ROOT/'build') or path == ROOT/'build':
        raise ValueError('Choose a fresh workspace output under build')
    path.mkdir()
    return path


def utf(text):
    return text.replace('\r\n', '\n').replace('\n', '\r\n').encode('utf-8-sig')


def once(text, old, new, n=1):
    if text.count(old) != n:
        raise ValueError('Unexpected installer template')
    return text.replace(old, new)


def command(op):
    # Server launcher owns cwd. The update lifecycle accepts only this exact
    # --serve invocation and verifies both files before requesting shutdown.
    lines = ['@echo off', 'setlocal DisableDelayedExpansion', 'pushd "%~dp0" || exit /b 1',
             '"%~dp0RoomHost.exe" ' + op, 'set "result=%errorlevel%"', 'popd']
    if op == '--check':
        lines.append('if "%~1"=="" pause')
    else:
        lines.append('if not "%result%"=="0" if not "%~1"=="--resume" pause')
    lines.append('exit /b %result%')
    return ('\r\n'.join(lines) + '\r\n').encode('ascii')


def installer(original, old, manifest, manifest_sha, cab, server, setup):
    src = original('Update-Server.ps1').decode('utf-8-sig').replace('\r\n', '\n')
    old_hash = managed.sha(original('update-manifest.json'))
    old_mp = next(x['sha256'] for x in old['files'] if x['path'] == MP)
    source = runpy.run_path(str(ROOT/'tools/coin-store/installer.py'))
    begin = src.index("    $coinSetup=Under $package 'CoinSetup.exe'")
    end = src.index('    $lifecycle=Begin-ServerUpdate', begin)
    src = src[:begin] + source['PREFLIGHT'].replace('@SETUP_SHA256@', setup) + '\n' + src[end:]
    src = once(src, '20261225-R13g', manifest['release'], 2)
    src = once(src, old_hash, manifest_sha)
    src = once(src, managed.sha(original('data.cab')), cab)
    src = once(src, old_mp, server)
    src = once(src, "'Lifecycle.ps1') -CsOnly", "'Lifecycle.ps1') -CsOnly -Rooms")
    anchor = 'function Payload-Path([string]$Name){'
    src = once(src, anchor, anchor + '\n    if($Name -cin @(' + ','.join("'" + p + "'" for p in LABELS) +
               ')){return $true}')
    src = once(src, 'Previous files and configuration restored. Previously running servers will restart automatically.',
               '已恢复原程序和配置。数据库和房间私有目录已保留。请使用与回退版本匹配的启动器。')
    src = once(src, 'Previously running servers will restart automatically. Players update through Bingsang Launcher.',
               '首次切换到房间模式时，先正常关闭原单服，再运行服根的 Start-Rooms.cmd。玩家请使用新版冰桑启动器。')
    return utf(src)


def check_client(original):
    text = original('Publication.ps1').decode('utf-8-sig').replace('\r\n', '\n')
    anchor = '    $seen=@{}\n    foreach($row in $release.resources)'
    text = once(text, anchor, """    if(!$seen.ContainsKey('cstrike/metahook/dlls/RoomLink.dll') -or
       !$seen.ContainsKey('cstrike/metahook/plugins/CSOLSupport.dll') -or
       'CSOLSupport.dll' -cnotin $release.plugins -or 'RoomLink.dll' -cin $release.plugins){
        throw 'Missing room components or invalid plugin list'
    }
""" + anchor)
    anchor = '        $previous=Read-NightfallPublication $old'
    text = once(text, anchor, anchor + """
        if($previous.sequence -eq $release.sequence -and
           (Hash $old) -cne (Hash (Payload-Source 'cs/launcher-public/manifest.json'))){
            throw 'Launcher publication changed at the same sequence'
        }""")
    return utf(text)


def reports(original, pkg, rows, changes):
    for prefix in ['R12-to-', 'FastDL-R12-to-']:
        text = original(prefix+'R13g.csv').decode('utf-8-sig')
        table = list(csv.reader(io.StringIO(text)))
        table[0] = [s.replace('R13g', 'R14') for s in table[0]]
        if prefix == 'R12-to-':
            if len(table) != 304:
                raise ValueError('R12 path list')
            for item in table[1:]:
                if item[2] in (MP, MANIFEST):
                    item[3] = str(rows[item[2]]['bytes'])
                    item[5] = rows[item[2]]['sha256']
                if item[2] == MP:
                    item[1] = '房间规则、首图档位及独立持久化队列'
                if item[5] != rows[item[2]]['sha256'] or item[3] != str(rows[item[2]]['bytes']):
                    raise ValueError('R12 path mismatch')
            for path in sorted(changes.keys() - {MP, MANIFEST}):
                item = rows[path]
                table.append(['新增', LABELS.get(path, '房间客户端更新文件'), path,
                              str(item['bytes']), '', item['sha256'], '否'])
        elif len(table) != 254 or any(r[3] != rows[r[1]]['sha256'] or r[1].endswith('.dll') for r in table[1:]):
            raise ValueError('FastDL list')
        output = io.StringIO(newline='')
        csv.writer(output, lineterminator='\r\n').writerows(table)
        put(pkg/(prefix+'R14.csv'), output.getvalue().encode('utf-8-sig'))


def system(exe, args, cwd):
    program = Path(os.environ['SystemRoot'])/'System32'/exe
    sp.run([program, *args], cwd=cwd, creationflags=sp.CREATE_NO_WINDOW, check=True,
           stdout=sp.PIPE, stderr=sp.STDOUT, timeout=900)


def cabinet(work, rows, sources):
    output = folder(work/'cab')
    lines = ['.OPTION EXPLICIT', '.Set CabinetNameTemplate=data.cab', '.Set DiskDirectoryTemplate=cab',
             '.Set Cabinet=ON', '.Set Compress=ON', '.Set CompressionType=LZX', '.Set CompressionMemory=19',
             '.Set MaxDiskSize=0', '.Set MaxCabinetSize=0', '.Set FolderSizeThreshold=0',
             '.Set RptFileName=build.rpt', '.Set InfFileName=build.inf']
    for row in rows.values():
        managed.checked(sources[row['sha256']], row)
    for h, p in sorted(sources.items()):
        if '"' in str(p) or '\n' in str(p):
            raise ValueError('Invalid DDF source')
        lines.append(f'"{p}" {h}.bin')
    ddf = put(work/'data.ddf', ('\r\n'.join(lines)+'\r\n').encode('mbcs'))
    system('makecab.exe', ['/V1', '/F', ddf], work)
    return (output/'data.cab').read_bytes()


def notes(original, version):
    previous = original('更新与安装.txt').decode('utf-8-sig').replace('\r\n', '\n')
    history = previous[previous.index('二、地狱围栏'):]
    return utf(f"""冰桑 CS 大灾变 R14 累计更新
2026 年 12 月 25 日

已有冰桑 R12 基础服或 R13 至 R13g 的服可直接使用。只安装本包一次。
玩家使用这次随附的新版冰桑启动器。旧版启动器会尝试直连单服，请保留在别处作回退用。

一、安装和开房

1. 避开正在进行的对局。备份服根、数据库角色与账本，保留 .bingsang-coins、.bingsang-rooms 和全部待办文件。把更新包解压到服务器目录以外的独立文件夹。
2. 如果之前用的是单服，先用原 Stop.cmd 正常关服。安装器会恢复安装前正在运行的服务，已停的服务保持停机。需要手动开服时可在命令行加 -NoRestart。-Plan 仅检查文件。
3. 新建本机金币库，或旧账本还没有用 R13g 成功升级过，使用平时开服的 Windows 账号双击 Install-Coins.cmd。这一步会连同游戏更新一起完成。选择有 Start.cmd、cs 和 server-settings.json 的原服根。需要时在隐藏提示内输入原 PostgreSQL 管理密码一次。不删除原库或私有目录。默认同机 PostgreSQL 18，端口 5432，管理员 postgres。可用 -CoinPort 和 -CoinAdmin 指定其他端口或管理员名。
4. 已升级账本的服主双击 Update-Server.cmd 即可。以后 mp.dll 连接时自动补充已登记的普通字段。外部数据库沿用原配置，由维护者核对权限。如果暂不使用持久化，普通更新时跳过建库，临时资产换图会清空。
5. 升级成功后在服根双击 Check-Rooms.cmd 检查程序、签名和端口。确认原单服已正常退出，再双击 Start-Rooms.cmd。等到 Lobby ready. 再让玩家登录。房间模式使用 Stop-Rooms.cmd 正常关闭。原 Start.cmd 保留给单服，两个入口不能同时占用相同端口。
6. 沿用原有 UDP 游戏穿透和 TCP 更新下载穿透。保持 server-settings.json 中 csPort、httpPort、bindAddress 及玩家能访问的 httpPublicUrl。下载地址须以 /goldcraft/ 结尾。原签名中的游戏入口和启动器中的更新入口未修改。无需为每间房另开穿透。仅转发原两个入口，数据库、内网房间端口、配置和备份保持私有。
7. 默认两间并发房，每间最多 32 人。首次启动会在服根 .bingsang-rooms 中建立独立游戏目录，请预留约两份 cs 游戏文件的可用空间。后续复用并检查变化。开局后运行独立专服，最后一名玩家离开后自动回收。账号的金币和四种永久道具共用同一数据库，房间各有自己的运行状态和待办队列。
8. 如需改并发房数，停服后在服根创建 UTF-8 文件 rooms.json。例如 {{"rooms":3}}。可设 1 至 12 间。每间从 gameBase 默认 28100 和 steamBase 默认沿用 steamPort 起各需一个本机 UDP 端口，从 httpBase 默认 28200 起需一个本机 TCP 端口。端口冲突时修改 rooms.json 并重跑 Check-Rooms.cmd。请按可用内存、磁盘和 CPU 选择间数。不要删除或转移房间身份文件。
9. 将新版冰桑启动器.exe 发给所有玩家，客户端签名版 {version}。大厅可创建或加入房间、选图、调节难度与人数、设置房间密码、准备、转让房主、移出成员。房主等队友准备后开始。断开返回大厅，点返回主菜单可回原菜单，点房间大厅可再进入。原版客户端安装目录和键位保留。
10. 原生数字菜单展开时让道具栏暂时让位，关掉菜单后按当前冷却和数量恢复。底部 F 提示在有倒计时时避让，普通对局保持底部居中。
11. 已有 R13g 的服根更新 8 个文件，无新增独立 FastDL 资源。R12 直升的独立下载站按 FastDL-R12-to-R14.csv 同步 253 个游戏资源，保留路径和大小写。R12-to-R14.csv 用于逐项核对。下面保留此前的累计功能说明。

""" + history.rstrip() + """

回退前先运行 Stop-Rooms.cmd，使用本包 Restore-Server.cmd。保留此解压目录、.bingsang-current-update、数据库和私有目录。回退到旧服后请使用对应的旧客户端及启动器。已记录的新版清单会阻止降级，请在旧版本的独立安装副本上验证回退。
""")


def seal(args):
    if digest(args.previous) != BASE or not re.fullmatch('[0-9a-f]{40}', args.source):
        raise ValueError('Expected original R13g archive and reviewed commit')
    work = folder(args.output)
    pkg, extra = folder(work/DIRECTORY), folder(work/'inputs')
    with zipfile.ZipFile(args.previous) as z:
        old_files = {name.split('/', 1)[1]: z.read(name) for name in z.namelist() if name.startswith('CS-R13g/')}
    original = old_files.__getitem__
    old = json.loads(original('update-manifest.json'))
    if old['release'] != '20261225-R13g' or len(old['files']) != 598 or len(old['requiredBaseline']) != 810:
        raise ValueError('Unexpected baseline')
    manifest = json.loads(original('update-manifest.json'))
    rows = {x['path']: x for x in manifest['files']}
    baseline = {x['path']: x for x in manifest['requiredBaseline']}
    key = managed.public_key(original('release-public-key.xml'))
    old_client = args.contents / (rows[MANIFEST]['sha256'] + '.bin')
    previous = managed.verify(managed.checked(old_client, rows[MANIFEST]).read_bytes(), key)
    signed = args.signed.read_bytes()
    client = managed.verify(signed, key)
    retained = ('schema', 'bundleId', 'resources', 'plugins', 'gameAddress', 'engineSha256', 'clientSha256')
    if (any(previous[k] != client[k] for k in retained) or client['sequence'] <= previous['sequence']
            or client['bundleId'] != old['bundleId'] or len(client['files']) != 21):
        raise ValueError('Publication compatibility')
    manifest.update(release=RELEASE, sourceRevision=args.source, serverBaseRevision=old['sourceRevision'],
                    managedSequence=client['sequence'])
    changes = {MP: args.server, MANIFEST: args.signed, 'RoomHost.exe': args.host}
    for source in [args.server, args.host, args.setup]:
        managed.image(source)
    for path, op in ENTRIES.items():
        changes[path] = put(extra/path, command(op))
    for name, source in [(managed.LINK, args.link), (managed.UI, args.ui)]:
        row = dict(path=name, **managed.image(source))
        if row not in client['files'] or row in previous['files']:
            raise ValueError('Unexpected room DLL')
        changes['cs/launcher-public/' + managed.blob(row)] = source
    if any(r not in previous['files'] for r in client['files'] if r['path'] not in (managed.LINK, managed.UI)):
        raise ValueError('Unreviewed client changes')
    by_sha = {r['sha256']: args.contents/(r['sha256']+'.bin') for k, r in rows.items() if k not in changes}
    for path, data in changes.items():
        if path in baseline:
            raise ValueError('Change collides with required baseline')
        current = rows.get(path)
        prior = sorted(current['priorSha256'] + [current['sha256']]) if current else []
        h = digest(data)
        if h in prior:
            raise ValueError('Not a new version')
        rows[path] = dict(path=path, bytes=data.stat().st_size, sha256=h, priorSha256=prior)
        by_sha[h] = data
    manifest['files'] = sorted(rows.values(), key=lambda r: r['path'])
    all_rows = {**baseline, **rows}
    if len(rows) != 604 or len({k.lower() for k in all_rows}) != 1414:
        raise ValueError('Unexpected payload size or duplicate path')
    for r in client['files']:
        item = all_rows['cs/launcher-public/' + managed.blob(r)]
        if item['bytes'] != r['bytes'] or item['sha256'] != r['sha256']:
            raise ValueError('Incomplete signed client')
    path = put(pkg/'update-manifest.json', (json.dumps(manifest, ensure_ascii=False, indent=2)+'\n').encode())
    reports(original, pkg, rows, changes)
    print('Compressing', len(rows), 'paths,', len(by_sha), 'unique files', flush=True)
    cab = put(pkg/'data.cab', cabinet(work, rows, by_sha))
    setup = put(pkg/'CoinSetup.exe', args.setup.read_bytes())
    put(pkg/'Update-Server.ps1', installer(original, old, manifest, digest(path), digest(cab),
                                          rows[MP]['sha256'], digest(setup)))
    put(pkg/'Publication.ps1', check_client(original))
    put(pkg/'更新与安装.txt', notes(original, client['version']))
    for name in ['Install-Coins.cmd', 'Update-Server.cmd', 'Restore-Server.cmd', 'CompactPayload.ps1',
                 'Files.ps1', 'Hash.ps1', 'OperatorSettings.ps1', 'release-public-key.xml',
                 'LICENSE-PostgreSQL.txt', 'LICENSE-OpenSSL.txt']:
        put(pkg/name, original(name))
    runpy.run_path(str(ROOT/'tools/server-update-lifecycle/package.py'))['enable'](pkg, refresh_sums=True)
    actual = {p.name: digest(p) for p in pkg.iterdir() if p.is_file() and p.stat().st_nlink == 1}
    if len(actual) != 20 or len(list(pkg.iterdir())) != 20:
        raise ValueError('Unexpected output files')
    out = work/NAME
    with zipfile.ZipFile(out, 'x', compression=zipfile.ZIP_DEFLATED, compresslevel=8) as archive:
        for name in sorted(actual):
            archive.write(pkg/name, DIRECTORY+'/'+name,
                          compress_type=zipfile.ZIP_STORED if name.endswith('.cab') else zipfile.ZIP_DEFLATED)
    reopened = folder(folder(work/'reopened')/DIRECTORY)
    with zipfile.ZipFile(out) as archive:
        if sorted(archive.namelist()) != sorted(DIRECTORY+'/'+n for n in actual):
            raise ValueError('ZIP content')
        for name, expected in actual.items():
            if digest(put(reopened/name, archive.read(DIRECTORY+'/'+name))) != expected:
                raise ValueError('ZIP round trip')
    expanded = folder(work/'expanded')
    system('expand.exe', [reopened/'data.cab', '-F:*', expanded], work)
    if {p.name for p in expanded.iterdir()} != {h+'.bin' for h in by_sha}:
        raise ValueError('CAB content')
    for h, p in by_sha.items():
        if digest(expanded/(h+'.bin')) != h or digest(p) != h:
            raise ValueError('CAB round trip')
    if digest(args.previous) != BASE:
        raise ValueError('Previous archive changed')
    result = dict(success=True, source=args.source, client=client['version'], sequence=client['sequence'],
                  release=RELEASE, sha256=digest(out), bytes=out.stat().st_size, files=len(rows),
                  unique=len(by_sha), baseline=len(baseline), fastdl=253, changes=sorted(changes),
                  hashes={k: digest(p) for k, p in changes.items()}, setup=digest(setup), previous=BASE)
    put(work/'sealed.json', (json.dumps(result, indent=2)+'\n').encode())
    print('Verified ZIP and CAB', result['sha256'], result['bytes'], flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for argument in ['previous', 'contents', 'signed', 'host', 'link', 'ui', 'server', 'setup', 'output']:
        parser.add_argument('--'+argument, type=lambda p: Path(p).absolute(), required=True)
    parser.add_argument('--source', required=True)
    seal(parser.parse_args())
