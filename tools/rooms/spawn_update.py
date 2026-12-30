#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Seal the R16d server and enchant menu fix on the unmodified R16c client."""
import argparse
import csv
import hashlib
import io
from pathlib import Path
import re

import admission_update as admission
import feedback_update as package
import managed
import nine_maps_update as nine
import oneclick
from package import MANIFEST, MP, ROOT, digest, put
from soul_update import check, product, read

BASE = nine.RELEASE
PREVIOUS = '1d0b7b9d2e1ebb5b5cb77b5333c4eb353e1bb10e10ba73c750478024ad9601b6'
GAME = '468652a5b762fa986dc3566fe2813cb16a445aebd8e434b7a22345b774e94bc1'
TABLES = '56c04f40554207acde5dfe222618146fa57675705226a10169219bdff1b153c4'
RELEASE = package.Release('20261230-R16d', BASE.sequence, BASE.version, PREVIOUS,
                          BASE.sequence, BASE.game_files, {
    **BASE.accepted,
    MP: '8c2b2331c301ca845f76d5ea35bcb3264d496bdd9ef1ab769e2373632f3e1395',
    package.ADMIN: 'e4a67c196f4dce056333cc2841b4c26532c7b244042347bc72ebec1a7de21bbe',
})


def inventory(args, public):
    check(args.manifest.resolve() == args.manifest and digest(args.manifest) == PREVIOUS and
          re.fullmatch('[0-9a-f]{40}', args.source), 'Expected the R16c cumulative manifest and source revision')
    doc = read(args.manifest)
    rows = {row['path']: row for row in doc['files']}
    check(doc['release'] == BASE.name and doc['managedSequence'] == BASE.sequence and
          len(rows) == len(doc['files']) == BASE.game_files and len(doc['requiredBaseline']) == 897 and
          doc['launcherPolicy'] == 'preserve' and 'deltaBase' not in doc and 'launcherSha256' not in doc and
          rows[MANIFEST]['sha256'] == GAME, 'Unexpected baseline or launcher')
    check(args.contents.resolve() == args.contents and args.contents.is_relative_to(ROOT/'build'),
          'Use the verified cumulative cabinet contents')
    channel = managed.verify(managed.checked(args.contents/(GAME+'.bin'), rows[MANIFEST]).read_bytes(), public)
    check((len(channel['files']), len(channel['resources']), len(channel['plugins'])) == (21, 266, 12)
          and channel['sequence'] == BASE.sequence and channel['version'] == BASE.version
          and doc['bundleId'] == channel['bundleId'], 'Unexpected signed game channel')
    # A cumulative patch still depends on components of the base install.
    # Validate the actual signed installation, including those prerequisites.
    check(args.publication.resolve() == args.publication and args.publication.is_relative_to(ROOT) and
          digest(args.publication/'manifest.json') == GAME, 'Wrong source channel')
    required = {row['path']: row for row in doc['requiredBaseline']}
    for item in channel['files']:
        rel = managed.blob(item)
        key = nine.PUBLIC+rel
        row = rows[key] if key in rows else required[key]
        check((row['sha256'], row['bytes']) == (item['sha256'], item['bytes']), 'Wrong client component')
        managed.checked(args.publication/rel, row)

    menu = args.pawn_receipt.parent/Path(package.ADMIN).name
    check(menu.resolve() == menu and menu.is_relative_to(ROOT/'build') and
          read(args.pawn_receipt)['outputs'][str(menu.relative_to(ROOT))] == RELEASE.accepted[package.ADMIN],
          'Expected the verified production menu')
    changes = {MP: product(args.server_receipt, 'mp.dll'), package.ADMIN: menu}
    selected = set(rows)
    if args.delta:
        # Publication.ps1 reads the signed document from the cabinet before
        # it checks the omitted files. Ship that exact document for validation.
        # It cannot replace a different channel on the destination.
        selected = set(changes) | {MANIFEST}
        rows[MANIFEST] = dict(rows[MANIFEST], priorSha256=[])
        doc['deltaBase'] = BASE.name
        doc['requiredBaseline'].extend(dict(row, baselineRelease=BASE.name)
                                       for key, row in rows.items() if key not in selected)
    for key, path in changes.items():
        old = rows[key]
        check(old['sha256'] == BASE.accepted[key] and digest(path) == RELEASE.accepted[key] != old['sha256'],
              'Unexpected server product')
        prior = {old['sha256']}
        if not args.delta:
            prior.update(old['priorSha256'])
        rows[key] = dict(path=key, sha256=RELEASE.accepted[key], bytes=path.stat().st_size,
                         priorSha256=sorted(prior))
    doc.update(release=RELEASE.name, serverBaseRevision=doc['sourceRevision'], sourceRevision=args.source,
               files=[rows[k] for k in sorted(selected)])
    installed = {row['path']: row for row in doc['files'] + doc['requiredBaseline']}
    check(len({k.casefold() for k in installed}) == len(doc['files']) + len(doc['requiredBaseline']) == 1813 and
          not any(k.startswith(nine.PUBLIC+'parts/') or k == nine.PUBLIC+'app.json' for k in installed),
          'Wrong inventory or embedded launcher')
    sources = {}
    for row in doc['files']:
        sha = row['sha256']
        sources[sha] = managed.checked(changes.get(row['path'], args.contents/(sha+'.bin')), row)
    return doc, sources, sorted(changes), installed


def fastdl(folder, build, installed):
    # R16c sites already have every resource. Recheck all older entry points
    # against the sealed inventory before relabelling any migration list.
    tables = sorted(folder.glob('FastDL-*-to-'+BASE.label+'.csv'))
    check(len(tables) == 9 and all(p.resolve() == p for p in tables), 'Missing historical FastDL lists')
    inputs = {p.name: p.read_bytes() for p in tables}
    check(managed.sha(b''.join(hashlib.sha256(data).digest() for data in inputs.values())) == TABLES,
          'Wrong R16c FastDL table')
    for name, data in inputs.items():
        header, *rows = csv.reader(io.StringIO(data.decode('utf-8-sig')))
        check(header[-1] == BASE.label+' SHA-256' and len({x[1].casefold() for x in rows}) == len(rows),
              'Unexpected media header or duplicate asset')
        for rel, key, size, sha in rows:
            check(key == nine.GAME_DIR+rel and installed[key]['sha256'] == sha and
                  str(installed[key]['bytes']) == size and
                  not key.casefold().endswith(('.exe', '.dll', '.nav', '.cso', '.amxx')), 'Invalid asset')
        put(build/name.replace(BASE.label+'.csv', RELEASE.label+'.csv'),
            data.replace((BASE.label+' SHA-256').encode(), (RELEASE.label+' SHA-256').encode(), 1))


def seal(args, files, build):
    doc, sources, changes, installed = inventory(args, managed.public_key(files['release-public-key.xml']))
    if not args.delta:
        fastdl(args.fastdl, build, installed)
    return admission.seal_payload(args, files, build, doc, sources, changes, BASE, RELEASE,
                                  RELEASE.accepted[managed.UI], room_protocol=3, fastdl=0,
                                  extra_tools=[Path(__file__), Path(nine.__file__)])


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for opt in ('server', 'setup', 'manifest', 'contents', 'publication', 'fastdl', 'server-receipt', 'pawn-receipt', 'output'):
        parser.add_argument('--'+opt, type=lambda p: Path(p).absolute(), required=True)
    parser.add_argument('--source', required=True)
    parser.add_argument('--delta', action='store_true')
    options = parser.parse_args()
    oneclick.create(options.server, options.setup, options.output,
                    upgrade=lambda files, build: seal(options, files, build))
