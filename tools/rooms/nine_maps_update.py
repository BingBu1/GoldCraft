#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build R16c on the signed R16b game channel, preserving player and operator state."""
import argparse
import csv
import hashlib
import io
import json
from pathlib import Path
import re

import admission_update as admission
import feedback_update as package
import managed
import oneclick
import restart_update as restart
import warehouse_update as warehouse
from package import MANIFEST, MP, ROOT, digest, put
from soul_update import check, product, read

BASE = restart.RELEASE
PREVIOUS = '51de4f1539836144e677e86622167e95329e6a095f666de4ae3fe2d7eb7c130e'
GAME = '536566f326131f87cd796b7db75777f79a2c43f1b18732f4486ec381ac6d9d75'
CORE = 'b8f4a81f8b9a180d052dd60f7992fa07a3348e840dc8b1fe6512c45ca18548d3'
MEDIA = 'e13e7b517424d534cf72b47e1f1078700e6c765b50441c04e1d1a343f3c858e3'
STOCK = '1e0127c3ec5f5cee77698121b92f4db4d73ef2787266839719efc521203037ba'
TABLES = '5c3348e9193016cac775305b1950a80475a728fa90f97c36e263778bee36d3b4'
HOST = 'RoomHost.exe'
BRIDGE = 'cs/cstrike/addons/amxmodx/modules/goldcraft_amxx.dll'
PUBLIC = 'cs/launcher-public/'
GAME_DIR = 'cs/cstrike/'
RELEASE = package.Release('20261230-R16c', 2026123004, '2026.12.30.4', PREVIOUS, BASE.sequence, 916, {
    **BASE.accepted,
    HOST: 'e68a7990f4714ab0fa573d62cdb392d5b73263e7766fadbb28b4c645bf0aacba',
    managed.UI: 'b44ed7e8c13c915278629c876f50b4ed64603ee0ea23d161ca4347b84b6323f7',
    managed.LINK: 'a103d19c11787d30eb17033d76a4bc96117918b3115f418e0b366e11bc490d6a',
    MP: '696c6d67d9b16476e8429389cce55fc6a6d43a208ec3a964395f341e4d5eff65',
    BRIDGE: '4fbbdf398f47030d2dbaebe785955852018a80c83f4edd7d576e307cb97e8b45',
    package.ADMIN: '2cb1c6cdad3662923ffde4a033b3f75c400ff85038f2e2cac5baeec1d50d7191',
    package.VOTE: 'a391e32f7dbc0b01d3d89f3ef7db91a49e19b2328e815d6f8e85c71bddc90dd2',
})


def pinned_table(source, checksum, count):
    rows = read(source)
    raw = json.dumps(rows, sort_keys=True, separators=(',', ':')).encode()
    check(managed.sha(raw) == checksum and len({x['path'].casefold() for x in rows}) == len(rows) == count,
          'Expected the verified resource list')
    return rows


def products(args):
    ui = product(args.client_receipt, 'CSOLSupport.dll')
    server = product(args.server_receipt, 'mp.dll')
    room = read(args.room_receipt)
    pawn = read(args.pawn_receipt)
    bridge = read(args.bridge_receipt)
    check(bridge['success'] and bridge['inputsUnchanged'] and bridge['sha256'] == RELEASE.accepted[BRIDGE],
          'Expected the verified bridge build')
    paths = {managed.UI: ui, MP: server, BRIDGE: ROOT/bridge['dll']}
    for name in (managed.LINK, HOST):
        paths[name] = args.room_receipt.parent / Path(name).name
        check(room['products'][paths[name].name] == RELEASE.accepted[name], 'Mismatched room protocol build')
    for name in (package.ADMIN, package.VOTE):
        paths[name] = args.pawn_receipt.parent / Path(name).name
        check(pawn['outputs'][str(paths[name].relative_to(ROOT))] == RELEASE.accepted[name], 'Wrong Pawn output')
    for name, path in paths.items():
        check(path.resolve() == path and path.is_relative_to(ROOT/'build') and path.name == Path(name).name
              and digest(path) == RELEASE.accepted[name], 'Unexpected game product ' + name)
        if path.suffix != '.amxx':
            managed.image(path)
    return paths


def compose(publication, public, paths):
    manifest = publication/'manifest.json'
    check(manifest.resolve() == manifest and digest(manifest) == GAME, 'Expected the R16b game channel')
    old, channel, _ = managed.compose(publication, public, paths[managed.UI], paths[managed.LINK],
                                      RELEASE.version, RELEASE.sequence)
    check(old['sequence'] == BASE.sequence and old['version'] == BASE.version and
          (len(old['files']), len(old['resources']), len(old['plugins'])) == (21, 266, 12),
          'Unexpected R16b game inventory')
    originals = {entry['path']: entry for entry in old['files']}
    current = {entry['path']: entry for entry in channel['files']}
    for name, row in originals.items():
        managed.checked(publication/managed.blob(row), row)
        if name in (managed.LINK, managed.UI):
            check(row['sha256'] == BASE.accepted[name] and current[name]['sha256'] == RELEASE.accepted[name],
                  'Wrong room or map voting client')
        else:
            check(row == current[name], 'Unrelated game library changed')
    check(current[admission.CLIENT]['sha256'] == CORE and
          old['files'] == [originals[e['path']] for e in channel['files']] and
          old == dict(channel, files=old['files'], version=old['version'], sequence=old['sequence']),
          'Unexpected change to the launcher, game endpoint, plug-in order or catalog')
    return channel


def blob(name, version):
    return PUBLIC + managed.blob(dict(path=name, sha256=version.accepted[name]))


def inventory(args, public):
    check(re.fullmatch('[0-9a-f]{40}', args.source), 'Expected a reviewed source revision')
    doc, rows = warehouse.baseline(args.manifest, PREVIOUS, BASE)
    paths = products(args)
    channel = compose(args.publication, public, paths)
    check(args.signed.resolve() == args.signed and managed.verify(args.signed.read_bytes(), public) == channel
          and channel['bundleId'] == doc['bundleId'] and rows[MANIFEST]['sha256'] == GAME,
          'Mismatched signed game publication')
    changed = {MANIFEST: args.signed}
    for name, path in paths.items():
        if name in (managed.UI, managed.LINK):
            check(rows[blob(name, BASE)]['sha256'] == BASE.accepted[name], 'Incorrect original game blob')
            name = blob(name, RELEASE)
        changed[name] = path
    check(args.assets.resolve() == args.assets and args.assets.is_relative_to(ROOT/'sandbox'),
          'Use the isolated scenario assets')
    # The compact R16b manifest omits 67 original nest resources, five
    # challenge BSPs and 16 existing gameplay tables. Verify the existing
    # files before stopping the server and never overwrite operator data.
    original = pinned_table(args.stock, STOCK, 88)
    doc['requiredBaseline'].extend(original)
    existing = {e['path'].casefold() for e in [*doc['requiredBaseline'], *rows.values()]}
    media = {}
    for row in pinned_table(args.media, MEDIA, 75):
        key = GAME_DIR + row['path']
        check(key.casefold() not in existing and key not in changed, 'Existing resource would be overwritten')
        changed[key] = managed.checked(args.assets/row['path'], row)
        if not key.endswith(('.cso', '.nav')):
            media[key] = row
    replaced = set(rows).intersection(changed)
    check(replaced == {MP, MANIFEST, HOST, BRIDGE, package.ADMIN, package.VOTE} and len(media) == 67,
          'Unexpected replacement or public media set')
    if args.delta:
        doc['deltaBase'] = BASE.name
        doc['requiredBaseline'].extend(dict(row, baselineRelease=BASE.name)
                                       for name, row in rows.items() if name not in changed)
    else:
        check(args.contents.resolve() == args.contents and args.contents.is_relative_to(ROOT/'build'),
              'Use the recovered R16b cabinet in the workspace')
    for name in (managed.UI, managed.LINK):
        del rows[blob(name, BASE)]
    for name, path in changed.items():
        prior = set()
        if name in replaced:
            prior.add(rows[name]['sha256'])
            if not args.delta:
                prior.update(rows[name]['priorSha256'])
        rows[name] = dict(path=name, sha256=digest(path), bytes=path.stat().st_size, priorSha256=sorted(prior))
    selected = sorted(changed if args.delta else rows)
    doc.update(release=RELEASE.name, managedSequence=RELEASE.sequence, sourceRevision=args.source,
               serverBaseRevision=doc['sourceRevision'], files=[rows[name] for name in selected])
    installed = {row['path']: row for row in doc['files'] + doc['requiredBaseline']}
    check(len(changed) == 83 and len(rows) == RELEASE.game_files and
          len({k.casefold() for k in installed}) == len(selected) + len(doc['requiredBaseline']) ==
          RELEASE.game_files + 809 + len(original) + (2 if args.delta else 0) and
          all(not k.startswith(PUBLIC+'parts/') and k != PUBLIC+'app.json' for k in installed),
          'Wrong inventory, duplicate path or embedded launcher')
    for item in channel['files']:
        row = installed[PUBLIC+managed.blob(item)]
        check((row['sha256'], row['bytes']) == (item['sha256'], item['bytes']), 'Missing signed component')
    sources = {}
    for name in selected:
        row = rows[name]
        path = changed[name] if name in changed else args.contents/(row['sha256']+'.bin')
        sources[row['sha256']] = managed.checked(path, row)
    return doc, sources, sorted(changed), installed, media


def fastdl(folder, build, installed, media, delta):
    # Every supported entry point gets an explicit list. The room server
    # consumes .nav and .cso on its own and never offers these to clients.
    inputs = {}
    if not delta:
        for label in sorted(restart.TABLES):
            file = folder/f'FastDL-{label}-to-{BASE.label}.csv'
            check(file.resolve() == file, 'Unexpected FastDL input path')
            inputs[label] = file.read_bytes()
        check(managed.sha(b''.join(hashlib.sha256(raw).digest() for raw in inputs.values())) == TABLES,
              'Expected the R16b FastDL tables')
        inputs.update(R16=None, R16a=None)
    inputs[BASE.label] = None
    for label, raw in inputs.items():
        rows = []
        if raw:
            header, *rows = csv.reader(io.StringIO(raw.decode('utf-8-sig')))
            check(header[-1] == BASE.label+' SHA-256' and len(rows) == restart.TABLES[label]+29,
                  'Unexpected historical FastDL table')
        for name in sorted(media):
            row = media[name]
            rows.append([row['path'], name, str(row['bytes']), row['sha256']])
        check(len({r[1].casefold() for r in rows}) == len(rows), 'Duplicate FastDL path')
        for rel, key, size, sha in rows:
            check(key == GAME_DIR+rel and not key.lower().endswith(('.amxx', '.exe', '.dll', '.nav', '.cso')) and
                  installed[key]['sha256'] == sha and str(installed[key]['bytes']) == size, 'Invalid media row')
        text = io.StringIO(newline='')
        writer = csv.writer(text, lineterminator='\r\n')
        writer.writerow(['游戏相对路径', '服根来源', '字节', RELEASE.label+' SHA-256'])
        writer.writerows(rows)
        put(build/f'FastDL-{label}-to-{RELEASE.label}.csv', text.getvalue().encode('utf-8-sig'))


def seal(args, files, build):
    public = managed.public_key(files['release-public-key.xml'])
    doc, sources, changes, installed, media = inventory(args, public)
    fastdl(args.fastdl, build, installed, media, args.delta)
    helpers = [Path(module.__file__) for module in (restart, warehouse, warehouse.weapon)]
    return admission.seal_payload(args, files, build, doc, sources, changes, BASE, RELEASE,
                                  RELEASE.accepted[managed.UI], extra_tools=[Path(__file__), *helpers],
                                  fastdl=len(media), room_protocol=3)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for opt in ('server', 'setup', 'manifest', 'contents', 'publication', 'signed', 'assets', 'media',
                'stock', 'fastdl', 'client-receipt', 'server-receipt', 'room-receipt', 'pawn-receipt',
                'bridge-receipt', 'output'):
        parser.add_argument('--'+opt, type=lambda p: Path(p).absolute(), required=True)
    parser.add_argument('--source', required=True)
    parser.add_argument('--delta', action='store_true')
    options = parser.parse_args()
    oneclick.create(options.server, options.setup, options.output,
                    upgrade=lambda files, build: seal(options, files, build))
