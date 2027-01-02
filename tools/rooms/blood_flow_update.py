#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Seal R17h with the matching scene and ragdoll libraries for R17g and R16d servers."""
import argparse
from pathlib import Path

import admission_update as admission
import classic_challenge_update as classic
import dual_laser_update as dual
import feedback_update as feedback
import managed
import oneclick
import classic_raid_update as classic_raid
import raid_update as raid
import trapgate_update as trapgate
import shop_response_update as previous
from nine_maps_update import GAME_DIR, PUBLIC
from package import MANIFEST, MP, digest
from soul_update import check

SOURCE = 'c33c12d966a6aed189545b2a87106e05aeb7eef8'
R17G = '7ffc6cce7327fa8db0574dc24c7771b04d3412dc7d6a1f93232f3e20c0aef0dd'
GAME = 'd5e2c71e810d1abefcaaec1a759545cdf43a7a88a9a261fd1ca938b16f158129'
PRIOR = previous.version(True)[1]
PLUGINS = {
    managed.UI: '6305180d29ab398db29fba75afa8f7ded88a103ee81a0b1f626ff37ad2b443bd',
    'cstrike/metahook/plugins/BulletPhysics.dll': 'a1a67fb3db54b7de9171b424dcd002895f768fe003a976bd66620e188b9f9548',
    'cstrike/metahook/plugins/BulletPhysics_AVX2.dll': 'dec848ea2cc8a42ecaf80af27ed9a5f7d7d5828b8abf19f8e58f7ced156f6fb2',
}
PINS = {**previous.PINS, **PLUGINS}


def version(cumulative):
    base, checksum, count = (raid.BASE, raid.PREVIOUS, 78) if cumulative else (PRIOR, R17G, 4)
    return base, feedback.Release('20270102-R17h', 2027010203, '2027.1.2.3', checksum,
                                  base.sequence, count, PINS)


def channel(publication, public, plugins):
    release = version(False)[1]
    scene = trapgate.local(plugins / Path(managed.UI).name)
    result = admission.replace_plugin(trapgate.local(publication), public, scene, PRIOR, release,
                                       previous.GAME, managed.UI, previous.PINS[managed.UI])
    rows = {row['path']: row for row in result['files']}
    check(PLUGINS.keys() <= rows.keys() and 'BulletPhysics.dll' in result['plugins'],
          'Incomplete physics publication')
    for name, expected in PLUGINS.items():
        path = trapgate.local(plugins / Path(name).name)
        image = managed.image(path)
        check(image['sha256'] == expected, 'Unexpected release component: ' + name)
        rows[name].update(image)
    return result


def inventory(args, public, base, release):
    first, original = classic.base_files(args.baseline, raid.PREVIOUS, raid.BASE, 1813)
    doc, last = classic.base_files(args.manifest, R17G, PRIOR, 1866)
    check(first['bundleId'] == doc['bundleId'] and doc['deltaBase'] == raid.BASE.name and
          doc['serverBaseRevision'] == first['sourceRevision'] and original.keys() <= last.keys() and
          last[MANIFEST]['sha256'] == previous.GAME and last[MP]['sha256'] == PINS[MP],
          'Expected the issued R17g inventory')
    signed = channel(args.publication, public, args.plugins)
    check(signed['bundleId'] == doc['bundleId'] and digest(trapgate.local(args.signed)) == GAME and
          managed.verify(args.signed.read_bytes(), public) == signed, 'Signed game release mismatch')

    # Keep both original R16d physics blobs as prerequisites for rollback.
    # The interim R17g UI is only present on servers that took that update.
    retired = dual.blob(managed.UI, previous.PINS)
    check(retired not in original and last[retired]['sha256'] == previous.PINS[managed.UI],
          'Unexpected predecessor UI')
    expected = {name: row['sha256'] for name, row in last.items() if name != retired}
    expected[MANIFEST] = GAME
    changes = {MANIFEST: args.signed}
    for name, checksum in PLUGINS.items():
        path = dual.blob(name, PINS)
        check(path not in last, 'Existing release blob: ' + name)
        expected[path] = checksum
        changes[path] = args.plugins / Path(name).name
    baseline = original if args.cumulative else last
    for name, checksum in expected.items():
        if name not in changes and baseline.get(name, {}).get('sha256') != checksum:
            changes[name] = trapgate.local(args.contents / (checksum + '.bin'))

    rows, sources = [], {}
    for name, path in sorted(changes.items()):
        checksum = expected[name]
        check(digest(path) == checksum, 'Invalid payload: ' + name)
        history = set()
        if name in last:
            history.add(last[name]['sha256'])
            if args.cumulative:
                history.update(last[name].get('priorSha256', []))
        if name in baseline:
            history.add(baseline[name]['sha256'])
        rows.append(dict(path=name, bytes=path.stat().st_size, sha256=checksum,
                         priorSha256=sorted(history - {checksum})))
        sources[checksum] = path
    required = [dict(row, baselineRelease=base.name) for name, row in sorted(baseline.items())
                if name in expected and name not in changes]
    target = {row['path']: row for row in rows + required}
    check(len(rows) == release.game_files and len({n.casefold() for n in target}) == len(rows) + len(required)
          == 1868 and {name: row['sha256'] for name, row in target.items()} == expected, 'Incomplete R17h inventory')
    for row in signed['files']:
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
    script = files['Update-Server.ps1'].decode('utf-8-sig')
    script = feedback.once(script, f"'{dual.ENGINE}'='{dual.PREVIOUS_ENGINE}'",
                           f"'{dual.ENGINE}'='{PINS[dual.ENGINE]}'")
    files['Update-Server.ps1'] = script.encode('utf-8-sig')
    tools = [Path(module.__file__) for module in
             (previous, trapgate, classic_raid, dual, classic, raid, feedback)]
    return admission.seal_payload(args, files, build, doc, sources, [r['path'] for r in doc['files']],
                                  base, release, PINS[managed.UI], room_protocol=3, fastdl=len(media),
                                  extra_tools=[Path(__file__), *tools])


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ('server', 'setup', 'manifest', 'baseline', 'contents', 'publication', 'plugins', 'signed', 'output'):
        parser.add_argument('--' + option, type=lambda p: Path(p).absolute(), required=True)
    parser.add_argument('--cumulative', action='store_true', help='Include all changes since R16d')
    options = parser.parse_args()
    options.source = SOURCE
    options.delta = True
    oneclick.assemble(options.server, options.setup, options.output, previous.SETUP,
                      lambda files, build: seal(options, files, build))
