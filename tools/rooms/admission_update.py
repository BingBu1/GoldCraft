#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build R15a from the issued R15 inventory, verified native builds and a signed client manifest."""
import argparse
import base64
import gzip
import json
from pathlib import Path
import re

import feedback_update as package
import managed
import oneclick
from package import MANIFEST, MP, ROOT, cabinet, digest, folder, put, system, utf
from soul_update import check, product, read

BASE = package.R15
PREVIOUS = '4158358b8929b1f8ef6bacf1c41fa34bb1694a72ab344fc3af86405ff7034f2c'
GAME = '0e2946998484ba16348e8152c631538a2f31c5ebeff118e077fb151d50c2cfa9'
CLIENT = 'cstrike/metahook/plugins/GoldCraft.dll'
OLD_CLIENT = '7cbdc79964f586ab587ab0e8f1f30fbc9eaa3d114901b95d7d7e802b25d0d094'
OLD_SERVER = '00033d7414c3b75033ed513993d6182f038c985e8f213ff29fbfab93439b7139'
RELEASE = package.Release('20261229-R15a', 2026122902, '2026.12.29.2', PREVIOUS, BASE.sequence, 812, {
    **BASE.accepted,
    managed.UI: 'b25aa723239172e8e0831ffec7bdb628b3dd5560c942d176d60166c8aa944de2',
})


def client_build(receipt):
    data = read(receipt)
    check(data['success'] and not data['changed'] and data['sourceCompiledInPlace'], 'Unverified client build')
    row, = [r for r in data['artifacts'] if Path(r['path']).name == 'GoldCraft.dll']
    file = Path(row['path'])
    check(file.is_relative_to(ROOT/'build') and managed.image(file) == {k: row[k] for k in ('sha256', 'bytes')},
          'Client DLL identity mismatch')
    checked = {Path(r['path']): r['sha256'] for r in data['inputs']}
    for name in ('resource_update', 'resource_bridge', 'resource_overlay', 'resource_cache', 'resource_download'):
        for ext in ('cpp', 'hpp'):
            source = ROOT/'native/client'/(name+'.'+ext)
            check(checked[source] == digest(source), 'Resource sources drifted')
    return file


def compose(publication, public, client):
    return replace_plugin(publication, public, client, BASE, RELEASE, GAME, CLIENT, OLD_CLIENT)


def replace_plugin(publication, public, client, base, version, expected, component, old_hash):
    """The game address, launcher, plug-in order and every other client byte are inherited."""
    original = publication/'manifest.json'
    check(original.resolve() == original and digest(original) == expected, 'Expected the signed base game publication')
    old = managed.verify(original.read_bytes(), public)
    check(old['sequence'] == base.sequence and old['version'] == base.version and
          (len(old['files']), len(old['resources']), len(old['plugins'])) == (21, 266, 12) and
          Path(component).name in old['plugins'], 'Unexpected base client channel')
    current = {r['path']: r for r in old['files']}
    check(len(current) == 21 and current[component]['sha256'] == old_hash, 'Wrong client component base')
    replacement = dict(path=component, **managed.image(client))
    check(replacement['sha256'] != old_hash, 'Expected a new client component')
    files, sources = [], []
    for row in old['files']:
        check(managed.managed.CORE.fullmatch(row['path']) and '..' not in row['path'], 'Invalid client path')
        source = managed.checked(publication/managed.blob(row), row)
        if row['path'] == component:
            source = managed.checked(client, replacement)
            row = replacement
        files.append(row)
        sources.append(dict(row, source=str(source)))
    release = dict(old, files=files, sequence=version.sequence, version=version.version)
    for row in release['resources']:
        body = gzip.decompress(base64.b64decode(row['gzip'], validate=True))
        check(len(body) == row['bytes'] and managed.sha(body) == row['sha256'], 'Signed catalog changed')
    managed.managed.verify_renderer_shader(release, sources)
    managed.managed.verify_catalogs(release, sources)
    return release


def inventory(args, public):
    check(args.manifest.resolve() == args.manifest and digest(args.manifest) == PREVIOUS, 'Wrong cumulative base')
    check(re.fullmatch('[0-9a-f]{40}', args.source), 'Expected a source revision')
    doc = read(args.manifest)
    rows = {row['path']: row for row in doc['files']}
    required = {row['path']: row for row in doc['requiredBaseline']}
    check(doc['release'] == BASE.name and doc['managedSequence'] == BASE.sequence and
          len(rows) == len(doc['files']) == RELEASE.game_files and len(required) == 809 and
          not rows.keys() & required.keys() and rows[MP]['sha256'] == OLD_SERVER and
          rows[MANIFEST]['sha256'] == GAME and doc['launcherPolicy'] == 'preserve'
          and 'deltaBase' not in doc and 'launcherSha256' not in doc, 'Expected the complete R15 release')
    server, client = product(args.server_receipt, 'mp.dll'), client_build(args.client_receipt)
    release = compose(args.publication, public, client)
    check(args.signed.resolve() == args.signed and managed.verify(args.signed.read_bytes(), public) == release
          and doc['bundleId'] == release['bundleId'], 'Signed release differs from approved inputs')
    retired = 'cs/launcher-public/' + managed.blob(dict(path=CLIENT, sha256=OLD_CLIENT))
    updated = 'cs/launcher-public/' + managed.blob(dict(path=CLIENT, sha256=digest(client)))
    check(rows[retired]['sha256'] == OLD_CLIENT and updated not in rows and updated not in required, 'Unexpected blob')
    changes = {MP: server, MANIFEST: args.signed, updated: client}
    sources = {}
    if args.delta:
        # Keep the R15 client available for local file rollback. Existing
        # custom settings are not part of this release's game inventory.
        doc['deltaBase'] = BASE.name
        doc['requiredBaseline'].extend(dict(row, baselineRelease=BASE.name)
                                       for name, row in rows.items() if name not in changes)
    else:
        # A clean installation needs only the active signed client. Existing
        # retired blobs remain on disk and are never overwritten or deleted.
        rows.pop(retired)
        for name, row in rows.items():
            if name not in changes:
                key = row['sha256']
                sources[key] = managed.checked(args.contents/(key+'.bin'), row)
    for name, file in changes.items():
        prior = [rows[name]['sha256']] if name in rows else []
        if not args.delta and name in rows:
            prior = sorted(set(prior + rows[name]['priorSha256']))
        key = digest(file)
        check(key not in prior and name not in required, 'Unchanged or conflicting replacement')
        rows[name] = dict(path=name, bytes=file.stat().st_size, sha256=key, priorSha256=prior)
        sources[key] = file
    doc.update(release=RELEASE.name, serverBaseRevision=doc['sourceRevision'], sourceRevision=args.source,
               managedSequence=RELEASE.sequence, files=[rows[k] for k in sorted(changes if args.delta else rows)])
    files = {row['path']: row for row in doc['files'] + doc['requiredBaseline']}
    check(len(files) == 1621 + int(args.delta) and
          all(not k.startswith('cs/launcher-public/parts/') and k != 'cs/launcher-public/app.json'
              for k in files), 'Duplicate path or embedded launcher')
    for item in release['files']:
        installed = files['cs/launcher-public/' + managed.blob(item)]
        check((installed['bytes'], installed['sha256']) == (item['bytes'], item['sha256']), 'Missing signed core')
    return doc, sources, sorted(changes)


def seal(args, files, build):
    public = managed.public_key(files['release-public-key.xml'])
    doc, sources, changes = inventory(args, public)
    return seal_payload(args, files, build, doc, sources, changes, BASE, RELEASE, RELEASE.accepted[managed.UI])


def seal_payload(args, files, build, doc, sources, changes, base, version, ui, *, extra_tools=(), fastdl=0, room_protocol=2):
    """Verify the cabinet before applying the room, coin, and rollback installer changes."""
    manifest = (json.dumps(doc, ensure_ascii=False, indent=2) + '\n').encode()
    rows = {row['path']: row for row in doc['files']}
    check(set(sources) == {row['sha256'] for row in rows.values()}, 'Unexpected payload source')
    work = folder(build/'payload')
    cab = cabinet(work, rows, sources)
    verify = folder(work/'verify')
    system('expand.exe', [work/'cab/data.cab', '-R', '-F:*', verify], work)
    check({p.name for p in verify.iterdir()} == {key+'.bin' for key in sources}, 'Cabinet file list mismatch')
    for key, path in sources.items():
        check(digest(verify/(key+'.bin')) == key == digest(path), 'Cabinet round trip failed')
    here = Path(__file__).resolve().parent
    helper = here/'LauncherChannel.ps1'
    installed = {row['path']: row for row in doc['files'] + doc['requiredBaseline']}
    server = installed[MP]['sha256']
    payload = {'data.cab': cab, 'update-manifest.json': manifest,
               'LauncherChannel.ps1': utf(helper.read_text('utf-8-sig')),
               'Update-Server.ps1': package.installer(files, manifest, cab, server, version, map_coins=True)}
    files.update(payload)
    tools = [Path(__file__), helper, here/'CoinUpgrade.ps1', Path(package.__file__), Path(managed.__file__),
             here/'soul_update.py', ROOT/'tools/client-launcher/managed_release.py', ROOT/'tools/coin-store/schema.py',
             ROOT/'native/csol/server/persistence/sql/002_coin_debit.sql']
    tools.extend(extra_tools)
    # A plug-in delta retains the old blob as a rollback prerequisite.
    # Its receipt must identify the replacement, never the retired blob.
    core, = ([installed[path]['sha256'] for path in changes if path.endswith('/GoldCraft.dll')] or
             [row['sha256'] for path, row in installed.items() if path.endswith('/GoldCraft.dll')])
    receipt = dict(verified=True, release=version.name, previous=oneclick.SERVER, previousManifest=version.previous,
                   source=args.source, sequence=version.sequence, files=len(rows), unique=len(sources), changes=changes,
                   baseline=len(doc['requiredBaseline']), server=server, host=version.accepted['RoomHost.exe'],
                   ui=ui, link=version.accepted[managed.LINK], roomProtocol=room_protocol,
                   resourceClient=core, coinUpgrade=True, parts=0, fastdl=fastdl,
                   sealed={name: managed.sha(data) for name, data in payload.items()},
                   tools={str(p.relative_to(ROOT)): digest(p) for p in tools})
    if args.delta:
        receipt['deltaBase'] = base.name
    put(build/'sealed.json', (json.dumps(receipt, indent=2) + '\n').encode())
    return receipt


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ('server', 'setup', 'manifest', 'contents', 'publication', 'signed',
                   'client-receipt', 'server-receipt', 'output'):
        parser.add_argument('--'+option, type=lambda p: Path(p).absolute(), required=True)
    parser.add_argument('--source', required=True)
    parser.add_argument('--delta', action='store_true')
    options = parser.parse_args()
    oneclick.create(options.server, options.setup, options.output, upgrade=lambda files, build: seal(options, files, build))
