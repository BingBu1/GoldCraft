#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build R17a for a verified R17 server or cumulatively from R16d."""
import argparse
import csv
import io
from pathlib import Path

import admission_update as admission
import feedback_update as feedback
import managed
import oneclick
import raid_update as previous
from nine_maps_update import GAME_DIR, HOST, PUBLIC
from package import MANIFEST, MP, ROOT, digest, put
from soul_update import check, read

SOURCE = '59dc639ae8b6034f26f44361ee641dcd94694081'
R17 = '7353b5d22b75fad9e55f9b0ee3e9e2db461bc787f02ac6f296588694f6dc8e0d'
GAME = 'b2494ab5d690cb3a4b02883f1cc93474c6e79283c93e958b48efb93fdb739f0f'
PINS = {
    **previous.RELEASE.accepted,
    MP: 'd141974e3489ed59f7a8f48479138e6fa4805776d1a3425452a7596f24b142bf',
    HOST: '1bd28fd27aa7282aaf4917f73b8bdb19463ce02836cb338990a07ffeac149b4e',
    managed.UI: '7f13cb54d5a5e2b130a62f50c6a284ab6cce4f305280d1277f4b83f5e78f9718',
    managed.LINK: 'f890c8d77120cc6718290fa09d709da41aacf91090963d0e802c25355ebb8ea4',
}


def version(cumulative):
    base, checksum, count = ((previous.BASE, previous.PREVIOUS, 34) if cumulative
                             else (previous.RELEASE, R17, 5))
    return base, feedback.Release('20261231-R17a', 2026123102, '2026.12.31.2',
                                  checksum, base.sequence, count, PINS)


def base_files(path, checksum, release, count):
    check(path.resolve() == path and digest(path) == checksum, 'Unexpected ' + release.label + ' manifest')
    doc = read(path)
    rows = doc['files'] + doc['requiredBaseline']
    table = {row['path']: row for row in rows}
    check(doc['release'] == release.name and doc['managedSequence'] == release.sequence and
          doc['launcherPolicy'] == 'preserve' and len(rows) == len(table) == count,
          'Unexpected base game inventory')
    return doc, table


def inventory(args, public, base, release):
    earlier, r16 = base_files(args.baseline, previous.PREVIOUS, previous.BASE, 1813)
    doc, r17 = base_files(args.manifest, R17, previous.RELEASE, 1826)
    check(earlier['bundleId'] == doc['bundleId'] and r16.keys() <= r17.keys() and
          args.installed.resolve() == args.installed and args.installed.is_relative_to(ROOT),
          'Expected a local R17 installation')
    for name, row in r17.items():
        managed.checked(args.installed/name, row)
    for name, file in [(MP, args.mp), (HOST, args.host), (managed.UI, args.client), (managed.LINK, args.link)]:
        check(file.resolve() == file and file.is_relative_to(ROOT/'build') and
              managed.image(file)['sha256'] == PINS[name], 'Unexpected R17a component: ' + name)
    check(args.signed.resolve() == args.signed and args.signed.is_relative_to(ROOT/'build') and
          digest(args.signed) == GAME and r17[MANIFEST]['sha256'] == previous.GAME, 'Unexpected game channel')
    old, channel, _ = managed.compose((args.installed/MANIFEST).parent, public, args.client, args.link,
                                       release.version, release.sequence)
    check(old['sequence'] == previous.RELEASE.sequence and old['bundleId'] == doc['bundleId'] and
          [len(channel[k]) for k in ('files', 'resources', 'plugins')] == [21, 266, 12] and
          {row['path'] for row in channel['files'] if row not in old['files']} == {managed.UI, managed.LINK} and
          managed.verify(args.signed.read_bytes(), public) == channel, 'Signed components changed')

    def blob(name, pins):
        return PUBLIC + managed.blob(dict(path=name, sha256=pins[name]))

    # Rollback keeps the original content-addressed R17 UI on disk if present.
    # It is not required on R16d or sent to a server that skipped R17.
    retired = blob(managed.UI, previous.RELEASE.accepted)
    check(retired not in r16 and r17[retired]['sha256'] == previous.RELEASE.accepted[managed.UI],
          'Unexpected retired client')
    changes = {MP: (args.mp, PINS[MP]), HOST: (args.host, PINS[HOST]), MANIFEST: (args.signed, GAME),
               blob(managed.UI, PINS): (args.client, PINS[managed.UI]),
               blob(managed.LINK, PINS): (args.link, PINS[managed.LINK])}
    media = set()
    if args.cumulative:
        directories = tuple(GAME_DIR + p for p in ('models/', 'resource/', 'sound/', 'sprites/'))
        for name, row in r17.items():
            if name in changes or name == retired or r16.get(name, {}).get('sha256') == row['sha256']:
                continue
            if name != feedback.ADMIN:
                check(name.startswith(directories), 'Invalid inherited path')
                media.add(name)
            changes[name] = args.installed/name, row['sha256']
        check(len(media) == 28 and feedback.ADMIN in changes, 'Incomplete R17 media')

    rows, sources = [], {}
    origins = (r16, r17) if args.cumulative else (r17,)
    for name, (file, checksum) in sorted(changes.items()):
        check(digest(file) == checksum, 'Game component changed during assembly')
        before = {table[name]['sha256'] for table in origins if name in table}
        rows.append(dict(path=name, bytes=file.stat().st_size, sha256=checksum, priorSha256=sorted(before - {checksum})))
        sources[checksum] = file

    original = r16 if args.cumulative else r17
    required = [dict(row, baselineRelease=base.name) for name, row in sorted(original.items())
                if name not in changes and name != retired]
    target = {row['path']: row for row in rows + required}
    check(len(rows) == release.game_files and len({n.casefold() for n in target}) == len(rows) + len(required) == 1827
          and all(target[n]['sha256'] == row['sha256'] for n, row in r17.items()
                  if n not in (retired, MANIFEST, MP, HOST)), 'Incomplete R17a target')
    for row in channel['files']:
        target_row = target[PUBLIC + managed.blob(row)]
        check((target_row['sha256'], target_row['bytes']) == (row['sha256'], row['bytes']), 'Missing signed file')
    doc.update(release=release.name, managedSequence=release.sequence, sourceRevision=SOURCE, deltaBase=base.name,
               serverBaseRevision=(earlier if args.cumulative else doc)['sourceRevision'],
               files=rows, requiredBaseline=required)
    return doc, sources, media


def seal(args, files, build):
    base, release = version(args.cumulative)
    doc, sources, media = inventory(args, managed.public_key(files['release-public-key.xml']), base, release)
    if media:
        table = io.StringIO(newline='')
        writer = csv.writer(table, lineterminator='\r\n')
        writer.writerow(['游戏相对路径', '服根来源', '字节', release.label + ' SHA-256'])
        for row in doc['files']:
            name = row['path']
            if name in media:
                writer.writerow([name.removeprefix(GAME_DIR), name, row['bytes'], row['sha256']])
        put(build/f'FastDL-{base.label}-to-{release.label}.csv', table.getvalue().encode('utf-8-sig'))
    return admission.seal_payload(args, files, build, doc, sources, [row['path'] for row in doc['files']],
                                  base, release, PINS[managed.UI], room_protocol=3, fastdl=len(media),
                                  extra_tools=[Path(__file__), Path(previous.__file__)])


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ('server', 'setup', 'manifest', 'baseline', 'installed', 'mp', 'host', 'client', 'link',
                   'signed', 'output'):
        parser.add_argument('--'+option, type=lambda p: Path(p).absolute(), required=True)
    parser.add_argument('--cumulative', action='store_true', help='Include all changes since R16d')
    options = parser.parse_args()
    options.source = SOURCE
    options.delta = True  # Both routes require an installed base. Neither replaces the launcher.
    oneclick.create(options.server, options.setup, options.output, upgrade=lambda files, build: seal(options, files, build))
