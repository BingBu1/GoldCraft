# SPDX-License-Identifier: GPL-3.0-or-later
"""Assemble the Trapgate server and signed player update from R17e or R16d."""

import argparse
import csv
import io
import json
from pathlib import Path

import admission_update as admission
import classic_challenge_update as classic
import classic_raid_update as previous
import dual_laser_update as dual
import feedback_update as feedback
import managed
import oneclick
import raid_update as raid
from nine_maps_update import GAME_DIR, PUBLIC
from package import MANIFEST, MP, ROOT, digest, put
from soul_update import check

SOURCE = '947b6dfca1c82fba6824116aa647a401dd9f8faf'
R17E = '2706a31c516e38f2ab7750171df32835315ed91df62d09353ef97d0aa1b8e958'
GAME = '6d51a19aff2d997d4669c33b1fc84b8dafa3c206efa9aff0c1a385164cdcf126'
ASSET_LIST = 'e895d516d825dd4d1c55ef75a2dcf6ec362ef083b3463df5d480fcad71d6a074'
HOST = 'RoomHost.exe'
PRIOR = previous.version(True)[1]
PINS = {
    **previous.PINS,
    MP: '5dbb89b2eb6d517f43163c20e21ed88eecf92821075b6cbc659fa12cdc144097',
    HOST: 'a8cef1fb1223047994126d6570c97e53164c1ae5773a5216ef6d1ade5d76da3b',
    dual.ENGINE: '86f5d0fe02f4baaad5c4d2fdcdcfcfd5a0da533e4ee4dfd9ab3222624c22addc',
    managed.UI: '527abf0abbb20f15a3778e473237146cb6fe8fb03d8a72700f8f02d4e287dbb1',
    managed.LINK: 'd2401deee7c8d8a0c97c1544b4604330d1bddf5f05dc150a6ea650986df9880e',
}


def version(cumulative):
    base, checksum, count = (raid.BASE, raid.PREVIOUS, 76) if cumulative else (PRIOR, R17E, 34)
    return base, feedback.Release('20270102-R17f', 2027010201, '2027.1.2.1', checksum,
                                  base.sequence, count, PINS)


def local(path):
    check(path == path.resolve() and path.is_relative_to(ROOT / 'build'), 'Expected isolated assembly inputs')
    return path


def inventory(args, public, base, release):
    first, original = classic.base_files(args.baseline, raid.PREVIOUS, raid.BASE, 1813)
    doc, last = classic.base_files(args.manifest, R17E, PRIOR, 1839)
    check(first['bundleId'] == doc['bundleId'] and doc['deltaBase'] == raid.BASE.name and
          doc['serverBaseRevision'] == first['sourceRevision'] and original.keys() <= last.keys() and
          last[MANIFEST]['sha256'] == previous.panel.GAME, 'Unexpected installed server version')
    for name, row in last.items():
        managed.checked(local(args.installed / name), row)
    for name, path in ((MP, args.mp), (HOST, args.host), (dual.ENGINE, args.engine),
                       (managed.UI, args.client), (managed.LINK, args.link)):
        check(managed.image(local(path))['sha256'] == PINS[name], 'Unexpected component: ' + name)

    old, channel, _ = managed.compose((args.installed / MANIFEST).parent, public, args.client,
                                      args.link, release.version, release.sequence)
    check(old['sequence'] == PRIOR.sequence and old['bundleId'] == doc['bundleId'] and
          [len(channel[k]) for k in ('files', 'resources', 'plugins')] == [21, 266, 12] and
          {row['path'] for row in channel['files'] if row not in old['files']} == {managed.UI, managed.LINK} and
          digest(local(args.signed)) == GAME and managed.verify(args.signed.read_bytes(), public) == channel,
          'Unexpected signed game channel')

    changes = {MP: args.mp, HOST: args.host, dual.ENGINE: args.engine, MANIFEST: args.signed}
    expected = {name: row['sha256'] for name, row in last.items()}
    expected.update({MP: PINS[MP], HOST: PINS[HOST], dual.ENGINE: PINS[dual.ENGINE], MANIFEST: GAME})
    for component, path in ((managed.UI, args.client), (managed.LINK, args.link)):
        # Keep the previous content-addressed blob on disk for rollback. It
        # need not be installed by servers which skipped the earlier update.
        retired = dual.blob(component, previous.PINS)
        current = dual.blob(component, PINS)
        check(retired not in original and current not in last and
              expected.pop(retired) == previous.PINS[component], 'Unexpected retired game file')
        changes[current] = path
        expected[current] = PINS[component]

    report = json.loads(local(args.asset_dir / 'report.json').read_bytes())
    pack = report['files']
    check(report['ticket'] == 60209 and report['map'] == 'zs_trapgate' and len(pack) == 28 and
          managed.sha(json.dumps(pack, sort_keys=True, separators=(',', ':')).encode()) == ASSET_LIST,
          'Unexpected Trapgate assets')
    for name, sha in pack.items():
        path = local(args.asset_dir / 'cstrike' / name)
        key = GAME_DIR + name
        check((key in last) == (name == 'maps/ZBS_message.cso') and
              key not in changes and digest(path) == sha, 'Invalid scenario resource: ' + name)
        changes[key] = path
        expected[key] = sha
    if args.cumulative:
        for name, row in last.items():
            if name in expected and name not in changes and original.get(name, {}).get('sha256') != row['sha256']:
                changes[name] = args.installed / name

    sources, rows = {}, []
    for name, path in sorted(changes.items()):
        checksum = expected[name]
        check(digest(path) == checksum, 'Changed during assembly: ' + name)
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

    required = [dict(row, baselineRelease=base.name)
                for name, row in sorted((original if args.cumulative else last).items())
                if name in expected and name not in changes]
    target = {row['path']: row for row in rows + required}
    check(len(rows) == release.game_files and len({n.casefold() for n in target}) == len(rows) + len(required)
          == 1866 and {n: row['sha256'] for n, row in target.items()} == expected, 'Incomplete R17f inventory')
    for row in channel['files']:
        entry = target[PUBLIC + managed.blob(row)]
        check((entry['sha256'], entry['bytes']) == (row['sha256'], row['bytes']), 'Invalid signed game file')
    roots = tuple(GAME_DIR + p for p in ('models/', 'resource/', 'sound/', 'sprites/', 'gfx/'))
    media = [row for row in rows if row['path'].startswith(roots) or row['path'].endswith(('.wad', '.bsp'))]
    check(len(media) == (54 if args.cumulative else 14) and
          all(row['path'].startswith(GAME_DIR) for row in media), 'Unexpected FastDL inventory')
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
                                               Path(raid.__file__), Path(previous.__file__), Path(previous.panel.__file__),
                                               Path(previous.panel.balance.__file__), Path(previous.panel.hud.__file__)])


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ('server', 'setup', 'manifest', 'baseline', 'installed', 'mp', 'host', 'engine', 'client',
                   'link', 'signed', 'asset-dir', 'output'):
        parser.add_argument('--'+option, type=lambda p: Path(p).absolute(), required=True)
    parser.add_argument('--cumulative', action='store_true', help='Include all changes since R16d')
    options = parser.parse_args()
    options.source = SOURCE
    options.delta = True
    oneclick.create(options.server, options.setup, options.output, upgrade=lambda files, build: seal(options, files, build))
