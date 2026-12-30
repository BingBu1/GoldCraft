#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Seal the R16b resource verifier on the signed R16a room and weapon inventory."""
import argparse
import csv
import hashlib
import io
from pathlib import Path
import re

import admission_update as admission
import feedback_update as package
import managed
import oneclick
import warehouse_update as warehouse
from package import MANIFEST, MP, ROOT, digest, put
from soul_update import check

BASE = warehouse.RELEASE
PREVIOUS = '5dde8c80ffb40f19bf93ad8dc48758a4b50ce28e3d1fbbc1e939b4116d75fb35'
GAME = 'f2fd8ee9f5b6dd4f6d9346298bd435c71d24e855e8e9931e585e11af3fd9254b'
UI = '499fa0ab0b3814901fd59e36c98d18bce325007cb641b9c16f9f00fdbf39a3b4'
OLD_CLIENT = warehouse.weapon.RESOURCE_CLIENT
RELEASE = package.Release('20261230-R16b', 2026123003, '2026.12.30.3', PREVIOUS, BASE.sequence,
                          BASE.game_files, {**BASE.accepted, managed.UI: UI})
TABLES = {**warehouse.weapon.FASTDL, 'R15a': 0}
# SHA-256 over the six original binary digests in filename order.
TABLE_DIGEST = 'e6dd74da384f67df957b5bf11700401c36cda561327f739cbe18bb9775373e8a'


def compose(publication, public, client):
    return admission.replace_plugin(publication, public, client, BASE, RELEASE, GAME, admission.CLIENT, OLD_CLIENT)


def blob(key):
    return 'cs/launcher-public/' + managed.blob(dict(path=admission.CLIENT, sha256=key))


def inventory(args, public):
    check(re.fullmatch('[0-9a-f]{40}', args.source), 'Expected a reviewed source revision')
    doc, rows = warehouse.baseline(args.manifest, PREVIOUS, BASE)
    check(rows[MP]['sha256'] == warehouse.SERVER and rows[MANIFEST]['sha256'] == GAME and
          rows[warehouse.blob(UI)]['sha256'] == UI and rows[blob(OLD_CLIENT)]['sha256'] == OLD_CLIENT,
          'Unexpected R16a server or game channel')
    client = admission.client_build(args.client_receipt)
    channel = compose(args.publication, public, client)
    check(args.signed.resolve() == args.signed and managed.verify(args.signed.read_bytes(), public) == channel
          and channel['bundleId'] == doc['bundleId'], 'Signed channel differs from checked client')
    active = blob(digest(client))
    check(active not in rows and active not in {row['path'] for row in doc['requiredBaseline']},
          'Client is already in the base')
    changes = {MANIFEST: args.signed, active: client}
    prior = {GAME}
    if args.delta:
        doc['deltaBase'] = BASE.name
        # Pin the complete previous channel for rollback. Only two files ship.
        doc['requiredBaseline'].extend(dict(row, baselineRelease=BASE.name)
                                       for name, row in rows.items() if name not in changes)
    else:
        prior.update(rows[MANIFEST]['priorSha256'])
        check(args.contents.resolve() == args.contents and args.contents.is_relative_to(ROOT/'build'),
              'Use an extracted cabinet in the workspace')
    del rows[blob(OLD_CLIENT)]
    for name, source in changes.items():
        rows[name] = dict(path=name, bytes=source.stat().st_size, sha256=digest(source),
                          priorSha256=sorted(prior) if name == MANIFEST else [])
    selected = sorted(changes if args.delta else rows)
    doc.update(release=RELEASE.name, managedSequence=RELEASE.sequence, sourceRevision=args.source,
               serverBaseRevision=doc['sourceRevision'], files=[rows[name] for name in selected])
    installed = {row['path']: row for row in doc['files'] + doc['requiredBaseline']}
    check(len(selected) == (2 if args.delta else RELEASE.game_files) and
          len({name.casefold() for name in installed}) == len(selected) + len(doc['requiredBaseline']) ==
          RELEASE.game_files + 809 + int(args.delta) and
          all(not k.startswith('cs/launcher-public/parts/') and k != 'cs/launcher-public/app.json'
              for k in installed), 'Wrong inventory, duplicate path or embedded launcher')
    for item in channel['files']:
        core = installed['cs/launcher-public/' + managed.blob(item)]
        check((core['sha256'], core['bytes']) == (item['sha256'], item['bytes']), 'Missing signed component')
    sources = {}
    for name in selected:
        row = rows[name]
        path = changes[name] if name in changes else args.contents/(row['sha256']+'.bin')
        sources[row['sha256']] = managed.checked(path, row)
    return doc, sources, sorted(changes), installed


def fastdl(folder, build, installed):
    # There are no media changes. Only the title of the issued list changes.
    tables = {f'FastDL-{label}-to-{BASE.label}.csv': count+29 for label, count in TABLES.items()}
    original = {}
    for name in sorted(tables):
        path = folder/name
        check(path.resolve() == path, 'Unexpected FastDL input path')
        original[name] = path.read_bytes()
    check(managed.sha(b''.join(hashlib.sha256(raw).digest() for raw in original.values())) == TABLE_DIGEST,
          'Use all six issued R16a FastDL inventories')
    for name, raw in original.items():
        header, *rows = csv.reader(io.StringIO(raw.decode('utf-8-sig')))
        check(header[-1] == BASE.label + ' SHA-256' and
              len({row[1].casefold() for row in rows}) == len(rows) == tables[name], 'Wrong FastDL table')
        for rel, key, size, sha in rows:
            check(key == 'cs/cstrike/'+rel and not key.lower().endswith(('.exe', '.amxx', '.dll')) and
                  installed[key]['sha256'] == sha and str(installed[key]['bytes']) == size, 'Invalid media row')
        put(build/name.replace(BASE.label+'.csv', RELEASE.label+'.csv'),
            raw.replace(header[-1].encode(), (RELEASE.label+' SHA-256').encode(), 1))


def seal(args, files, build):
    public = managed.public_key(files['release-public-key.xml'])
    doc, sources, changes, installed = inventory(args, public)
    if not args.delta:
        fastdl(args.fastdl, build, installed)
    return admission.seal_payload(args, files, build, doc, sources, changes, BASE, RELEASE, UI,
                                  extra_tools=[Path(__file__), Path(warehouse.__file__),
                                               Path(warehouse.weapon.__file__)])


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ('server', 'setup', 'manifest', 'contents', 'publication', 'signed',
                   'fastdl', 'client-receipt', 'output'):
        parser.add_argument('--'+option, type=lambda p: Path(p).absolute(), required=True)
    parser.add_argument('--source', required=True)
    parser.add_argument('--delta', action='store_true')
    options = parser.parse_args()
    oneclick.create(options.server, options.setup, options.output, upgrade=lambda files, build: seal(options, files, build))
