"""Seal paired releases through R14e and game-only R14f/R15 from a verified predecessor."""
import argparse
import csv
from dataclasses import dataclass
import hashlib
import importlib.util
import io
import json
from pathlib import Path
import re
import struct
import zlib

import managed
import oneclick
from package import DIRECTORY, MANIFEST, MP, ROOT, cabinet, digest, folder, once, put, system, utf
from soul_update import check, product, read

HERE = Path(__file__).resolve().parent
APP_TOOL = ROOT / 'tools/client-launcher/publish_app.py'
spec = importlib.util.spec_from_file_location('publish_app', APP_TOOL)
app_tool = importlib.util.module_from_spec(spec)
spec.loader.exec_module(app_tool)
FASTDL_TOOL = ROOT / 'tools/fastdl/common.py'
spec = importlib.util.spec_from_file_location('fastdl_common', FASTDL_TOOL)
fastdl_common = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fastdl_common)

VOTE = 'cs/cstrike/addons/amxmodx/plugins/scenario_difficulty_vote.amxx'
ADMIN = 'cs/cstrike/addons/amxmodx/plugins/goldcraft_scenario_admin.amxx'
R14D_ADMIN = 'f42d3bba3059cffd750e9ac3b7b5f4fefb71cada4d01e5eaaa41630db7eb905d'
R14D_GAME = '5d155ceee36ff059793986d22b798446f1f6aef5a2ceb75a484d2a3d9932f41a'
R14D_LINK = '55a9c234ffaca6bf0735a8a5753d8233218cb0dfa141b475249f1783207b2b90'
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
R14E = Release('20261228-R14e', 2026122804, '2026.12.28.4',
               '358a73790d4ce243d138883823f6f89e6777561e7fc6c9a4fd568d6dd65b7e9c',
               R14D.sequence, R14D.game_files + 69 + 2, {
                   FLASH: R14D.accepted[FLASH],
                   MP: '03da9c76ba975083bc718b7519f89063c2a292ff7311cee5acf22842fc9cb140',
                   VOTE: 'f6191b5390d2ec37701249bea1a472f1270c0b03ae00131fc73492a890c4420f',
                   ADMIN: '67b6ed32413fab970420b0c6e1d3b9107b23ff8ff7624a9181d4c4070e842e94',
                   'RoomHost.exe': '5c7d88dc55c010c9ff0e355dcdf1df116216d2b4c81ca9c4140ffa4f3916d9d2',
                   managed.LINK: '0e333dac0bcb2519d0ee5487f8bf5559bb4b7f202c2841fac5f2d7fd212d5493',
                   managed.UI: 'f37610d02c586e6427c290db589090724eaad98fc4ad4c0301bd93d68e73859d',
               })
# Only currently signed blobs travel in the cumulative release. Existing
# content-addressed copies stay on disk for each installation's rollback.
R14F_RETIRED = 9
R14F = Release('20261228-R14f', 2026122807, '2026.12.28.7',
               '659f810cf8e9ddea62d9e60f40f85f42b227b54c3f73166b809926284b1b7498',
               R14E.sequence, R14E.game_files + 1 - R14F_RETIRED, {
                   **R14E.accepted,
                   MP: '09661fe8fc51d650f680bd41a2f319adf2692f7d197fbec2b7881c68718780c0',
                   managed.UI: 'ca7a83d6eb7a551f490e73e360b67d2630135cb1e2d17d4eb4f7ff36130b7291',
               })
# R14f cumulative contains 21 active client blobs and no launcher blocks.
# The native AMXX module was last shipped by R5 and omitted from later manifests.
MODULE = 'cs/cstrike/addons/amxmodx/modules/goldcraft_amxx.dll'
R5_MODULE = '86670a3a1f3280adc15c5dcdf2c94face56a8f906329db8fa0f2013845a1eac0'
R14F_SETUP = '8714ad01e9c39db2ea6f601642aa4e62bd66fd5ca21191546e217d321454ec05'
R14F_RENDERER = '240d4fe4ae27c2649f33c5128c8563645979fa2ee71a997aca6994138d9337e3'
# The issued R14f-H15 patch changed only mp.dll and kept the R14f channel.
R14F_H15_MP = '5b642dc2c8a7d1749c010b8522e9d64edba4299ff00410f5603b91b09de5a6b7'
R15 = Release('20261229-R15', 2026122901, '2026.12.29.1',
              '261729d6c25a201076917fed7ce87e582aa1efd4902622a1a2d6374205ff582f',
              R14F.sequence, R14F.game_files + 1,
              {k: R14F.accepted[k] for k in (VOTE, FLASH, 'RoomHost.exe', managed.LINK)})
RELEASES = (R14B, R14C, R14D, R14E, R14F, R15)

# Four assets go to players. The map tables stay on the server.
CLASSIC_MEDIA = ('resource/csol/classic/v1/directitem.tga', 'resource/csol/classic/v1/level.tga',
                 'sound/zombi/TD_Buff.wav', 'sound/zombi/TD_Heal.wav')
CLASSIC_SHA = 'baae86792e8bb1f283ca6ef5774babf1b83c7be6e6811e74219a89645b3ab835'


def check_classic(inventory):
    expected = sorted(inventory.items())
    check(len(expected) == 69 and set(CLASSIC_MEDIA) <= inventory.keys() and
          managed.sha(json.dumps(expected, separators=(',', ':')).encode()) == CLASSIC_SHA,
          'Expected the verified 65 classic tables, two images and two sounds')


def classic_assets(root):
    check(root is not None and root.is_dir() and root.resolve() == root and root.is_relative_to(ROOT),
          'Supply the prepared cstrike directory with --classic-root')
    tables = root / 'maps/classic'
    check(tables.resolve() == tables and tables.is_dir(), 'Missing classic map directory')
    files = {path.relative_to(root).as_posix(): path for path in tables.iterdir()}
    check(len(files) == 65 and all(name.endswith('.cso') for name in files), 'Expected 65 classic tables')
    files.update((name, root / name) for name in CLASSIC_MEDIA)
    check(all(path.resolve() == path and path.is_file() for path in files.values()), 'Invalid classic file')
    check_classic({name: digest(path) for name, path in files.items()})
    return {'cs/cstrike/' + name: path for name, path in files.items()}


def classic_products(args, ui, server, old):
    check(args.admin is not None and args.host.name == 'RoomHost.exe',
          'Supply --admin and the matching v2 room build')
    link = args.host.with_name('RoomLink.dll')
    check(link.resolve() == link and link.is_file(), 'Missing v2 room client')
    room = read(args.host.parent / 'receipt.json')['products']
    check(room.get(link.name) == digest(link) and room.get(args.host.name) == digest(args.host),
          'Room components must come from one build')
    check({r['path']: r['sha256'] for r in old['files'] if r['path'] in (managed.UI, managed.LINK)} ==
          {managed.UI: R14D.accepted[managed.UI], managed.LINK: R14D_LINK},
          'Unexpected R14d client baseline')
    binaries = {MP: server, VOTE: args.vote, ADMIN: args.admin, 'RoomHost.exe': args.host}
    inputs = {**binaries, FLASH: args.flash, managed.UI: ui, managed.LINK: link}
    check({name: digest(path) for name, path in inputs.items()} == R14E.accepted,
          'Use the accepted classic release binaries and the R14d muzzle flash')
    return {**binaries, **classic_assets(args.classic_root)}, link


def check_media(files, *, sample_count=28):
    # Keep every issued R15 call pinned to the old bank. A post-R16d
    # caller must explicitly select the full set with both new voices.
    check(sample_count in (28, 30), 'Unknown enchantment sound bank')
    check(isinstance(files, dict) and 0 < len(files) < fastdl_common.MAX_FILES, 'Missing media inventory')
    sounds = {f'cs/cstrike/sound/goldcraft/ench/e{i:02}.wav' for i in range(1, sample_count + 1)}
    kinds = {'sound': '.wav', 'sprites': '.spr', 'models': '.mdl'}
    found = set()
    for path, info in files.items():
        match = re.fullmatch(r'cs/cstrike/(sound|sprites|models)/goldcraft/ench/[a-z0-9_-]+\.[a-z]+', path)
        check(match and path.endswith(kinds[match[1]]), 'Unexpected enchantment asset path')
        fastdl_common.resource_name(path.removeprefix('cs/cstrike/'))
        fastdl_common.size_hash(info)
        check(set(info) == {'bytes', 'sha256'}, 'Unexpected media metadata')
        found.add(match[1])
    check(found == kinds.keys() and sounds == {p for p in files if p.endswith('.wav')},
          f'Expected e01-e{sample_count} and both sprite and Studio effects')
    if sample_count == 30:
        sprites = {f'cs/cstrike/sprites/goldcraft/ench/e{i:02}.spr' for i in range(1, 33)}
        sprites.add('cs/cstrike/sprites/goldcraft/ench/ef_laserfist_laserbeam.spr')
        models = {f'cs/cstrike/models/goldcraft/ench/{name}.mdl'
                  for name in ('ice', 'fleck', 'brass', 'coin', 'stone')}
        check(files.keys() == sounds | sprites | models, 'Incomplete 30-sound enchantment media set')


def enchant_media(path, *, sample_count=28):
    check(path and path.is_relative_to(ROOT / 'build') and fastdl_common.plain(path) == path
          and path.is_file() and 0 < path.stat().st_size <= fastdl_common.MANIFEST_LIMIT,
          'Supply the reviewed enchantment media inventory')
    raw = path.read_bytes()
    doc = json.loads(raw)
    check(doc.get('verified') is True and isinstance(doc.get('items'), list), 'Unverified media inventory')
    files, sources = {}, {}
    for item in doc['items']:
        name = 'cs/cstrike/' + item['file']
        check(name not in files, 'Duplicate enchantment asset')
        files[name] = {key: item[key] for key in ('bytes', 'sha256')}
        sources[name] = item['source']
    check_media(files, sample_count=sample_count)
    for name, rel in sources.items():
        check(isinstance(rel, str) and re.fullmatch(r'build/(?:[A-Za-z0-9_-][A-Za-z0-9_.-]*/)*[A-Za-z0-9_-][A-Za-z0-9_.-]*', rel),
              'Invalid relative media source')
        src = fastdl_common.child(ROOT / 'build', rel.removeprefix('build/'))
        check(src == ROOT / rel and src.is_file() and src.suffix == Path(name).suffix
              and src.stat().st_size == files[name]['bytes'] and digest(src) == files[name]['sha256'],
              'Enchantment media differs from inventory: ' + name)
        sources[name] = src
    return managed.sha(raw), files, sources


def r15_pins(path, source):
    check(path and path.resolve() == path and path.is_relative_to(ROOT) and path.is_file(),
          'Supply the reviewed build hashes with --r15-pins')
    raw = path.read_bytes()
    pins = json.loads(raw)
    names = ('mp', 'admin', 'module', 'ui', 'renderer', 'shader')
    check(isinstance(pins, dict) and pins.get('verified') is True and pins.get('source') == source
          and re.fullmatch('[0-9a-f]{40}', source) and all(isinstance(pins.get(k), str)
          and re.fullmatch('[0-9a-f]{64}', pins[k]) for k in names) and len({pins[k] for k in names}) == 6,
          'Expected six distinct, verified R15 hashes for this source revision')
    check(isinstance(pins.get('media'), str) and re.fullmatch('[0-9a-f]{64}', pins['media']),
          'Expected a reviewed R15 media digest')
    check_media(pins.get('mediaFiles'))
    return pins, managed.sha(raw)


def enchant_server(server, admin, module, pins):
    for key, file in [('mp', server), ('admin', admin), ('module', module)]:
        check(file and file.resolve() == file and file.is_relative_to(ROOT / 'build') and file.is_file()
              and 0 < file.stat().st_size < 16*1024**2 and digest(file) == pins[key], 'Wrong R15 artifact: ' + key)
    for dll in (module, server):
        managed.image(dll)
        check(b'CSOLEnchantMenu001\0' in dll.read_bytes(), 'Server or bridge is missing the enchantment menu ABI')
    # This release uses the single 32-bit AMXX 0x0300 section. Check the
    # actual Pawn native table against the bridge before assembling a CAB.
    raw = admin.read_bytes()
    check(len(raw) > 24 and raw[:8] == b'XXMA\x00\x03\x01\x04', 'Expected a 32-bit scenario admin plugin')
    size, length, _, offset = struct.unpack_from('<4I', raw, 8)
    check(offset == 24 and offset + size == len(raw) and 0 < length < 16*1024**2, 'Bad scenario admin section')
    stream = zlib.decompressobj()
    body = stream.decompress(raw[offset:], length + 1)
    check(stream.eof and not stream.unused_data and len(body) == length, 'Bad scenario admin image')
    bridge = module.read_bytes()
    for name in (b'csol_enchant_read\0', b'csol_enchant_label\0', b'csol_enchant_action\0', b'csol_enchant_popup\0'):
        check(name in body and name in bridge, 'Missing menu native or popup forward')


def install_history(release, path, before, delta):
    if release is R15 and path == MODULE:
        return [R5_MODULE]
    if not before:
        return []
    history = {before['sha256']}
    if not delta:
        history.update(before['priorSha256'])
    if release is R15 and path == MP:
        history.add(R14F_H15_MP)
    return sorted(history)


def game(args, doc, public, release, *, pins=None):
    rows = {row['path']: row for row in doc['files']}
    baseline = {row['path']: row for row in doc['requiredBaseline']}
    if release is R14B:
        check(len(rows) == 678 and len(baseline) == 810 and VOTE in baseline, 'Expected R14a')
        rows[VOTE] = baseline.pop(VOTE)
    else:
        prior = RELEASES[RELEASES.index(release) - 1]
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
    replacements = {managed.UI: ui}
    resources = old['resources']
    media = {}
    if release is R15:
        if pins is None:
            pins, _ = r15_pins(getattr(args, 'r15_pins', None), args.source)
        check(all(getattr(args, name, None) is None for name in ('classic_root', 'player', 'channel'))
              and all(getattr(args, name, None) is not None for name in ('admin', 'module', 'renderer', 'shader')),
              'R15 requires --admin, --module, --renderer, --shader and no launcher or classic inputs')
        check(rows[ADMIN]['sha256'] == R14F.accepted[ADMIN] and rows[MANIFEST]['sha256'] == managed.R14F_GAME
              and MODULE not in rows and MODULE not in baseline and doc.get('launcherPolicy') == 'preserve'
              and 'launcherSha256' not in doc and 'deltaBase' not in doc, 'Expected the R14f cumulative release')
        enchant_server(server, args.admin, args.module, pins)
        managed.check_studio_clients(ui, args.renderer, pins)
        resources = managed.studio_resources(resources, args.shader, pins['shader'])
        media_sha, media, assets = enchant_media(getattr(args, 'r15_media', None))
        check(media_sha == pins['media'] and media == pins['mediaFiles'] and not media.keys() & (rows.keys() | baseline.keys()),
              'R15 media changed or overlaps the base')
        products = {MP: server, ADMIN: args.admin, MODULE: args.module, **assets}
        replacements[managed.RENDERER] = args.renderer
    elif release is R14F:
        check(all(getattr(args, name, None) is None for name in ('admin', 'classic_root', 'player', 'channel')),
              'Game-only release does not take launcher or classic inputs')
        check(digest(ui) == R14F.accepted[managed.UI] and digest(server) == R14F.accepted[MP] and
              rows[ADMIN]['sha256'] == R14E.accepted[ADMIN] and
              {r['path']: r['sha256'] for r in old['files'] if r['path'] in (managed.UI, managed.LINK)}
              == {name: R14E.accepted[name] for name in (managed.UI, managed.LINK)},
              'Expected tested binaries and the signed R14e room components')
        products = {MP: server}
    elif release is R14E:
        check(rows[ADMIN]['sha256'] == R14D_ADMIN and rows[MANIFEST]['sha256'] == R14D_GAME,
              'Unexpected R14d administration or signed channel')
        products, replacements[managed.LINK] = classic_products(args, ui, server, old)
    else:
        check(getattr(args, 'admin', None) is None and getattr(args, 'classic_root', None) is None,
              'Classic inputs require an issued R14d base')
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
    signed = args.signed.read_bytes()
    new = managed.verify(signed, public)
    changed = {name: dict(path=name, **managed.image(path)) for name, path in replacements.items()}
    if release is R15:
        check(changed[managed.UI]['sha256'] == pins['ui'] and changed[managed.RENDERER]['sha256'] == pins['renderer']
              and pins['ui'] != R14F.accepted[managed.UI] and pins['renderer'] != R14F_RENDERER,
              'Unexpected R15 client inputs')
    expected = [changed.get(x['path'], x) for x in old['files']]
    names = {x['path'] for x in expected}
    check(len(names) == len(expected) and changed.keys() <= names, 'Missing or duplicate signed component')
    check(old['sequence'] == doc['managedSequence'] == release.base_sequence and len(expected) == 21 and
          len(old['resources']) == 266 and len(old['plugins']) == 12 and old['bundleId'] == doc['bundleId'] and
          new == dict(old, files=expected, resources=resources, version=release.version, sequence=release.sequence),
          'Unexpected change in signed game release')
    products[MANIFEST] = args.signed
    for name, path in replacements.items():
        products['cs/launcher-public/' + managed.blob(changed[name])] = path
    if release is R15:
        required = {MP: pins['mp'], ADMIN: pins['admin'], MODULE: pins['module'], MANIFEST: managed.sha(signed)}
        required.update((p, r['sha256']) for p, r in media.items())
    for path, src in products.items():
        prior = install_history(release, path, rows.get(path), getattr(args, 'delta', False))
        sha = digest(src)
        if release is R15:
            check(sha == required.get(path, Path(path).parent.name), 'R15 product changed: ' + path)
        check(sha not in prior and path not in baseline, 'Unexpected baseline or replacement')
        rows[path] = dict(path=path, bytes=src.stat().st_size, sha256=sha, priorSha256=prior)
        sources[sha] = src
    count = release.game_files + len(media)
    if release in (R14F, R15):
        active = {'cs/launcher-public/' + managed.blob(r) for r in expected}
        retired = {p for p in rows if p.startswith('cs/launcher-public/blobs/') and p not in active}
        if release is R15:
            check(retired == {'cs/launcher-public/' + managed.blob({'path': name, 'sha256': sha})
                              for name, sha in [(managed.UI, R14F.accepted[managed.UI]),
                                                (managed.RENDERER, R14F_RENDERER)]},
                  'Only the R14f UI and renderer may be retired')
        else:
            check(len(retired) == R14F_RETIRED and
                  all(p.endswith(('/CSOLSupport.dll', '/RoomLink.dll')) for p in retired),
                  'Unexpected historical client components')
        if getattr(args, 'delta', False):
            # The small patch validates the complete prior cumulative install.
            count += len(retired)
        else:
            for p in retired:
                del rows[p]
    check(len(rows) == count and len(baseline) == 809 and
          len({name.casefold() for name in (*rows, *baseline)}) == count + 809, 'Unexpected install footprint')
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


def fastdl(args, build, original, rows, label, *, media=(), delta=False):
    table = list(csv.reader(io.StringIO(original.decode('utf-8-sig'))))
    check(len(table) == 254, 'Expected original R14 FastDL list')
    table[0][-1] = label + ' SHA-256'
    supplied = list(csv.reader(io.StringIO(args.fastdl.read_text('utf-8-sig'))))[1:]
    check(len(supplied) == 72, 'Expected R14a FastDL additions')
    flash = [FLASH.removeprefix('cs/cstrike/'), FLASH, str(rows[FLASH]['bytes']), rows[FLASH]['sha256']]
    combined = table[1:] + supplied + [flash]
    counts = [('R12', 326), ('R14', 73), ('R14a', 1)]
    if label in (R14E.label, R14F.label, R15.label):
        for rel in CLASSIC_MEDIA:
            name = 'cs/cstrike/' + rel
            combined.append([rel, name, str(rows[name]['bytes']), rows[name]['sha256']])
        counts = [(base, count + len(CLASSIC_MEDIA)) for base, count in counts]
        counts.append(('R14d', len(CLASSIC_MEDIA)))
    if label == R15.label:
        check_media(media)
        for name in sorted(media):
            combined.append([name.removeprefix('cs/cstrike/'), name, str(media[name]['bytes']), media[name]['sha256']])
        counts = [(base, n + len(media)) for base, n in counts]
        counts.append((R14F.label, len(media)))
    check(len({line[1].casefold() for line in combined}) == counts[0][1], 'Duplicate FastDL path')
    for rel, path, size, sha in combined:
        check('cs/cstrike/' + rel == path and not path.endswith(('.dll', '.amxx', '.exe')) and
              rows[path]['sha256'] == sha and str(rows[path]['bytes']) == size, 'Invalid FastDL entry')
    for base, count in (counts[-1:] if delta else counts):
        out = io.StringIO(newline='')
        csv.writer(out, lineterminator='\r\n').writerows([table[0], *combined[-count:]])
        put(build / ('FastDL-' + base + '-to-' + label + '.csv'), out.getvalue().encode('utf-8-sig'))


def installer(files, manifest, cab, mp, release=R14B, *, map_coins=False):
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
    if release is R15 or map_coins:
        # Opt in per invocation. Never suppress or replace an existing local
        # or external ledger. Check the actual target after package preflight.
        source = once(source, '[switch]$EnableCoins,', '[switch]$MapCoins,[switch]$EnableCoins,')
        prompt = "    if (!$PSBoundParameters.ContainsKey('TargetDirectory')) {"
        source = once(source, prompt, """    if($MapCoins -and ($Restore -or $EnableCoins -or $CoinAdminPassfile -or
        $PSBoundParameters.ContainsKey('CoinPort') -or $PSBoundParameters.ContainsKey('CoinAdmin') -or
        !$PSBoundParameters.ContainsKey('TargetDirectory'))){throw 'Map coins require an explicit target and no restore or database options.'}
""" + prompt)
        marker = '    $coinInstalled=Test-Path -LiteralPath $coinDirectory -PathType Container'
        source = once(source, marker, marker + """
    if($MapCoins -and ($env:GOLDCRAFT_CSO_PERSISTENCE_ROOT -or $coinInstalled -or
        (Test-Path -LiteralPath $coinDirectory) -or (Test-Path -LiteralPath (Under $target '.bingsang-coins.installing')))){
        throw '检测到永久账本配置或未完成的安装。已保留原服和账本，请移除 --map-coins 后按原方式更新。'
    }""")
        source = once(source, 'coinsRequested=[bool]$EnableCoins;', 'coinsRequested=[bool]$EnableCoins;mapCoins=[bool]$MapCoins;')
        source = once(source, '    if(!$EnableCoins -and !$coinInstalled', '    if(!$MapCoins -and !$EnableCoins -and !$coinInstalled')
        source = once(source, '    if($EnableCoins){', """    if($MapCoins){
        Write-Host '本次使用地图金币，换图清零。以后使用本程序开服时请继续带 --map-coins。'
    }elseif($EnableCoins){""")
    return utf(source)


def seal(args, files, build):
    helper = HERE / 'LauncherChannel.ps1'
    tools = {str(p.relative_to(ROOT)): digest(p) for p in (
        Path(__file__), helper, Path(managed.__file__), HERE / 'soul_update.py', APP_TOOL,
        ROOT / 'tools/client-launcher/managed_release.py', Path(oneclick.__file__), HERE / 'package.py', FASTDL_TOOL)}
    check(re.fullmatch('[0-9a-f]{40}', args.source), 'Missing reviewed source revision')
    previous = args.base / 'update-manifest.json'
    check(previous.resolve() == previous, 'Unexpected manifest path')
    pin = digest(previous)
    release = next((r for r in RELEASES if r.previous == pin), None)
    check(release is not None, 'Expected an issued R14a through R14f cumulative manifest')
    doc = read(previous)
    public = managed.public_key(files['release-public-key.xml'])
    pins = None
    accepted = release.accepted
    if release is R15:
        pins, pin_sha = r15_pins(getattr(args, 'r15_pins', None), args.source)
        accepted = {**accepted, managed.UI: pins['ui'], ADMIN: pins['admin']}
        for key, name in [('flash', FLASH), ('vote', VOTE), ('host', 'RoomHost.exe')]:
            path = getattr(args, key, None)
            check(path is None or digest(path) == accepted[name], 'Unexpected change to ' + key)
    else:
        check(not any(getattr(args, k, None) for k in ('r15_pins', 'r15_media', 'module', 'renderer', 'shader')),
              'Studio inputs require the issued R14f cumulative release')
    rows, sources, changes, link = game(args, doc, public, release, pins=pins)
    media = pins['mediaFiles'] if release is R15 else {}
    delta = getattr(args, 'delta', False)
    check(not delta or release in (R14F, R15), 'Expected a supported game-only patch')
    if release is R15:
        blobs = ['cs/launcher-public/' + managed.blob({'path': name, 'sha256': pins[key]})
                 for name, key in [(managed.UI, 'ui'), (managed.RENDERER, 'renderer')]]
        check(changes == sorted([MP, ADMIN, MODULE, MANIFEST, *blobs, *media]) and link == accepted[managed.LINK]
              and 'launcherSha256' not in doc and doc['launcherPolicy'] == 'preserve',
              'Unexpected changes outside the enchantment release')
        app = envelope = None
    elif release is R14F:
        new_ui = 'cs/launcher-public/' + managed.blob({'path': managed.UI, 'sha256': release.accepted[managed.UI]})
        check(changes == sorted([MP, MANIFEST, new_ui]) and link == R14E.accepted[managed.LINK],
              'R14f must change only the server, client and signed game manifest')
        doc.pop('launcherSha256')
        doc['launcherPolicy'] = 'preserve'
        app = envelope = None
    else:
        check(args.channel and args.player, 'Paired release needs player and channel')
        app, envelope = launcher(args, build, doc, public)
    if release is R14D:
        check(changes == sorted([MANIFEST, 'cs/launcher-public/' + managed.blob(
                  {'path': managed.UI, 'sha256': release.accepted[managed.UI]})]) and
              doc['launcherSha256'] == read(previous)['launcherSha256'], 'R14d is client-only')
    if release is R14E:
        check(len(changes) == 76 and doc['launcherSha256'] == read(previous)['launcherSha256'],
              'Unexpected changes outside the paired classic release')
    if release in (R14C, R14D, R14E):
        check(app['version'] == '2026.12.26.10' and
              app['sha256'] == '44f17d1e0d2eb11a38eaf52af176c1b81dfe5ec0e0b43c76da672b22a915efc5',
              'Expected the verified .10 player')
    check(digest(args.fastdl) == 'd2651eea3f87fa4823d114d436bc9b594029c76f73ee9ba8a5e9bffea32cc861',
          'Unexpected FastDL base')
    if not delta or media:
        fastdl(args, build, files['FastDL-R12-to-R14.csv'], rows, release.label, media=media, delta=delta)
    if delta:
        # Require byte-for-byte identity of every omitted resource before
        # stopping an existing managed server.
        doc['deltaBase'] = R14F.name if release is R15 else R14E.name
        doc['requiredBaseline'].extend(dict(r, baselineRelease=doc['deltaBase'])
                                       for r in doc['files'] if r['path'] not in changes)
        rows = {p: rows[p] for p in changes}
        doc['files'] = list(rows.values())
        sources = {r['sha256']: sources[r['sha256']] for r in rows.values()}
    manifest = (json.dumps(doc, ensure_ascii=False, indent=2) + '\n').encode()
    print('Packing', len(rows), 'game files and', len(app['parts']) if app else 0, 'launcher blocks', flush=True)
    work = folder(build / 'payload')
    cab = cabinet(work, rows, sources)
    out = folder(work / 'verify')
    system('expand.exe', [work / 'cab/data.cab', '-F:*', out], work)
    check({p.name for p in out.iterdir()} == {h + '.bin' for h in sources}, 'CAB file list mismatch')
    for h, p in sources.items():
        check(digest(out / (h + '.bin')) == h == digest(p), 'CAB round trip failed')
    payload = {'data.cab': cab, 'update-manifest.json': manifest,
               'LauncherChannel.ps1': utf(helper.read_text('utf-8-sig')),
               'Update-Server.ps1': installer(files, manifest, cab, rows[MP]['sha256'], release)}
    if app:
        payload['launcher.json'] = envelope
    files.update(payload)
    result = dict(verified=True, release=release.name, previous=oneclick.SERVER, previousManifest=release.previous,
                  source=args.source, sequence=release.sequence, files=len(rows), unique=len(sources),
                  baseline=len(doc['requiredBaseline']), ui=accepted[managed.UI], link=link,
                  fastdl=len(CLASSIC_MEDIA) if release is R14E else len(media) + int(release is R14B),
                  server=rows[MP]['sha256'], vote=release.accepted[VOTE], host=release.accepted['RoomHost.exe'],
                  parts=len(app['parts']) if app else 0,
                  sealed={name: managed.sha(data) for name, data in payload.items()}, changes=changes, tools=tools)
    if app:
        result.update(launcher=app['version'], player=app['sha256'])
    if delta:
        result.update(deltaBase=doc['deltaBase'])
    if release in (R14E, R14F, R15):
        result.update(admin=accepted[ADMIN], classic=CLASSIC_SHA, roomProtocol=2)
    if release is R15:
        check(digest(args.r15_pins) == pin_sha and digest(args.shader) == pins['shader']
              and enchant_media(args.r15_media)[:2] == (pins['media'], media),
              'Approved R15 inputs changed during packaging')
        result.update(module=pins['module'], renderer=pins['renderer'], shader=pins['shader'], pins=pin_sha, media=pins['media'])
    put(build / 'sealed.json', (json.dumps(result, indent=2) + '\n').encode())
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for flag in ('server', 'base', 'signed', 'server-receipt', 'client-receipt', 'fastdl', 'setup', 'output'):
        parser.add_argument('--' + flag, type=lambda x: Path(x).absolute(), required=True)
    for flag in ('player', 'channel', 'flash', 'vote', 'host', 'module', 'renderer', 'shader'):
        parser.add_argument('--' + flag, type=lambda x: Path(x).absolute())
    parser.add_argument('--r15-pins', type=lambda x: Path(x).absolute(),
                        help='Verified JSON with source, component hashes, media digest and mediaFiles inventory')
    parser.add_argument('--r15-media', type=lambda x: Path(x).absolute(),
                        help='Reviewed media JSON with file, workspace-relative source, bytes and sha256 for each item')
    parser.add_argument('--delta', action='store_true', help='Include only changes from the pinned predecessor')
    parser.add_argument('--source', required=True)
    parser.add_argument('--admin', type=lambda x: Path(x).absolute(), help='R14e or R15 scenario admin .amxx')
    parser.add_argument('--classic-root', type=lambda x: Path(x).absolute(),
                        help='R14e cstrike output of Prepare-CSOLClassicDifficulty.py')
    args = parser.parse_args()
    for path in vars(args).values():
        if isinstance(path, Path):
            check(path.resolve() == path and path.is_relative_to(ROOT), 'Expected isolated workspace paths')
    def upgrade(files, build):
        return seal(args, files, build)

    previous = args.base / 'update-manifest.json'
    check(previous.resolve() == previous, 'Invalid baseline path')
    if digest(previous) == R15.previous:
        # Reuse the already issued setup binary. The ledger migration is
        # delivered to the DBA separately, outside the game installer.
        r15_pins(args.r15_pins, args.source)
        oneclick.assemble(args.server, args.setup, args.output, R14F_SETUP, upgrade)
    else:
        check(args.flash and args.vote and args.host, 'Earlier releases require --flash, --vote and --host')
        oneclick.create(args.server, args.setup, args.output, upgrade=upgrade)


if __name__ == '__main__':
    main()
