#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Seal the R17e server controls for R17d or cumulative from R16d."""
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
import raid_panel_update as panel
import raid_update as raid
from nine_maps_update import GAME_DIR, PUBLIC
from package import MANIFEST, MP, ROOT, digest, put
from soul_update import check

SOURCE = '16770e8df361df2e3c48678cd1a9bfe8cd5d2d21'
R17D = '741c680ec82308eb49131be78f9b4704cb878223146be2382b19162e368f4422'
PRIOR = panel.version(True)[1]
PINS = {
    **panel.PINS,
    MP: 'd4d896efb51d38330a3088b341d9785cca02e162e07754a2fe25508ae545bfc7',
    feedback.ADMIN: 'fe8aace1e655637bca572b47bcf739aafba3e8fd26ee38c29f017b4ffc08412c',
}


def version(cumulative):
    # Publication.ps1 always verifies the signed document inside the package.
    # Including the identical manifest does not create a client update.
    base, checksum, count = (raid.BASE, raid.PREVIOUS, 48) if cumulative else (PRIOR, R17D, 3)
    return base, feedback.Release('20270101-R17e', PRIOR.sequence, PRIOR.version,
                                  checksum, base.sequence, count, PINS)


def inventory(args, public, base, release):
    first, original = classic.base_files(args.baseline, raid.PREVIOUS, raid.BASE, 1813)
    doc, last = classic.base_files(args.manifest, R17D, PRIOR, 1839)
    check(first['bundleId'] == doc['bundleId'] and doc['deltaBase'] == raid.BASE.name and
          doc['serverBaseRevision'] == first['sourceRevision'] and
          args.installed.resolve() == args.installed and args.installed.is_relative_to(ROOT/'build') and
          last[MANIFEST]['sha256'] == panel.GAME and last[dual.ENGINE]['sha256'] == PINS[dual.ENGINE],
          'Expected an isolated R17d installation and the R16d baseline')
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
              last[name]['sha256'] == panel.PINS[name] and digest(path) == PINS[name],
              'Unexpected server component: ' + name)
    managed.image(args.mp)
    check(args.admin.read_bytes()[:4] == b'XXMA', 'Expected the compiled scenario admin plugin')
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
        # For cumulative updates, retain every valid path through R17d.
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
          {r['path']: r['sha256'] for r in rows + required} == expected, 'Incomplete R17e inventory')
    media_roots = tuple(GAME_DIR + p for p in ('models/', 'resource/', 'sound/', 'sprites/'))
    media = [row for row in rows if row['path'].startswith(media_roots)]
    check(len(media) == (40 if args.cumulative else 0), 'Unexpected FastDL inventory')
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
                                               Path(raid.__file__), Path(panel.__file__), Path(panel.balance.__file__),
                                               Path(panel.hud.__file__)])


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ('server', 'setup', 'manifest', 'baseline', 'installed', 'mp', 'admin', 'output'):
        parser.add_argument('--'+option, type=lambda p: Path(p).absolute(), required=True)
    parser.add_argument('--cumulative', action='store_true', help='Include all changes since R16d')
    options = parser.parse_args()
    options.source = SOURCE
    options.delta = True
    oneclick.create(options.server, options.setup, options.output, upgrade=lambda files, build: seal(options, files, build))
