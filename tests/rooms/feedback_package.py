"""Offline verification of paired and game-only one-click updates."""
import argparse
import csv
import hashlib
import io
import json
from pathlib import Path
import struct
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools' / 'rooms'))
from feedback_update import (ADMIN, CLASSIC_MEDIA, CLASSIC_SHA, FLASH, MANIFEST, MP, R14B, R14C,
                             R14D, R14D_ADMIN, R14D_GAME, R14D_LINK, R14E, R14F, RELEASES, VOTE, app_tool,
                             check_classic)
import managed
from package import digest, system
from soul_update import check


def embedded(exe, expected):
    # Windows .NET manifest resources carry a little-endian byte count.
    # Match the entire package digest, never trust a coincidental ZIP header.
    raw = exe.read_bytes()
    pos = 4
    while (pos := raw.find(b'PK\x03\x04', pos)) != -1:
        size, = struct.unpack_from('<I', raw, pos - 4)
        if 0 < size <= len(raw) - pos:
            data = memoryview(raw)[pos:pos+size]
            if managed.sha(data) == expected:
                return zipfile.ZipFile(io.BytesIO(data))
        pos += 4
    raise ValueError('No matching installer resource')


def verify_classic(rows, sealed, game):
    check(sealed['roomProtocol'] == 2 and sealed['fastdl'] == 4 and sealed['classic'] == CLASSIC_SHA,
          'Unexpected classic room release')
    previous = {MP: R14D.accepted[MP], 'RoomHost.exe': R14D.accepted['RoomHost.exe'],
                VOTE: R14D.accepted[VOTE], ADMIN: R14D_ADMIN, MANIFEST: R14D_GAME}
    for name, sha in previous.items():
        check(sha in rows[name]['priorSha256'] and sha != rows[name]['sha256'],
              'Broken R14d upgrade path for ' + name)
        if name != MANIFEST:
            check(rows[name]['sha256'] == R14E.accepted[name], 'Wrong server file ' + name)
    check(all(sealed[field] == rows[name]['sha256'] for field, name in
              [('host', 'RoomHost.exe'), ('server', MP), ('vote', VOTE), ('admin', ADMIN)]),
          'Server receipt and payload disagree')
    clients = {managed.UI: R14D.accepted[managed.UI], managed.LINK: R14D_LINK}
    new_blobs = set()
    for name, former in clients.items():
        image = R14E.accepted[name]
        check([r['sha256'] for r in game['files'] if r['path'] == name] == [image],
              'Mismatched managed client ' + name)
        for sha in (former, image):
            blob = 'cs/launcher-public/' + managed.blob({'path': name, 'sha256': sha})
            check(rows[blob]['sha256'] == sha and not rows[blob]['priorSha256'], 'Broken blob ' + name)
            if sha == image:
                new_blobs.add(blob)
    assets = {p.removeprefix('cs/cstrike/'): r['sha256'] for p, r in rows.items()
              if p.startswith('cs/cstrike/maps/classic/') or p.removeprefix('cs/cstrike/') in CLASSIC_MEDIA}
    check_classic(assets)
    new_files = {'cs/cstrike/' + path for path in assets}
    check(not any(rows[p]['priorSha256'] for p in new_files) and
          sealed['changes'] == sorted(previous.keys() | new_blobs | new_files),
          'Unexpected classic migration inventory')


def verify(folder, build):
    for path in (folder, build):
        check(path.resolve() == path and path.is_relative_to(ROOT), 'Use plain workspace paths')
    receipt = json.loads((build / 'verified.json').read_bytes())
    sealed = json.loads((build / 'sealed.json').read_bytes())
    operator = folder / '冰桑一键更新开服.exe'
    player = folder / '玩家' / '冰桑启动器.exe'
    check(receipt['verified'] and digest(operator) == receipt['sha256'] and
          operator.stat().st_size == receipt['bytes'], 'Wrong operator program')
    game_only = sealed['release'] == R14F.name
    delta = game_only and 'deltaBase' in sealed
    if game_only:
        check(not player.exists() and 'player' not in sealed and 'launcher' not in sealed and
              sealed['parts'] == 0 and sealed['fastdl'] == 0, 'Unexpected player in a game-only release')
    else:
        check(digest(player) == sealed['player'], 'Wrong player program')
    with embedded(operator, receipt['package']) as archive:
        names = archive.namelist()
        check(len(names) == len(set(names)) and all(
            item.filename == Path(item.filename).name and 0 < item.file_size < 134217728
            for item in archive.infolist()), 'Unexpected archive layout')
        sums = archive.read('SHA256SUMS.txt').decode().splitlines()
        table = {name: sha for sha, name in (row.split('  ', 1) for row in sums)}
        check(len(table) == len(sums) == len(names)-1 and
              set(table) == set(names) - {'SHA256SUMS.txt'}, 'Invalid internal checksum table')
        for name, expected in table.items():
            with archive.open(name) as stream:
                check(hashlib.file_digest(stream, 'sha256').hexdigest() == expected, 'Damaged ' + name)
        check(table['update-manifest.json'] == receipt['manifest'] and
              table['data.cab'] == receipt['payload'] and table['CoinSetup.exe'] == receipt['setup'],
              'Release pins differ')
        doc = json.loads(archive.read('update-manifest.json'))
        release = next((r for r in RELEASES if r.name == doc['release']), None)
        check(release is not None and release.name == receipt['release'] == sealed['release'] and
              sealed['previousManifest'] == release.previous and
              doc['managedSequence'] == release.sequence == sealed['sequence'] and
              doc['sourceRevision'] == sealed['source'], 'Wrong game version')
        rows = {item['path']: item for item in doc['files']}
        required = {item['path']: item for item in doc['requiredBaseline']}
        all_rows = {**required, **rows}
        footprint = R14E.game_files + 1 if delta else release.game_files
        count = 3 if delta else footprint
        check(len(rows) == len(doc['files']) == sealed['files'] == count and
              len(required) == len(doc['requiredBaseline']) == sealed['baseline'] == 809 + footprint - count and
              len({p.casefold() for p in (*rows, *required)}) == footprint + 809, 'Game inventory mismatch')
        check(all(all_rows[k]['sha256'] == release.accepted[k] for k in (VOTE, MP, 'RoomHost.exe', FLASH)) and
              (VOTE in required) == delta and all_rows[VOTE]['priorSha256'] and all_rows['RoomHost.exe']['priorSha256'],
              'Vote or host upgrade would be incomplete')
        key = managed.public_key(archive.read('release-public-key.xml'))
        app = None
        if game_only:
            check('launcher.json' not in table and not any(n.endswith('.bin') for n in names) and
                  'launcherSha256' not in doc and doc['launcherPolicy'] == 'preserve' and
                  not any(n.startswith('cs/launcher-public/parts/') or n == 'cs/launcher-public/app.json'
                          for n in all_rows), 'Embedded launcher content')
            check(archive.read('Lifecycle.ps1') == (ROOT/'tools/server-update-lifecycle/Lifecycle.ps1').read_bytes() and
                  all(name in (required if delta else rows) for name in ('RoomHost.exe', 'Start-Rooms.cmd')),
                  'Room startup must verify the supplied or retained service and entry script')
            check(doc.get('deltaBase') == sealed.get('deltaBase') == (R14E.name if delta else None),
                  'Unexpected predecessor for incremental update')
            ui = 'cs/launcher-public/' + managed.blob({'path': managed.UI, 'sha256': R14F.accepted[managed.UI]})
            check(sealed['changes'] == sorted([MANIFEST, MP, ui]) and
                  (not delta or set(rows) == set(sealed['changes'])) and
                  R14E.accepted[MP] in rows[MP]['priorSha256'] and
                  (R14E.accepted[managed.UI] in {r['sha256'] for r in all_rows.values()}) == delta and
                  (not delta or (rows[MP]['priorSha256'] == [R14E.accepted[MP]] and
                                 len(rows[MANIFEST]['priorSha256']) == 1)) and
                  all_rows[ADMIN]['sha256'] == sealed['admin'] == R14E.accepted[ADMIN] and
                  sealed['link'] == R14E.accepted[managed.LINK] and
                  sealed['roomProtocol'] == 2 and sealed['classic'] == CLASSIC_SHA,
                  'Unexpected change outside signed game or server DLL')
            check_classic({p.removeprefix('cs/cstrike/'): r['sha256'] for p, r in all_rows.items()
                           if p.startswith('cs/cstrike/maps/classic/') or p.removeprefix('cs/cstrike/') in CLASSIC_MEDIA})
        else:
            check(table['launcher.json'] == doc['launcherSha256'], 'Missing launcher pin')
            app = app_tool.verify(archive.read('launcher.json'), key)
            check(app['product'] == app_tool.PRODUCT and app['bundleId'] == doc['bundleId'] and
                  app['version'] == sealed['launcher'] and app['sha256'] == sealed['player'] and
                  app['bytes'] == player.stat().st_size, 'Mismatched launcher channel')
        if release is R14D:
            prior = R14C.accepted[managed.UI]
            upgraded = R14D.accepted[managed.UI]
            path = 'cs/launcher-public/' + managed.blob({'path': managed.UI, 'sha256': upgraded})
            check(rows[MP]['sha256'] == R14C.accepted[MP] and
                  prior in {r['sha256'] for r in rows.values()} and
                  rows[path]['sha256'] == upgraded and not rows[path]['priorSha256'] and
                  sealed['changes'] == sorted([MANIFEST, path]),
                  'Expected only a signed game manifest and the new crosshair client')
        if release in (R14C, R14D, R14E):
            check(R14B.accepted[MP] in rows[MP]['priorSha256'] and
                  R14B.accepted[managed.UI] in {r['sha256'] for r in rows.values()} and
                  app['version'] == '2026.12.26.10' and len(app['parts']) == 38 and
                  sealed['fastdl'] == (4 if release is R14E else 0), 'Incorrect R14b migration')
        exact = {'CoinSetup.exe', 'CompactPayload.ps1', 'data.cab', 'Files.ps1', 'Hash.ps1',
                 'launcher.json', 'LauncherChannel.ps1', 'LICENSE-OpenSSL.txt', 'LICENSE-PostgreSQL.txt',
                 'Lifecycle.ps1', 'OpenLobby.ps1', 'OperatorSettings.ps1', 'Publication.ps1',
                 'release-public-key.xml', 'SHA256SUMS.txt', 'update-manifest.json', 'Update-Server.ps1'}
        if game_only:
            exact.remove('launcher.json')
        else:
            exact.update(h + '.bin' for h in app['parts'])
            with player.open('rb') as reader:
                for part in app['parts']:
                    block = archive.read(part + '.bin')
                    check(block == reader.read(app_tool.BLOCK) and managed.sha(block) == part, 'Broken player block')
                check(not reader.read(1), 'Incomplete player')
        check(set(names) == exact, 'Unexpected installer content')
        # Recheck the actual CAB from the delivered program even after the
        # builder's extraction cache has been retired.
        scratch = ROOT / 'build'
        check(scratch.resolve() == scratch, 'Use a plain workspace scratch directory')
        with tempfile.TemporaryDirectory(prefix='feedback-check-', dir=scratch) as tmp:
            working = Path(tmp)
            check(working.resolve() == working and working.parent == scratch, 'Invalid scratch path')
            cab = working / 'data.cab'
            with cab.open('xb') as stream:
                stream.write(archive.read('data.cab'))
            check(digest(cab) == receipt['payload'], 'CAB changed during extraction')
            payload = working / 'files'
            payload.mkdir()
            system('expand.exe', [cab, '-F:*', payload], working)
            check({p.name for p in payload.iterdir()} == {row['sha256'] + '.bin' for row in rows.values()},
                  'Unexpected extracted inventory')
            for row in rows.values():
                managed.checked(payload / (row['sha256'] + '.bin'), row)
            game = managed.verify((payload / (rows[MANIFEST]['sha256'] + '.bin')).read_bytes(), key)
    check(game['sequence'] == release.sequence and game['version'] == release.version and
          game['bundleId'] == doc['bundleId'] and (game_only or game['bundleId'] == app['bundleId']) and
          (len(game['files']), len(game['plugins']), len(game['resources'])) == (21, 12, 266),
          'Game channel mismatch')
    if game_only and not delta:
        active = {'cs/launcher-public/' + managed.blob(row) for row in game['files']}
        check(active == {p for p in all_rows if p.startswith('cs/launcher-public/blobs/')},
              'Unused or missing game library')
    for row in game['files']:
        target = all_rows['cs/launcher-public/' + managed.blob(row)]
        check((row['sha256'], row['bytes']) == (target['sha256'], target['bytes']), 'Missing game blob')
    check([x['sha256'] for x in game['files'] if x['path'] == managed.UI] ==
          [release.accepted[managed.UI]] == [sealed['ui']] and
          [x['sha256'] for x in game['files'] if x['path'] == managed.LINK] == [sealed['link']],
          'Missing client fix or room library')
    counts = [('R12', 326), ('R14', 73), ('R14a', 1)]
    if release is R14E:
        verify_classic(rows, sealed, game)
    if release in (R14E, R14F):
        counts = [] if delta else [('R12', 330), ('R14', 77), ('R14a', 5), ('R14d', 4)]
    full = None
    for prefix, n in counts:
        with (folder / ('FastDL-' + prefix + '-to-' + release.label + '.csv')).open(encoding='utf-8-sig', newline='') as f:
            data = list(csv.reader(f))[1:]
        if full is None:
            full = data
        check(len(data) == len({x[0].casefold() for x in data}) == n and data == full[-n:] and
              (FLASH in {x[1] for x in data}) == (prefix != 'R14d'), 'Wrong external FastDL list')
        if release in (R14E, R14F):
            check(tuple(x[0] for x in data[-4:]) == CLASSIC_MEDIA and
                  all(not x[0].casefold().startswith('maps/classic/') for x in data),
                  'Only the two sounds and two images should be added to FastDL')
        for rel, name, size, sha in data:
            check(name == 'cs/cstrike/' + rel and (int(size), sha) == (rows[name]['bytes'], rows[name]['sha256'])
                  and Path(name).suffix.lower() not in {'.dll', '.amxx', '.exe', '.ini', '.cmd', '.ps1', '.cfg'},
                  'FastDL content differs')
    return dict(release=doc['release'], game=game['sequence'], app=app['version'] if app else None, parts=len(app['parts']) if app else 0,
                files=len(rows), required=len(required), archive=len(names), verified=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--folder', required=True, type=Path)
    parser.add_argument('--build', required=True, type=Path)
    args = parser.parse_args()
    print(json.dumps(verify(args.folder.absolute(), args.build.absolute())))
