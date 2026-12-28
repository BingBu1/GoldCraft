"""Seal R14b through R14d from an issued predecessor and two signed channels."""
import argparse
import csv
from dataclasses import dataclass
import hashlib
import importlib.util
import io
import json
from pathlib import Path
import re

import managed
import oneclick
from package import DIRECTORY, MANIFEST, MP, ROOT, cabinet, digest, folder, once, put, system, utf
from soul_update import check, product, read

HERE = Path(__file__).resolve().parent
APP_TOOL = ROOT / 'tools/client-launcher/publish_app.py'
spec = importlib.util.spec_from_file_location('publish_app', APP_TOOL)
app_tool = importlib.util.module_from_spec(spec)
spec.loader.exec_module(app_tool)

VOTE = 'cs/cstrike/addons/amxmodx/plugins/scenario_difficulty_vote.amxx'
FLASH = 'cs/cstrike/sprites/muzzleflash12.spr'
ACCEPTED_B = {
    VOTE: '5ff4dbde0581d03e231096f57cb74308b5c81bace85ed31d730d50895f6addf8',
    FLASH: '6237d10ec4d3f81a27a4fd56efa31c5195de1106e454154777aaaa8f767030f0',
    MP: 'b2d0469e4540a2e8f67aac78b555d6e83ca3cbf4a5c0c1ac39be3666744ba630',
    managed.UI: 'dd0f97291d6467df43e7e3fedc4ce0fa7d8ff1f62433613f764d1c41f322c092',
    'RoomHost.exe': 'd8da307f70a9ecb2f5b025b009f3038ebdaefcfd918b66a0f386f819ce0bc42e',
}


@dataclass(frozen=True)
class Release:
    name: str
    sequence: int
    version: str
    previous: str
    base_sequence: int
    game_files: int
    accepted: dict

    @property
    def label(self):
        return self.name.split('-')[-1]


R14B = Release('20261226-R14b', 2026122601, '2026.12.26.1',
               '42b99801ee5f1a144fcebcced988b3e39f9a1fcac2efe03c4c4baf8c9db76aaa',
               2026122503, 681, ACCEPTED_B)
R14C = Release('20261227-R14c', 2026122701, '2026.12.27.1',
               '8e08040bbcab26eafb7fb1f07bffdc81543e3070866e6c2b7978182d5690dd84',
               R14B.sequence, 682, {
                   **ACCEPTED_B,
                   MP: 'dc1d94f32bfeea0e6ac40fb7146207eaaa79c1dd1be75d257f86e5e41ca1e0ee',
                   managed.UI: 'c68c51224c12151356b273602ef951c944339e7df18523b9bea632636112b309',
               })
R14D = Release('20261228-R14d', 2026122801, '2026.12.28.1',
               '24f3f8e4dcc9d6a48d95f072496ee6c7f7d0df97ff7954923a8f8d46b09e4e97',
               R14C.sequence, 683, {
                   **R14C.accepted,
                   managed.UI: '8749099d0ae627601e02d955c370c374596c6152556ddf280a2939401cb1c652',
               })
RELEASES = (R14B, R14C, R14D)


def game(args, doc, public, release):
    rows = {row['path']: row for row in doc['files']}
    baseline = {row['path']: row for row in doc['requiredBaseline']}
    if release is R14B:
        check(len(rows) == 678 and len(baseline) == 810 and VOTE in baseline, 'Expected R14a')
        rows[VOTE] = baseline.pop(VOTE)
    else:
        prior = R14C if release is R14D else R14B
        check(doc['release'] == prior.name and len(rows) == prior.game_files and len(baseline) == 809 and
              all(rows[p]['sha256'] == prior.accepted[p] for p in (MP, VOTE, FLASH, 'RoomHost.exe')),
              'Expected issued ' + prior.label)
    sources = {}
    for row in doc['files']:
        sha = row['sha256']
        sources[sha] = managed.checked(args.base / 'bins' / (sha + '.bin'), row)
    old = managed.verify(sources[rows[MANIFEST]['sha256']].read_bytes(), public)
    ui = product(args.client_receipt, 'CSOLSupport.dll')
    server = product(args.server_receipt, 'mp.dll')
    products = {MP: server, VOTE: args.vote, FLASH: args.flash, 'RoomHost.exe': args.host}
    check({k: digest(p) for k, p in {**products, managed.UI: ui}.items()} == release.accepted,
          'Supply the tested launcher host and the accepted feedback products')
    check(read(args.host.parent / 'receipt.json')['products'][args.host.name] == digest(args.host),
          'Room host receipt differs')
    if release is R14C:
        # These three are already managed by R14b. Keep their complete install history.
        products = {MP: server}
    elif release is R14D:
        # Client-only update. A new MP history entry would discard a
        # supported predecessor even though the game server is unchanged.
        check([x['sha256'] for x in old['files'] if x['path'] == managed.UI] == [R14C.accepted[managed.UI]],
              'Expected the issued R14c client')
        products = {}
    new = managed.verify(args.signed.read_bytes(), public)
    replacement = {'path': managed.UI, **managed.image(ui)}
    expected = [replacement if x['path'] == managed.UI else x for x in old['files']]
    check(old['sequence'] == doc['managedSequence'] == release.base_sequence and len(expected) == 21 and
          len(old['resources']) == 266 and len(old['plugins']) == 12 and old['bundleId'] == doc['bundleId'] and
          new == dict(old, files=expected, version=release.version, sequence=release.sequence),
          'Unexpected change in signed game release')
    products[MANIFEST] = args.signed
    products['cs/launcher-public/' + managed.blob(replacement)] = ui
    for path, src in products.items():
        before = rows.get(path)
        prior = sorted(set(before['priorSha256'] + [before['sha256']])) if before else []
        sha = digest(src)
        check(sha not in prior and path not in baseline, 'Unexpected baseline or replacement')
        rows[path] = dict(path=path, bytes=src.stat().st_size, sha256=sha, priorSha256=prior)
        sources[sha] = src
    check(len(rows) == release.game_files and len(baseline) == 809 and
          len({name.casefold() for name in (*rows, *baseline)}) == release.game_files + 809, 'Unexpected install footprint')
    all_files = {**baseline, **rows}
    for item in expected:
        row = all_files['cs/launcher-public/' + managed.blob(item)]
        check((item['bytes'], item['sha256']) == (row['bytes'], row['sha256']), 'Missing game component')
    link, = [row['sha256'] for row in expected if row['path'] == managed.LINK]
    doc.update(release=release.name, serverBaseRevision=doc['sourceRevision'], sourceRevision=args.source,
               managedSequence=release.sequence, files=[rows[k] for k in sorted(rows)], requiredBaseline=list(baseline.values()))
    retained = {q['sha256'] for q in rows.values()}
    return rows, {h: sources[h] for h in retained}, sorted(products), link


def launcher(args, build, doc, public):
    envelope = (args.channel / 'app.json').read_bytes()
    app = app_tool.verify(envelope, public)
    check(app['product'] == app_tool.PRODUCT and app['bundleId'] == doc['bundleId'] and
          0 < app['bytes'] == args.player.stat().st_size <= app_tool.LIMIT and
          app['version'] == app_tool.file_version(args.player) and
          tuple(map(int, app['version'].split('.'))) >= (2026, 12, 26, 9), 'Unexpected launcher')
    # Store individually bounded blocks. The CAB only carries the game.
    dest = build / DIRECTORY
    seen = set()
    whole = hashlib.sha256()
    with args.player.open('rb') as stream:
        for sha in app['parts']:
            part = stream.read(app_tool.BLOCK)
            check(part and managed.sha(part) == sha, 'Launcher block mismatch')
            src = args.channel / 'parts' / (sha + '.bin')
            check(src.resolve() == src and digest(src) == sha, 'Staging block changed')
            whole.update(part)
            if sha not in seen:
                put(dest / src.name, part)
                seen.add(sha)
        check(not stream.read(1) and whole.hexdigest() == app['sha256'], 'Incorrect player image')
    doc['launcherSha256'] = managed.sha(envelope)
    return app, envelope


def fastdl(args, build, original, rows, label):
    table = list(csv.reader(io.StringIO(original.decode('utf-8-sig'))))
    check(len(table) == 254, 'Expected original R14 FastDL list')
    table[0][-1] = label + ' SHA-256'
    supplied = list(csv.reader(io.StringIO(args.fastdl.read_text('utf-8-sig'))))[1:]
    check(len(supplied) == 72, 'Expected R14a FastDL additions')
    flash = [FLASH.removeprefix('cs/cstrike/'), FLASH, str(rows[FLASH]['bytes']), rows[FLASH]['sha256']]
    combined = table[1:] + supplied + [flash]
    check(len({line[1].casefold() for line in combined}) == 326, 'Duplicate FastDL path')
    for rel, path, size, sha in combined:
        check('cs/cstrike/' + rel == path and not path.endswith(('.dll', '.amxx', '.exe')) and
              rows[path]['sha256'] == sha and str(rows[path]['bytes']) == size, 'Invalid FastDL entry')
    for base, count in [('R12', 326), ('R14', 73), ('R14a', 1)]:
        out = io.StringIO(newline='')
        csv.writer(out, lineterminator='\r\n').writerows([table[0], *combined[-count:]])
        put(build / ('FastDL-' + base + '-to-' + label + '.csv'), out.getvalue().encode('utf-8-sig'))


def installer(files, manifest, cab, mp, release=R14B):
    source = files['Update-Server.ps1'].decode('utf-8-sig').replace('\r\n', '\n')
    old = json.loads(files['update-manifest.json'])
    prior_mp, = [row['sha256'] for row in old['files'] if row['path'] == MP]
    source = once(source, '20261225-R14', release.name, 2)
    source = once(source, managed.sha(files['update-manifest.json']), managed.sha(manifest))
    source = once(source, managed.sha(files['data.cab']), managed.sha(cab))
    source = once(source, prior_mp, mp)
    source = once(source, '$lock=$null', ". (Join-Path $PSScriptRoot 'LauncherChannel.ps1')\n$lock=$null")
    source = once(source, "    $state=Under $target '.bingsang-current-update/",
                  "    Open-LauncherChannel\n    $state=Under $target '.bingsang-current-update/")
    source = once(source, '    return $result\n}', '    Get-LauncherChanges\n    return $result\n}')
    source = once(source, "        if($row.kind -ceq 'payload'){",
                  "        if($row.kind -ceq 'launcher'){Check-LauncherJournal $row}\n"
                  "        elseif($row.kind -ceq 'payload'){")
    source = once(source, "if($_.path -ceq 'cs/launcher-public/manifest.json'){3}",
                  "if($_.path -ceq $appName){4}elseif($_.path -ceq 'cs/launcher-public/manifest.json'){3}")
    source = once(source, '                $source=Payload-Source $row.path\n',
                  "                $source=if($row.kind -ceq 'launcher'){Launcher-Source $row.path}"
                  "else{Payload-Source $row.path}\n")
    source = once(source, 'Restore-Files $target $state $journal', 'Restore-Release $target $state $journal', 3)
    source = once(source, '    finally{Close-CompactPayload}',
                  '    finally{if($appLock){$appLock.Dispose()};Close-CompactPayload}')
    return utf(source)


def seal(args, files, build):
    helper = HERE / 'LauncherChannel.ps1'
    tools = {str(p.relative_to(ROOT)): digest(p) for p in (
        Path(__file__), helper, Path(managed.__file__), HERE / 'soul_update.py', APP_TOOL,
        ROOT / 'tools/client-launcher/managed_release.py', Path(oneclick.__file__), HERE / 'package.py')}
    check(re.fullmatch('[0-9a-f]{40}', args.source), 'Missing reviewed source revision')
    previous = args.base / 'update-manifest.json'
    check(previous.resolve() == previous, 'Unexpected manifest path')
    pin = digest(previous)
    release = next((r for r in RELEASES if r.previous == pin), None)
    check(release is not None, 'Expected an issued R14a, R14b or R14c manifest')
    doc = read(previous)
    public = managed.public_key(files['release-public-key.xml'])
    rows, sources, changes, link = game(args, doc, public, release)
    app, envelope = launcher(args, build, doc, public)
    if release is R14D:
        check(changes == sorted([MANIFEST, 'cs/launcher-public/' + managed.blob(
                  {'path': managed.UI, 'sha256': release.accepted[managed.UI]})]) and
              doc['launcherSha256'] == read(previous)['launcherSha256'], 'R14d is client-only')
    if release in (R14C, R14D):
        check(app['version'] == '2026.12.26.10' and
              app['sha256'] == '44f17d1e0d2eb11a38eaf52af176c1b81dfe5ec0e0b43c76da672b22a915efc5',
              'Expected the verified .10 player')
    check(digest(args.fastdl) == 'd2651eea3f87fa4823d114d436bc9b594029c76f73ee9ba8a5e9bffea32cc861',
          'Unexpected FastDL base')
    fastdl(args, build, files['FastDL-R12-to-R14.csv'], rows, release.label)
    manifest = (json.dumps(doc, ensure_ascii=False, indent=2) + '\n').encode()
    print('Packing', len(rows), 'game files and', len(app['parts']), 'launcher blocks', flush=True)
    work = folder(build / 'payload')
    cab = cabinet(work, rows, sources)
    out = folder(work / 'verify')
    system('expand.exe', [work / 'cab/data.cab', '-F:*', out], work)
    check({p.name for p in out.iterdir()} == {h + '.bin' for h in sources}, 'CAB file list mismatch')
    for h, p in sources.items():
        check(digest(out / (h + '.bin')) == h == digest(p), 'CAB round trip failed')
    payload = {'data.cab': cab, 'update-manifest.json': manifest, 'launcher.json': envelope,
               'LauncherChannel.ps1': utf(helper.read_text('utf-8-sig')),
               'Update-Server.ps1': installer(files, manifest, cab, rows[MP]['sha256'], release)}
    files.update(payload)
    result = dict(verified=True, release=release.name, previous=oneclick.SERVER, previousManifest=release.previous,
                  source=args.source, sequence=release.sequence, files=len(rows), unique=len(sources),
                  baseline=len(doc['requiredBaseline']), fastdl=int(release is R14B), ui=release.accepted[managed.UI], link=link,
                  server=rows[MP]['sha256'], vote=rows[VOTE]['sha256'], host=rows['RoomHost.exe']['sha256'],
                  launcher=app['version'], player=app['sha256'], parts=len(app['parts']),
                  sealed={name: managed.sha(data) for name, data in payload.items()}, changes=changes, tools=tools)
    put(build / 'sealed.json', (json.dumps(result, indent=2) + '\n').encode())
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for flag in ('server', 'base', 'signed', 'server-receipt', 'client-receipt', 'flash', 'vote',
                 'host', 'player', 'channel', 'fastdl', 'setup', 'output'):
        parser.add_argument('--' + flag, type=lambda x: Path(x).absolute(), required=True)
    parser.add_argument('--source', required=True)
    args = parser.parse_args()
    for path in vars(args).values():
        if isinstance(path, Path):
            check(path.resolve() == path and path.is_relative_to(ROOT), 'Expected isolated workspace paths')
    oneclick.create(args.server, args.setup, args.output, upgrade=lambda files, build: seal(args, files, build))


if __name__ == '__main__':
    main()
