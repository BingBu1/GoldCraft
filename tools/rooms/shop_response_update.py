#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the R17g shop response update from sealed R16d and R17f inventories."""
import argparse
from pathlib import Path

import admission_update as admission
import classic_challenge_update as classic
import dual_laser_update as dual
import feedback_update as feedback
import managed
import oneclick
import raid_update as raid
import trapgate_update as previous
from nine_maps_update import GAME_DIR, PUBLIC
from package import MANIFEST, MP, digest
from soul_update import check

SOURCE = 'd1a092e389e8b3d9ae79e9a99300c54b70c1d2c2'
R17F = '7766e6933c7df46e9e191e84d83e41c17161613d3c26b09f012ae9017e876bc2'
SETUP = '9fa81774fa2983560fc70f05ce423845a572d17dd9405ee8433e52d62dcc666a'
GAME = '25ac6fd802e322ebf754754a25d0fa486eb960e102c3e66c47af29bfca52a0ac'
PRIOR = previous.version(True)[1]
PINS = {
    **previous.PINS,
    MP: '958483929e86d0ed775b227956b79cc999d3543984c9755efff30fc99cbabe01',
    managed.UI: 'd88240ce793d4537f955b5e602f7d30e894437015b844625cc6a073dce5fa49f',
}


def version(cumulative):
    base, checksum, count = (raid.BASE, raid.PREVIOUS, 76) if cumulative else (PRIOR, R17F, 3)
    return base, feedback.Release('20270102-R17g', 2027010202, '2027.1.2.2', checksum,
                                  base.sequence, count, PINS)


def inventory(args, public, base, release):
    first, original = classic.base_files(args.baseline, raid.PREVIOUS, raid.BASE, 1813)
    doc, last = classic.base_files(args.manifest, R17F, PRIOR, 1866)
    check(first['bundleId'] == doc['bundleId'] and doc['deltaBase'] == raid.BASE.name and
          doc['serverBaseRevision'] == first['sourceRevision'] and original.keys() <= last.keys() and
          last[MANIFEST]['sha256'] == previous.GAME and last[MP]['sha256'] == previous.PINS[MP],
          'Expected the issued R17f cumulative inventory')
    for name, path in ((MP, args.mp), (managed.UI, args.client)):
        check(managed.image(previous.local(path))['sha256'] == PINS[name], 'Unexpected component: ' + name)
    channel = admission.replace_plugin(previous.local(args.publication), public, args.client, PRIOR, release,
                                       previous.GAME, managed.UI, previous.PINS[managed.UI])
    check(channel['bundleId'] == doc['bundleId'] and digest(previous.local(args.signed)) == GAME and
          managed.verify(args.signed.read_bytes(), public) == channel, 'Signed game release mismatch')
    retired = dual.blob(managed.UI, previous.PINS)
    current = dual.blob(managed.UI, PINS)
    check(retired not in original and current not in last and last[retired]['sha256'] == previous.PINS[managed.UI],
          'Unexpected previous menu plug-in')
    changes = {MP: args.mp, MANIFEST: args.signed, current: args.client}
    expected = {name: row['sha256'] for name, row in last.items() if name != retired}
    expected.update({MP: PINS[MP], MANIFEST: GAME, current: PINS[managed.UI]})
    if args.cumulative:
        for name, row in last.items():
            if name in expected and name not in changes and original.get(name, {}).get('sha256') != row['sha256']:
                changes[name] = previous.local(args.contents / (row['sha256'] + '.bin'))

    rows, sources = [], {}
    for name, path in sorted(changes.items()):
        checksum = expected[name]
        check(digest(path) == checksum, 'Invalid update contents: ' + name)
        history = set()
        if name in last:
            history.add(last[name]['sha256'])
            if args.cumulative:
                history.update(last[name].get('priorSha256', []))
        if args.cumulative and name in original:
            history.add(original[name]['sha256'])
        rows.append(dict(path=name, bytes=path.stat().st_size, sha256=checksum,
                         priorSha256=sorted(history - {checksum})))
        sources[checksum] = path
    baseline = original if args.cumulative else last
    required = [dict(row, baselineRelease=base.name) for name, row in sorted(baseline.items())
                if name in expected and name not in changes]
    target = {row['path']: row for row in rows + required}
    check(len(rows) == release.game_files and len({n.casefold() for n in target}) == len(rows) + len(required)
          == 1866 and {name: row['sha256'] for name, row in target.items()} == expected,
          'Incomplete shop release')
    for row in channel['files']:
        entry = target[PUBLIC + managed.blob(row)]
        check((entry['sha256'], entry['bytes']) == (row['sha256'], row['bytes']), 'Invalid signed game file')
    roots = tuple(GAME_DIR + p for p in ('models/', 'resource/', 'sound/', 'sprites/', 'gfx/'))
    media = [row for row in rows if row['path'].startswith(roots) or row['path'].endswith(('.wad', '.bsp'))]
    check(len(media) == (54 if args.cumulative else 0) and
          all(row['sha256'] == last[row['path']]['sha256'] for row in media), 'Unexpected FastDL changes')
    doc.update(release=release.name, managedSequence=release.sequence, sourceRevision=SOURCE, deltaBase=base.name,
               serverBaseRevision=(first if args.cumulative else doc)['sourceRevision'],
               files=rows, requiredBaseline=required)
    return doc, sources, media


def seal(args, files, build):
    base, release = version(args.cumulative)
    doc, sources, media = inventory(args, managed.public_key(files['release-public-key.xml']), base, release)
    # Inherit the R17f engine pin. This release has no engine or FastDL changes.
    script = files['Update-Server.ps1'].decode('utf-8-sig')
    script = feedback.once(script, f"'{dual.ENGINE}'='{dual.PREVIOUS_ENGINE}'",
                           f"'{dual.ENGINE}'='{PINS[dual.ENGINE]}'")
    files['Update-Server.ps1'] = script.encode('utf-8-sig')
    return admission.seal_payload(args, files, build, doc, sources, [r['path'] for r in doc['files']],
                                  base, release, PINS[managed.UI], room_protocol=3, fastdl=len(media),
                                  extra_tools=[Path(__file__), Path(dual.__file__), Path(classic.__file__),
                                               Path(raid.__file__), Path(previous.__file__),
                                               Path(previous.previous.__file__), Path(feedback.__file__)])


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ('server', 'setup', 'manifest', 'baseline', 'contents', 'publication', 'mp', 'client',
                   'signed', 'output'):
        parser.add_argument('--' + option, type=lambda p: Path(p).absolute(), required=True)
    parser.add_argument('--cumulative', action='store_true', help='Include all changes since R16d')
    options = parser.parse_args()
    options.source = SOURCE
    options.delta = True
    oneclick.assemble(options.server, options.setup, options.output, SETUP,
                      lambda files, build: seal(options, files, build))
