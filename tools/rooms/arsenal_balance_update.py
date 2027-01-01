#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Seal R17c server updates from R17b2, optionally cumulative from R16d."""
import argparse
import csv
import io
from pathlib import Path

import admission_update as admission
import classic_challenge_update as classic
import dual_laser_update as dual
import feedback_update as feedback
import managed
import oneclick
import raid_update as raid
from nine_maps_update import GAME_DIR, PUBLIC
from package import MANIFEST, MP, ROOT, digest, put
from soul_update import check

SOURCE = 'dc3d4eb4950d54b8250facfd7d4cb8b77f2d923d'
R17B2 = '198fcfbf4e6f2694614ccd6b077affb7140bd0b23c0e18b89bcfc524cc247e72'
PRIOR = dual.version(True)[1]
PINS = {
    **dual.PINS,
    MP: '483fef1f793552dc7cd8badcf0e409827c951596f7158027525d3afa405133d7',
    feedback.ADMIN: '695f506177565a836b9bf976edd7f8eb395c50f861678e5cecf83a52bdebc4d0',
}


def version(cumulative):
    # Publication.ps1 always verifies the signed document inside the package.
    # Including the identical manifest does not create a client update.
    base, checksum, count = (raid.BASE, raid.PREVIOUS, 36) if cumulative else (PRIOR, R17B2, 3)
    return base, feedback.Release('20270101-R17c', PRIOR.sequence, PRIOR.version,
                                  checksum, base.sequence, count, PINS)


def inventory(args, public, base, release):
    first, original = classic.base_files(args.baseline, raid.PREVIOUS, raid.BASE, 1813)
    doc, last = classic.base_files(args.manifest, R17B2, PRIOR, 1827)
    check(first['bundleId'] == doc['bundleId'] and doc['deltaBase'] == raid.BASE.name and
          doc['serverBaseRevision'] == first['sourceRevision'] and
          args.installed.resolve() == args.installed and args.installed.is_relative_to(ROOT/'build') and
          last[MANIFEST]['sha256'] == dual.GAME and last[dual.ENGINE]['sha256'] == PINS[dual.ENGINE],
          'Expected an isolated R17b2 installation and the R16d baseline')
    for name, row in last.items():
        managed.checked(args.installed/name, row)
    channel = managed.verify((args.installed/MANIFEST).read_bytes(), public)
    check(channel['sequence'] == release.sequence and channel['bundleId'] == doc['bundleId'] and
          [len(channel[k]) for k in ('files', 'resources', 'plugins')] == [21, 266, 12],
          'Unexpected signed game channel')
    for row in channel['files']:
        entry = last[PUBLIC + managed.blob(row)]
        check((entry['sha256'], entry['bytes']) == (row['sha256'], row['bytes']), 'Invalid game blob')

    replacements = {MP: args.mp, feedback.ADMIN: args.admin}
    for name, path in replacements.items():
        check(path.resolve() == path and path.is_relative_to(ROOT/'build') and
              last[name]['sha256'] == dual.PINS[name] and digest(path) == PINS[name],
              'Unexpected server component: ' + name)
    managed.image(args.mp)
    changed = {row['path'] for row in doc['files']}
    check(changed == {n for n, row in last.items() if original.get(n, {}).get('sha256') != row['sha256']}
          and original.keys() <= last.keys() and replacements.keys() <= changed,
          'Invalid cumulative file history')
    if not args.cumulative:
        changed = {*replacements, MANIFEST}
    rows, sources = [], {}
    for name in sorted(changed):
        path = replacements.get(name, args.installed/name)
        checksum = PINS[name] if name in replacements else last[name]['sha256']
        check(digest(path) == checksum, 'Changed during assembly: ' + name)
        # For cumulative updates, retain every valid path through R17b2.
        history = set(last[name]['priorSha256']) if args.cumulative else set()
        history.add(last[name]['sha256'])
        rows.append(dict(path=name, bytes=path.stat().st_size, sha256=checksum,
                         priorSha256=sorted(history - {checksum})))
        sources[checksum] = path
    required = [dict(row, baselineRelease=base.name)
                for name, row in sorted((original if args.cumulative else last).items()) if name not in changed]
    expected = {n: row['sha256'] for n, row in last.items()}
    expected.update({n: PINS[n] for n in replacements})
    check(len(rows) == release.game_files and len(rows) + len(required) == len(expected) and
          {r['path']: r['sha256'] for r in rows + required} == expected, 'Incomplete R17c inventory')
    media_roots = tuple(GAME_DIR + p for p in ('models/', 'resource/', 'sound/', 'sprites/'))
    media = [row for row in rows if row['path'].startswith(media_roots)]
    check(len(media) == (28 if args.cumulative else 0), 'Unexpected FastDL inventory')
    doc.update(release=release.name, sourceRevision=SOURCE, deltaBase=base.name,
               serverBaseRevision=(first if args.cumulative else doc)['sourceRevision'],
               files=rows, requiredBaseline=required)
    return doc, sources, media


def seal(args, files, build):
    base, release = version(args.cumulative)
    doc, sources, media = inventory(args, managed.public_key(files['release-public-key.xml']), base, release)
    if media:
        table = io.StringIO(newline='')
        writer = csv.writer(table, lineterminator='\r\n')
        writer.writerow(['游戏相对路径', '服根来源', '字节', release.label + ' SHA-256'])
        for row in media:
            name = row['path']
            writer.writerow([name.removeprefix(GAME_DIR), name, row['bytes'], row['sha256']])
        put(build/f'FastDL-{base.label}-to-{release.label}.csv', table.getvalue().encode('utf-8-sig'))
    script = files['Update-Server.ps1'].decode('utf-8-sig')
    script = feedback.once(script, f"'{dual.ENGINE}'='{dual.PREVIOUS_ENGINE}'",
                           f"'{dual.ENGINE}'='{PINS[dual.ENGINE]}'")
    files['Update-Server.ps1'] = script.encode('utf-8-sig')
    return admission.seal_payload(args, files, build, doc, sources, [r['path'] for r in doc['files']],
                                  base, release, PINS[managed.UI], room_protocol=3, fastdl=len(media),
                                  extra_tools=[Path(__file__), Path(dual.__file__), Path(classic.__file__),
                                               Path(raid.__file__)])


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ('server', 'setup', 'manifest', 'baseline', 'installed', 'mp', 'admin', 'output'):
        parser.add_argument('--'+option, type=lambda p: Path(p).absolute(), required=True)
    parser.add_argument('--cumulative', action='store_true', help='Include all changes since R16d')
    options = parser.parse_args()
    options.source = SOURCE
    options.delta = True
    oneclick.create(options.server, options.setup, options.output, upgrade=lambda files, build: seal(options, files, build))
