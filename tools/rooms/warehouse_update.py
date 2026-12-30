#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Pack the signed warehouse UI alone or together with the R16 weapon update."""
import argparse
from dataclasses import replace
from pathlib import Path
import re

import admission_update as admission
import feedback_update as package
import managed
import oneclick
import watergun_update as weapon
from package import MANIFEST, MP, ROOT, digest
from soul_update import check, product, read

BASE = weapon.RELEASE
PREVIOUS = '8cd67e499ccd918eca3f91b5213ab0111c44c62116831f2c16a1927cb157cc83'
GAME = '474c18d631cebbbbfc4eab4d2607d06d2ee700d0232600d3236b895955499d5f'
SERVER = '47b0ca0388bbdad0cb66ddaf6b3162757161148d307e03eb33c2d5f7735e38a7'
OLD_UI = '8e68e74da7b0803b94c9591eace26f650f4f68b3cda7633abd770a7daad1f72a'
RELEASE = package.Release('20261230-R16a', 2026123002, '2026.12.30.2', PREVIOUS, BASE.sequence,
                          BASE.game_files, BASE.accepted)


def compose(publication, public, client):
    return admission.replace_plugin(publication, public, client, BASE, RELEASE, GAME, managed.UI, OLD_UI)


def blob(key):
    return 'cs/launcher-public/' + managed.blob(dict(path=managed.UI, sha256=key))


def baseline(path, pin, version):
    check(path.resolve() == path and digest(path) == pin, 'Unexpected cumulative base')
    doc = read(path)
    rows = {row['path']: row for row in doc['files']}
    check(doc['release'] == version.name and doc['managedSequence'] == version.sequence and
          len(rows) == len(doc['files']) == version.game_files and len(doc['requiredBaseline']) == 809 and
          'deltaBase' not in doc and doc['launcherPolicy'] == 'preserve' and 'launcherSha256' not in doc,
          'Expected a complete game-only release')
    return doc, rows


def inventory(args, public):
    check(args.mode in ('full', 'r15a', 'r16') and re.fullmatch('[0-9a-f]{40}', args.source),
          'Select a supported path and a reviewed source revision')
    doc, rows = baseline(args.manifest, PREVIOUS, BASE)
    earlier, old = baseline(args.legacy, weapon.PREVIOUS, weapon.BASE)
    check(doc['requiredBaseline'] == earlier['requiredBaseline'] and doc['bundleId'] == earlier['bundleId'] and
          rows[MP]['sha256'] == SERVER and rows[MANIFEST]['sha256'] == GAME and rows[blob(OLD_UI)]['sha256'] == OLD_UI,
          'Wrong R16 game payload')
    client = product(args.client_receipt, 'CSOLSupport.dll')
    ui = digest(client)
    channel = compose(args.publication, public, client)
    check(args.signed.resolve() == args.signed and managed.verify(args.signed.read_bytes(), public) == channel
          and channel['bundleId'] == doc['bundleId'], 'Wrong warehouse signature')
    active = blob(ui)
    check(active not in rows and active not in old, 'Expected a new UI')
    media = rows.keys() - old.keys() - {blob(OLD_UI)}
    check(len(media) == 29 and all(name.startswith('cs/cstrike/') for name in media) and
          all(old[k] == rows[k] for k in (old.keys() & rows.keys()) - {MANIFEST, MP}),
          'Unexpected game inventory changes')
    combined = args.mode == 'r15a'
    base, version = weapon.BASE if combined else BASE, RELEASE
    changes = {MANIFEST, active}
    inherited = rows
    if combined:
        # Take all 29 media files and the unchanged R16 server from the verified R16 cabinet.
        changes.update(media | {MP})
        inherited = old
        version = replace(RELEASE, previous=weapon.PREVIOUS, base_sequence=base.sequence)
    if args.mode != 'full':
        doc['deltaBase'] = base.name
        doc['requiredBaseline'].extend(dict(row, baselineRelease=base.name)
                                       for name, row in inherited.items() if name not in changes)
    rows = rows.copy()
    del rows[blob(OLD_UI)]
    if combined:
        rows[MP] = dict(rows[MP], priorSha256=[old[MP]['sha256']])
    prior = {inherited[MANIFEST]['sha256']}
    if args.mode == 'full':
        prior.update(rows[MANIFEST]['priorSha256'])
    rows[MANIFEST] = dict(path=MANIFEST, sha256=digest(args.signed), bytes=args.signed.stat().st_size,
                          priorSha256=sorted(prior))
    rows[active] = dict(path=active, sha256=ui, bytes=client.stat().st_size, priorSha256=[])
    selected = rows.keys() if args.mode == 'full' else changes
    doc.update(release=version.name, sourceRevision=args.source, managedSequence=version.sequence,
               serverBaseRevision=(earlier if combined else doc)['sourceRevision'], files=[rows[k] for k in sorted(selected)])
    installed = {row['path']: row for row in doc['files'] + doc['requiredBaseline']}
    check(len(selected) == {'full': 841, 'r15a': 32, 'r16': 2}[args.mode] and
          len({k.casefold() for k in installed}) == len(selected) + len(doc['requiredBaseline']) ==
          1650 + int(args.mode != 'full') and installed[MP]['sha256'] == SERVER and
          all(not k.startswith('cs/launcher-public/parts/') and k != 'cs/launcher-public/app.json' for k in installed),
          'Wrong payload, conflicting paths or embedded launcher')
    for item in channel['files']:
        core = installed['cs/launcher-public/' + managed.blob(item)]
        check((core['sha256'], core['bytes']) == (item['sha256'], item['bytes']), 'Missing signed file')
    check(args.contents.resolve() == args.contents and args.contents.is_relative_to(ROOT/'build'),
          'Use a verified cabinet extraction in the workspace')
    sources = {}
    for name in selected:
        row = rows[name]
        path = args.signed if name == MANIFEST else client if name == active else args.contents/(row['sha256']+'.bin')
        sources[row['sha256']] = managed.checked(path, row)
    return doc, sources, sorted(changes), installed, media, ui, base, version


def seal(args, files, build):
    public = managed.public_key(files['release-public-key.xml'])
    doc, sources, changes, installed, media, ui, base, version = inventory(args, public)
    check(args.delta == (args.mode != 'full'), 'Inconsistent update mode')
    if args.mode != 'r16':
        weapon.fastdl(args, build, installed, media, version=version)
    return admission.seal_payload(args, files, build, doc, sources, changes, base, version, ui,
                                  extra_tools=[Path(__file__), Path(weapon.__file__)],
                                  fastdl=0 if args.mode == 'r16' else len(media))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ('server', 'setup', 'manifest', 'legacy', 'contents', 'publication',
                   'signed', 'fastdl', 'client-receipt', 'output'):
        parser.add_argument('--'+option, type=lambda p: Path(p).absolute(), required=True)
    parser.add_argument('--source', required=True)
    parser.add_argument('--mode', choices=('full', 'r15a', 'r16'), required=True)
    options = parser.parse_args()
    options.delta = options.mode != 'full'
    oneclick.create(options.server, options.setup, options.output, upgrade=lambda files, build: seal(options, files, build))
