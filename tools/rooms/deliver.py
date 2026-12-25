"""Combine an already verified R14 server update and a single-file Windows launcher."""
from pathlib import Path
import argparse
import hashlib
import json
import zipfile

from package import DIRECTORY, NAME, RELEASE, digest, folder, put, utf

FULL = 'BingSang-CS-R14-Full-20261225.zip'
PLAYER = '冰桑启动器.exe'
GUIDE = '先看这里.txt'
INTRO = """冰桑大灾变 R14 · 房间系统

这是从 R12 起的累计更新。R13、R13a 至 R13g 无需逐个安装。
解压到服务器目录外。保留本目录用于回退。只给玩家发送 玩家 文件夹内的冰桑启动器.exe。

服主安装
1. 备份原服、数据库、角色、.bingsang-coins 和已有的 .bingsang-rooms。原单服如在运行，请先用原 Stop.cmd 正常关闭。
2. 如果 R13g 报过 Unexpected database result，或原金币库还没启用自动补字段，请在 CS-R14 中双击 Install-Coins.cmd。选择包含 Start.cmd、server-settings.json 和 cs 的原服根，用平时开服的 Windows 账号，在本机提示中输入 PostgreSQL 管理密码一次。该入口同时安装游戏更新。首次在本机建库也用它。保留原数据库与私有目录。
3. 如果之前已经用 R13g 成功启用自动补字段，双击 CS-R14 内的 Update-Server.cmd。若使用自管外部数据库，保留原配置，按完整说明核对权限。
4. 安装成功后，在原服根运行 Check-Rooms.cmd。检查通过后运行 Start-Rooms.cmd，出现 Lobby ready. 即可开放。关服用 Stop-Rooms.cmd。原单服和房间服务不要同时运行。
5. 原来的游戏 UDP 和更新下载 TCP 两条穿透继续使用。不要转发各房间的内部端口。默认两间并发，请为首次启动预留两份独立游戏目录的空间。开服使用原来的 Windows 账号，保留房间身份文件。
6. 详细设置、从 R12 起的更新内容、下载站清单与回滚办法见 CS-R14 内的 更新与安装.txt。

玩家进入
退出游戏并换用 玩家 文件夹中的新版冰桑启动器.exe。打开 Steam 并登录，确认原游戏目录，按启动器提示完成更新，点击“启动游戏”进入大厅。可以创建或加入房间，回到 CS 主菜单后也可以点击“房间大厅”。房主选好地图与难度，等队友准备后点开始。单人可以直接开局。
每间房有独立游戏进程，关卡、怪物、档位、投票各自运行。金币和四种永久道具跟随已验证的玩家账号。
"""


def combine(package, launcher, output):
    package = package.absolute()
    launcher = launcher.absolute()
    if package.resolve() != package or launcher.resolve() != launcher or launcher.name != PLAYER:
        raise ValueError('Use plain build products')
    receipt = json.loads((package/'sealed.json').read_bytes())
    server = package/NAME
    if (receipt['release'] != RELEASE or not receipt['success'] or receipt['sha256'] != digest(server)
            or receipt['bytes'] != server.stat().st_size):
        raise ValueError('Unverified server package')
    with launcher.open('rb') as stream:
        head = stream.read(64)
        stream.seek(int.from_bytes(head[60:64], 'little'))
        if head[:2] != b'MZ' or stream.read(6) != b'PE\0\0d\x86':
            raise ValueError('Expected a Windows x64 launcher')
    dest = folder(output)
    guide = put(dest/GUIDE, utf(INTRO))
    player = put(dest/PLAYER, launcher.read_bytes())
    full = dest/FULL
    expected = {GUIDE: digest(guide), '玩家/'+PLAYER: digest(player)}
    with zipfile.ZipFile(server) as source, zipfile.ZipFile(full, 'x', compression=zipfile.ZIP_DEFLATED,
                                                           compresslevel=8) as result:
        result.write(guide, GUIDE)
        result.write(player, '玩家/'+PLAYER, compress_type=zipfile.ZIP_STORED)
        for name in source.namelist():
            if (not name.startswith(DIRECTORY+'/') or name.count('/') != 1 or '..' in name
                    or ':' in name or '\\' in name or name in expected):
                raise ValueError('Unexpected update entry')
            data = source.read(name)
            expected[name] = hashlib.sha256(data).hexdigest()
            result.writestr(name, data, compress_type=zipfile.ZIP_STORED if name.endswith('.cab')
                            else zipfile.ZIP_DEFLATED)
    with zipfile.ZipFile(full) as verify:
        if len(expected) != 22 or sorted(verify.namelist()) != sorted(expected):
            raise ValueError('Incomplete distribution')
        for name, sha in expected.items():
            with verify.open(name) as stream:
                if hashlib.file_digest(stream, 'sha256').hexdigest() != sha:
                    raise ValueError('Changed distribution member')
    if digest(player) != digest(launcher) or digest(server) != receipt['sha256']:
        raise ValueError('Build input changed')
    result = dict(server=receipt['sha256'], release=RELEASE, archive=FULL, entries=len(expected),
                  sha256=digest(full), bytes=full.stat().st_size, launcher=digest(player),
                  launcherBytes=player.stat().st_size, verified=True)
    put(dest/'verified.json', (json.dumps(result, indent=2)+'\n').encode())
    print(json.dumps(result))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ['package', 'launcher', 'output']:
        parser.add_argument('--'+key, type=Path, required=True)
    a = parser.parse_args()
    combine(a.package, a.launcher, a.output)
