"""Offline verification of paired and game-only one-click updates."""
import argparse
import base64
import gzip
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
                             MODULE, R5_MODULE, R14F_RENDERER, R14F_SETUP, R15, check_classic, enchant_server, r15_pins)
from horde_update import SERVER as H15_SERVER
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


def verify_r15_installer(archive, table, pins):
    # Normalize the four variable pins, then verify the entire R15 script
    # including its explicit map-only option and unchanged lifecycle.
    script = archive.read('Update-Server.ps1')
    for current, issued, count in [
            (R15.name, R14F.name, 2), (pins['mp'], R14F.accepted[MP], 1),
            (table['update-manifest.json'], R15.previous, 1),
            (table['data.cab'], 'f89d6ae08f604eef3b6a61bbaea43e4691731bb8411f2b974a76f959daefba8a', 1)]:
        check(script.count(current.encode()) == count, 'Unexpected installer pin')
        script = script.replace(current.encode(), issued.encode())
    check(managed.sha(script) == '8faca4758493b409843012b266a751a37b9d5e71f8fd3dfdf7f1ad6c24de3def'
          and table['OperatorSettings.ps1'] == 'f83bacdb9d635008add5df1364804a26a10b48befb9844d6493e86f0a99ce854'
          and table['LauncherChannel.ps1'] == '3841af69ca95d80368a71c8c54afa8defecdcfe56c616603a7ee788ea7a4d1c9'
          and table['OpenLobby.ps1'] == 'ca9ce38c537e4c525d75bb079bece2bfe373bd26c87199634a5ba5d03855dde1'
          and table['CoinSetup.exe'] == R14F_SETUP, 'Unexpected operator, room or database change')


def verify_r15(base, doc, sealed, game, payload, public, pins, delta):
    previous = base / 'update-manifest.json'
    check(previous.resolve() == previous and previous.is_relative_to(ROOT), 'Invalid cumulative baseline path')
    data = previous.read_bytes()
    check(managed.sha(data) == R15.previous, 'Require the issued R14f cumulative manifest')
    prior = json.loads(data)
    originals = {row['path']: row for row in prior['files']}
    signed = originals[MANIFEST]
    old = managed.verify(managed.checked(base / 'bins' / (signed['sha256'] + '.bin'), signed).read_bytes(), public)
    rows = {row['path']: row for row in doc['files']}

    def blob(path, digest):
        return 'cs/launcher-public/' + managed.blob(dict(path=path, sha256=digest))

    ui, renderer = blob(managed.UI, pins['ui']), blob(managed.RENDERER, pins['renderer'])
    retired = {blob(managed.UI, R14F.accepted[managed.UI]), blob(managed.RENDERER, R14F_RENDERER)}
    changes = {MP: pins['mp'], ADMIN: pins['admin'], MODULE: pins['module'], MANIFEST: rows[MANIFEST]['sha256'],
               ui: pins['ui'], renderer: pins['renderer']}
    media = pins['mediaFiles']
    check(sealed['media'] == pins['media'] and sealed['fastdl'] == len(media)
          and not media.keys() & (originals.keys() | changes.keys()) and
          all(rows[k] == dict(path=k, priorSha256=[], **v) for k, v in media.items()),
          'Unpinned media or incomplete R15 additions')
    changes.update((path, info['sha256']) for path, info in media.items())
    check(sealed['changes'] == sorted(changes) and sealed['roomProtocol'] == 2 and sealed['classic'] == CLASSIC_SHA
          and sealed['link'] == R14F.accepted[managed.LINK] and sealed['server'] == pins['mp']
          and all(sealed[k] == pins[k] for k in ('admin', 'module', 'ui', 'renderer', 'shader')),
          'Bad R15 component receipt')

    # Reconstruct the entire expected manifest, including every historical
    # digest, every unchanged row, the baseline release and the plugin list.
    expected = originals.copy()
    for name, digest_value in changes.items():
        history = [R5_MODULE] if name == MODULE else []
        if name in originals:
            before = originals[name]
            history = [before['sha256']] if delta else sorted(set(before['priorSha256'] + [before['sha256']]))
        if name == MP:
            history = sorted(set(history) | {H15_SERVER})
        check(digest_value not in history, 'Unchanged game product ' + name)
        expected[name] = dict(path=name, sha256=digest_value, bytes=rows[name]['bytes'], priorSha256=history)
    target = dict(prior, release=R15.name, serverBaseRevision=prior['sourceRevision'],
                  sourceRevision=pins['source'], managedSequence=R15.sequence)
    if delta:
        target['deltaBase'] = R14F.name
        target['requiredBaseline'] = prior['requiredBaseline'] + [
            dict(originals[k], baselineRelease=R14F.name) for k in sorted(originals.keys() - changes.keys())]
        target['files'] = [expected[k] for k in sorted(changes)]
    else:
        target['files'] = [expected[k] for k in sorted(expected.keys() - retired)]
    check(target == doc, 'R15 inventory, install history or baseline differs from R14f migration')

    def content(name):
        return payload / (rows[name]['sha256'] + '.bin')

    enchant_server(content(MP), content(ADMIN), content(MODULE), pins)
    managed.check_studio_clients(content(ui), content(renderer), pins)
    replacements = {key: dict(path=key, **managed.image(content(name)))
                    for key, name in [(managed.UI, ui), (managed.RENDERER, renderer)]}
    files = [replacements.get(row['path'], row) for row in old['files']]
    studio, = [r for r in game['resources'] if r['path'] == managed.STUDIO]
    compressed = base64.b64decode(studio['gzip'], validate=True)
    shader = gzip.decompress(compressed)
    check(set(studio) == {'path', 'bytes', 'sha256', 'gzip'} and compressed[4:8] == bytes(4)
          and len(shader) == studio['bytes'] and managed.sha(shader) == pins['shader'] == studio['sha256']
          and b'ComputeMinecraftEnchantGlint(' in shader and b'BlendStudioEnchant(' in shader,
          'Invalid inline Studio shader')
    resources = [studio if r['path'] == managed.STUDIO else r for r in old['resources']]
    check(resources != old['resources'] and game == dict(old, sequence=R15.sequence, version=R15.version,
          files=files, resources=resources), 'Only two client DLLs and one shader may change')


def verify(folder, build, *, base=None, pins_file=None, scratch=None):
    for path in (folder, build):
        check(path.resolve() == path and path.is_relative_to(ROOT), 'Use plain workspace paths')
    receipt = json.loads((build / 'verified.json').read_bytes())
    sealed = json.loads((build / 'sealed.json').read_bytes())
    operator = folder / '冰桑一键更新开服.exe'
    player = folder / '玩家' / '冰桑启动器.exe'
    check(receipt['verified'] and digest(operator) == receipt['sha256'] and
          operator.stat().st_size == receipt['bytes'], 'Wrong operator program')
    game_only = sealed['release'] in (R14F.name, R15.name)
    delta = game_only and 'deltaBase' in sealed
    if game_only:
        check(not player.exists() and 'player' not in sealed and 'launcher' not in sealed and
              sealed['parts'] == 0 and (sealed['release'] == R15.name or sealed['fastdl'] == 0), 'Unexpected player in a game-only release')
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
        accepted = release.accepted
        if release is R15:
            check(base is not None and pins_file is not None, 'R15 verification requires --base and --r15-pins')
            pins, pin_sha = r15_pins(pins_file, doc['sourceRevision'])
            check(pin_sha == sealed['pins'] and sealed['unique'] == len({r['sha256'] for r in rows.values()}),
                  'R15 receipt or unique payload count changed')
            accepted = {**accepted, MP: pins['mp'], managed.UI: pins['ui']}
            check(receipt['inputs'].get(str(Path('tools/rooms/OneClick.cs'))) ==
                  '5439c7b820930a34e03b6ce25623f2edd0c4680af64659688f238fe35086354f', 'Expected the R15 map-coin entry')
            verify_r15_installer(archive, table, pins)
        media = pins['mediaFiles'] if release is R15 else {}
        footprint = release.game_files + len(media)
        count = footprint
        if delta:
            footprint, count = (footprint + 2, 6 + len(media)) if release is R15 else (R14E.game_files + 1, 3)
        check(len(rows) == len(doc['files']) == sealed['files'] == count and
              len(required) == len(doc['requiredBaseline']) == sealed['baseline'] == 809 + footprint - count and
              len({p.casefold() for p in (*rows, *required)}) == footprint + 809, 'Game inventory mismatch')
        check(all(all_rows[k]['sha256'] == accepted[k] for k in (VOTE, MP, 'RoomHost.exe', FLASH)) and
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
            previous = R14F.name if release is R15 else R14E.name
            check(doc.get('deltaBase') == sealed.get('deltaBase') == (previous if delta else None),
                  'Unexpected predecessor for incremental update')
            if release is R14F:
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
        scratch = scratch or ROOT / 'build'
        check(scratch.resolve() == scratch and scratch.is_relative_to(ROOT / 'build'),
              'Use a plain workspace scratch directory')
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
            if release is R15:
                verify_r15(base, doc, sealed, game, payload, key, pins, delta)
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
          [accepted[managed.UI]] == [sealed['ui']] and
          [x['sha256'] for x in game['files'] if x['path'] == managed.LINK] == [sealed['link']],
          'Missing client fix or room library')
    counts = [('R12', 326), ('R14', 73), ('R14a', 1)]
    if release is R14E:
        verify_classic(rows, sealed, game)
    if release in (R14E, R14F, R15):
        counts = [] if delta else [('R12', 330), ('R14', 77), ('R14a', 5), ('R14d', 4)]
    if release is R15:
        counts = [(prefix, n + len(media)) for prefix, n in counts] + [('R14f', len(media))]
    full = None
    for prefix, n in counts:
        with (folder / ('FastDL-' + prefix + '-to-' + release.label + '.csv')).open(encoding='utf-8-sig', newline='') as f:
            data = list(csv.reader(f))[1:]
        if full is None:
            full = data
        check(len(data) == len({x[0].casefold() for x in data}) == n and data == full[-n:] and
              (FLASH in {x[1] for x in data}) == (prefix not in ('R14d', 'R14f')), 'Wrong external FastDL list')
        if media:
            check([x[1] for x in data[-len(media):]] == sorted(media), 'Missing R15 FastDL effects')
        if release in (R14E, R14F, R15):
            prior = data[:-len(media)] if media else data
            check((prefix == 'R14f' or tuple(x[0] for x in prior[-4:]) == CLASSIC_MEDIA) and
                  all(not x[0].casefold().startswith('maps/classic/') for x in data),
                  'Only the two sounds and two images should be added to FastDL')
        for rel, name, size, sha in data:
            check(name == 'cs/cstrike/' + rel and (int(size), sha) == (rows[name]['bytes'], rows[name]['sha256'])
                  and Path(name).suffix.lower() not in {'.dll', '.amxx', '.exe', '.ini', '.cmd', '.ps1', '.cfg', '.sql', '.glsl'},
                  'FastDL content differs')
    return dict(release=doc['release'], game=game['sequence'], app=app['version'] if app else None, parts=len(app['parts']) if app else 0,
                files=len(rows), required=len(required), archive=len(names), verified=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--folder', required=True, type=Path)
    parser.add_argument('--build', required=True, type=Path)
    parser.add_argument('--base', type=lambda p: Path(p).absolute(), help='R14f cumulative extraction for R15')
    parser.add_argument('--r15-pins', type=lambda p: Path(p).absolute(), help='Approved R15 build receipt')
    args = parser.parse_args()
    print(json.dumps(verify(args.folder.absolute(), args.build.absolute(), base=args.base, pins_file=args.r15_pins)))
