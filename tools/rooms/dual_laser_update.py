#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the R17b Angra update from an installed R17a, optionally cumulative from R16d."""
import argparse
import csv
import io
from pathlib import Path

import admission_update as admission
import classic_challenge_update as classic
import feedback_update as feedback
import managed
import oneclick
import raid_update as raid
from nine_maps_update import GAME_DIR, HOST, PUBLIC
from package import MANIFEST, MP, ROOT, digest, put
from soul_update import check

SOURCE = '829bafcd349b2bc29b5060b051844251183405b4'
R17A = '0f570e39f7027be01b28f5925dfa2f5029f2ae37f3af340d63aaf74f1390c264'
GAME = 'ee98b7eef805509326381eb97bc244db592ab647c34cec9267359c294cbde7a2'
ENGINE = 'cs/swds.dll'
PREVIOUS_ENGINE = 'bd9acd92a2652fdd6e85c549ac98ec8510c0a2b073bf42a24f0a9eb1c35492b0'
EDITION = 'R17b'
PINS = {
    **classic.PINS,
    ENGINE: '7006254506c8ff3e99a35af88fc73e522e42ff04ecbc39aee4f2031e66124137',
    MP: '7b5ed40d0a1f237e9831faccb2d29261165fb9884900055ad08ce6d47083c49c',
    managed.UI: 'ab2db582dc748e8a041b4ba63897bc328535533606d1ca3884e1fdca05864c1f',
    feedback.ADMIN: '5026c4cae2d8bb577c53aa5b971b40f24d49e2f258810a2470c3042b89ce9050',
    feedback.MODULE: '5b43cb102a8c996bf4df9bb7e601f5baf9154833bec7495bb02f405202ef1f3b',
}
PRIOR = classic.version(False)[1]


def version(cumulative):
    base, checksum, count = (raid.BASE, raid.PREVIOUS, 36) if cumulative else (PRIOR, R17A, 6)
    # A distinct server journal lets an existing R17b install update just
    # swds.dll and roll back without disturbing its signed game channel.
    return base, feedback.Release('20270101-R17b2', 2027010101, '2027.1.1.1',
                                  checksum, base.sequence, count, PINS)


def blob(name, pins):
    return PUBLIC + managed.blob(dict(path=name, sha256=pins[name]))


def inventory(args, public, base, release):
    first, r16 = classic.base_files(args.baseline, raid.PREVIOUS, raid.BASE, 1813)
    middle, r17 = classic.base_files(args.previous, classic.R17, raid.RELEASE, 1826)
    doc, last = classic.base_files(args.manifest, R17A, PRIOR, 1827)
    check(first['bundleId'] == middle['bundleId'] == doc['bundleId'] and
          args.installed.resolve() == args.installed and args.installed.is_relative_to(ROOT/'build') and
          last[MANIFEST]['sha256'] == classic.GAME and last[HOST]['sha256'] == PINS[HOST],
          'Expected an isolated installed R17a server')
    check(all(table[ENGINE]['sha256'] == PREVIOUS_ENGINE for table in (r16, r17, last)),
          'Unexpected server engine baseline')
    for name, row in last.items():
        managed.checked(args.installed/name, row)
    for name, file in ((ENGINE, args.engine), (MP, args.mp), (managed.UI, args.client),
                       (feedback.MODULE, args.module), (feedback.ADMIN, args.admin), (MANIFEST, args.signed)):
        check(file.resolve() == file and file.is_relative_to(ROOT/'build') and
              digest(file) == (GAME if name == MANIFEST else PINS[name]), 'Unexpected R17b component: ' + name)
        if name.endswith('.dll'):
            managed.image(file)
    link = blob(managed.LINK, PINS)
    old, channel, _ = managed.compose((args.installed/MANIFEST).parent, public, args.client,
                                       args.installed/link, release.version, release.sequence)
    check(old['sequence'] == PRIOR.sequence and old['bundleId'] == doc['bundleId'] and
          [len(channel[k]) for k in ('files', 'resources', 'plugins')] == [21, 266, 12] and
          {row['path'] for row in channel['files'] if row not in old['files']} == {managed.UI} and
          managed.verify(args.signed.read_bytes(), public) == channel, 'Unexpected signed game channel')

    # Retain old content-addressed files on disk for rollback. A server
    # skipping R17 or R17a need not download either superseded client.
    retired = blob(managed.UI, classic.PINS)
    ui = blob(managed.UI, PINS)
    check(retired not in r16 and retired not in r17 and last[retired]['sha256'] == classic.PINS[managed.UI]
          and ui not in last and r16.keys() <= last.keys(), 'Invalid client history')
    changes = {ENGINE: args.engine, MP: args.mp, feedback.MODULE: args.module,
               feedback.ADMIN: args.admin, MANIFEST: args.signed, ui: args.client}
    media = set()
    if args.cumulative:
        roots = tuple(GAME_DIR + p for p in ('models/', 'resource/', 'sound/', 'sprites/'))
        for name, row in last.items():
            if name in changes or name == retired or r16.get(name, {}).get('sha256') == row['sha256']:
                continue
            if name not in (HOST, link):
                check(name.startswith(roots) and r17[name]['sha256'] == row['sha256'], 'Unexpected media change')
                media.add(name)
            changes[name] = args.installed/name
        check(len(media) == 28 and {HOST, link} <= changes.keys(), 'Incomplete cumulative update')

    expected = {n: row['sha256'] for n, row in last.items() if n != retired}
    expected.update({name: PINS[name] for name in (ENGINE, MP, feedback.MODULE, feedback.ADMIN)})
    expected.update({MANIFEST: GAME, ui: PINS[managed.UI]})
    origins = (r16, r17, last) if args.cumulative else (last,)
    rows, sources = [], {}
    for name, file in sorted(changes.items()):
        checksum = expected[name]
        check(digest(file) == checksum, 'Component changed during assembly')
        before = {table[name]['sha256'] for table in origins if name in table}
        rows.append(dict(path=name, bytes=file.stat().st_size, sha256=checksum, priorSha256=sorted(before - {checksum})))
        sources[checksum] = file
    original = r16 if args.cumulative else last
    required = [dict(row, baselineRelease=base.name) for name, row in sorted(original.items())
                if name not in changes and name != retired]
    target = {row['path']: row for row in rows + required}
    check(len(rows) == release.game_files and len({n.casefold() for n in target}) == len(rows) + len(required) == 1827
          and {n: r['sha256'] for n, r in target.items()} == expected, 'Incomplete R17b inventory')
    for row in channel['files']:
        entry = target[PUBLIC + managed.blob(row)]
        check((entry['sha256'], entry['bytes']) == (row['sha256'], row['bytes']), 'Invalid signed game file')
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
        writer.writerow(['游戏相对路径', '服根来源', '字节', EDITION + ' SHA-256'])
        for row in doc['files']:
            name = row['path']
            if name in media:
                writer.writerow([name.removeprefix(GAME_DIR), name, row['bytes'], row['sha256']])
        put(build/f'FastDL-{base.label}-to-{EDITION}.csv', table.getvalue().encode('utf-8-sig'))
    # The inherited installer also pins the engine independently of the
    # payload inventory. Match that exact pin, keeping prior-file checks.
    script = files['Update-Server.ps1'].decode('utf-8-sig')
    script = feedback.once(script, f"'{ENGINE}'='{PREVIOUS_ENGINE}'", f"'{ENGINE}'='{PINS[ENGINE]}'")
    files['Update-Server.ps1'] = script.encode('utf-8-sig')
    return admission.seal_payload(args, files, build, doc, sources, [row['path'] for row in doc['files']],
                                  base, release, PINS[managed.UI], room_protocol=3, fastdl=len(media),
                                  extra_tools=[Path(__file__), Path(classic.__file__), Path(raid.__file__)])


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ('server', 'setup', 'manifest', 'baseline', 'previous', 'installed', 'mp', 'module',
                   'engine', 'admin', 'client', 'signed', 'output'):
        parser.add_argument('--'+option, type=lambda p: Path(p).absolute(), required=True)
    parser.add_argument('--cumulative', action='store_true', help='Include all changes since R16d')
    options = parser.parse_args()
    options.source = SOURCE
    options.delta = True
    oneclick.create(options.server, options.setup, options.output, upgrade=lambda files, build: seal(options, files, build))
