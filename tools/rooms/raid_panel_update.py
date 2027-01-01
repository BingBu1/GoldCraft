#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build a paired R17d MP / client update for R17c or cumulative from R16d."""
import argparse
import csv
import io
import sys
from pathlib import Path

import admission_update as admission
import arsenal_balance_update as balance
import classic_challenge_update as classic
import dual_laser_update as dual
import feedback_update as feedback
import managed
import oneclick
import raid_update as raid
from nine_maps_update import GAME_DIR, PUBLIC
from package import MANIFEST, MP, ROOT, digest, put
from soul_update import check

sys.path.insert(0, str(ROOT / 'tools'))
import csol_hud_resources as hud

SOURCE = '46c7503922bcf6d9ecb3acc38a929eda01cef5eb'
R17C = 'd668584eecdfc555e337e651c2d48d32325f422cec91348efb511cfa288deec0'
GAME = 'ed8e20efeb956fdf88023a9a3e2e23533f34ca21370ed95710c342a7ff7944cb'
PRIOR = balance.version(True)[1]
PINS = {
    **balance.PINS,
    MP: 'f84aad0247dc8d52184818291685ce4423a842c3863ea163e19bc590966bc4b8',
    managed.UI: 'a2cbe32438f9c275e75a7f707c2bf7f09a4f20dd75d21105d80f9edfd44470eb',
}


def version(cumulative):
    base, checksum, count = (raid.BASE, raid.PREVIOUS, 48) if cumulative else (PRIOR, R17C, 15)
    return base, feedback.Release('20270101-R17d', 2027010102, '2027.1.1.2',
                                  checksum, base.sequence, count, PINS)


def inventory(args, public, base, release):
    first, original = classic.base_files(args.baseline, raid.PREVIOUS, raid.BASE, 1813)
    doc, last = classic.base_files(args.manifest, R17C, PRIOR, 1827)
    check(first['bundleId'] == doc['bundleId'] and doc['deltaBase'] == raid.BASE.name and
          doc['serverBaseRevision'] == first['sourceRevision'] and original.keys() <= last.keys() and
          last[MANIFEST]['sha256'] == dual.GAME and last[dual.ENGINE]['sha256'] == PINS[dual.ENGINE],
          'Expected the R17c cumulative revision and its R16d ancestor')
    for directory in (args.installed, args.art):
        check(directory.resolve() == directory and directory.is_relative_to(ROOT / 'build'),
              'Expected isolated assembly inputs')
    for name, row in last.items():
        managed.checked(args.installed / name, row)
    for file, checksum in [(args.mp, PINS[MP]), (args.client, PINS[managed.UI]), (args.signed, GAME)]:
        check(file.resolve() == file and file.is_relative_to(ROOT / 'build') and digest(file) == checksum,
              'Unexpected R17d component')
    managed.image(args.mp)
    managed.image(args.client)
    link = dual.blob(managed.LINK, PINS)
    old, channel, _ = managed.compose((args.installed / MANIFEST).parent, public, args.client,
                                      args.installed / link, release.version, release.sequence)
    check(old['sequence'] == PRIOR.sequence and old['bundleId'] == doc['bundleId'] and
          [len(channel[k]) for k in ('files', 'resources', 'plugins')] == [21, 266, 12] and
          {row['path'] for row in channel['files'] if row not in old['files']} == {managed.UI} and
          managed.verify(args.signed.read_bytes(), public) == channel, 'Unexpected signed game channel')
    ui = dual.blob(managed.UI, PINS)
    retired = dual.blob(managed.UI, balance.PINS)
    check(retired not in original and ui not in last and last[retired]['sha256'] == balance.PINS[managed.UI],
          'Unexpected client history')
    changes = {MP: args.mp, MANIFEST: args.signed, ui: args.client}
    expected = {n: row['sha256'] for n, row in last.items() if n != retired}
    expected.update({MP: PINS[MP], MANIFEST: GAME, ui: PINS[managed.UI]})
    art = hud.raid_panel_contract(ROOT)
    check(len(art) == 12 and all(GAME_DIR + n not in last for n in art), 'Unexpected raid panel inventory')
    for path, (_, checksum) in art.items():
        name, source = GAME_DIR + path, args.art / path
        check(source.resolve() == source and digest(source) == checksum, 'Wrong use-key resource: ' + path)
        changes[name] = source
        expected[name] = checksum
    if args.cumulative:
        for name, row in last.items():
            if name not in changes and name != retired and original.get(name, {}).get('sha256') != row['sha256']:
                changes[name] = args.installed / name

    rows, sources = [], {}
    for name, path in sorted(changes.items()):
        checksum = expected[name]
        check(digest(path) == checksum, 'Changed during assembly: ' + name)
        history = set()
        if name in last:
            history.add(last[name]['sha256'])
            if args.cumulative:
                history.update(last[name]['priorSha256'])
                if name in original:
                    history.add(original[name]['sha256'])
        rows.append(dict(path=name, bytes=path.stat().st_size, sha256=checksum,
                         priorSha256=sorted(history - {checksum})))
        sources[checksum] = path
    required = [dict(row, baselineRelease=base.name)
                for name, row in sorted((original if args.cumulative else last).items())
                if name not in changes and name != retired]
    target = {r['path']: r for r in rows + required}
    check(len(rows) == release.game_files and len({n.casefold() for n in target}) == len(rows) + len(required) == 1839
          and {n: r['sha256'] for n, r in target.items()} == expected, 'Incomplete R17d inventory')
    for row in channel['files']:
        entry = target[PUBLIC + managed.blob(row)]
        check((entry['sha256'], entry['bytes']) == (row['sha256'], row['bytes']), 'Invalid signed game file')
    roots = tuple(GAME_DIR + p for p in ('models/', 'resource/', 'sound/', 'sprites/'))
    media = [row for row in rows if row['path'].startswith(roots)]
    check(len(media) == (40 if args.cumulative else 12), 'Unexpected FastDL inventory')
    doc.update(release=release.name, managedSequence=release.sequence, sourceRevision=SOURCE, deltaBase=base.name,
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
                                               Path(raid.__file__), Path(balance.__file__), Path(hud.__file__)])


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ('server', 'setup', 'manifest', 'baseline', 'installed', 'mp', 'client', 'signed', 'art', 'output'):
        parser.add_argument('--'+option, type=lambda p: Path(p).absolute(), required=True)
    parser.add_argument('--cumulative', action='store_true', help='Include all changes since R16d')
    options = parser.parse_args()
    options.source = SOURCE
    options.delta = True
    oneclick.create(options.server, options.setup, options.output, upgrade=lambda files, build: seal(options, files, build))
