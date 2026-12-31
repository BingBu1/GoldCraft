#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the shared cumulative and single-hop R16d to R17 room update."""
import argparse
import csv
import io
from pathlib import Path

import admission_update as admission
import feedback_update as feedback
import managed
import oneclick
import spawn_update as previous
from nine_maps_update import GAME_DIR, PUBLIC
from package import MANIFEST, MP, ROOT, digest, put
from soul_update import check, read

BASE = previous.RELEASE
PREVIOUS = 'fdea68656ff03872dbaa6af6145a7127810737633ab04e6e6888c386c9eaf182'
SOURCE = '92018b44efb921a7cc4582580ab4548108a144a5'
GAME = '4ab72eb28b1adb567cdb159ddec4c97ccf9a0bf8e0b8843ef4ffbeb8dd98f5ad'
ENCHANT = 'e964284d0865db87a500047d11837f24e19a11e3ad766a4aa624277389402679'
RAID = '9a22e4cef96e92ea9b6553ef3b30f7f1f81ed0effd8753116dab1f5a2fe3268e'
RELEASE = feedback.Release('20261231-R17', 2026123101, '2026.12.31.1', PREVIOUS, BASE.sequence, 32, {
    **BASE.accepted,
    MP: '9fdd531e558a1ba47c59dcae771b8cdf0380acce9d9502bb2dc54c812b43e69a',
    feedback.ADMIN: 'e24937d781bbaa93e5953ec20440bd1a6e3db939a334672e861ccbcb4bc3a75f',
    managed.UI: 'a8507ab57a4a2b62282ff64293a7b6d9c79d22ac34140177055195b4f6819ed7',
})


def media_changes(args, installed):
    checksum, bank, sources = feedback.enchant_media(args.media, sample_count=30)
    check(checksum == ENCHANT, 'Unexpected enchantment bank')
    changes = {key: sources[key] for key, row in bank.items()
               if installed.get(key, {}).get('sha256') != row['sha256']}
    check(len(changes) == 17 and all(k.endswith('.wav') for k in changes), 'Unexpected sound changes')

    check(args.raid.resolve() == args.raid and args.raid.is_relative_to(ROOT/'build') and
          digest(args.raid) == RAID, 'Expected the reviewed Blender export')
    scene = read(args.raid)
    check(scene['verified'] and len(scene['items']) == 6 and len(scene['hud']['files']) == 5 and
          scene['hud']['baseline'] == installed[GAME_DIR+'models/csol/hud_v8.json']['sha256'],
          'Raid HUD must be merged against R16d')
    for item in scene['items'] + scene['hud']['files']:
        key = GAME_DIR + item['file']
        changes[key] = managed.checked(args.raid.parent/item['file'], dict(item, path=key))
    check(len(changes) == 28, 'Incomplete FastDL inventory')
    return changes


def inventory(args, public):
    check(args.manifest.resolve() == args.manifest and digest(args.manifest) == PREVIOUS,
          'Use the full R16d manifest')
    doc = read(args.manifest)
    # Both R16c and R16d used the same signed client. Verify the entire
    # installed inventory, including server-only updates and prerequisites.
    installed = {row['path']: row for row in doc['files'] + doc['requiredBaseline']}
    check(doc['release'] == BASE.name and doc['managedSequence'] == BASE.sequence and
          doc['launcherPolicy'] == 'preserve' and len(installed) == 1813 and
          args.installed.resolve() == args.installed and args.installed.is_relative_to(ROOT),
          'Expected a local R16d installation')
    for key, row in installed.items():
        managed.checked(args.installed/key, row)

    for file, expected in [(args.mp, RELEASE.accepted[MP]), (args.admin, RELEASE.accepted[feedback.ADMIN]),
                           (args.client, RELEASE.accepted[managed.UI]), (args.signed, GAME)]:
        check(file.resolve() == file and file.is_relative_to(ROOT/'build') and digest(file) == expected,
              'Unexpected R17 input: ' + file.name)
    channel = admission.replace_plugin((args.installed/MANIFEST).parent, public, args.client, BASE, RELEASE,
                                       previous.GAME, managed.UI, BASE.accepted[managed.UI])
    check(managed.verify(args.signed.read_bytes(), public) == channel and channel['bundleId'] == doc['bundleId'],
          'Signed game channel does not match the verified client')

    ui = PUBLIC + managed.blob(dict(path=managed.UI, sha256=RELEASE.accepted[managed.UI]))
    media = media_changes(args, installed)
    changes = {MP: args.mp, feedback.ADMIN: args.admin, ui: args.client, MANIFEST: args.signed, **media}
    rows, sources = [], {}
    for key, file in sorted(changes.items()):
        checksum = digest(file)
        prior = [installed[key]['sha256']] if key in installed else []
        check(checksum not in prior, 'Unchanged replacement: ' + key)
        rows.append(dict(path=key, bytes=file.stat().st_size, sha256=checksum, priorSha256=prior))
        sources[checksum] = file

    # The previous client blob stays available for rollback. Only the signed
    # manifest switches the active version after all its components exist.
    required = [dict(row, baselineRelease=BASE.name) for key, row in sorted(installed.items()) if key not in changes]
    target = {row['path']: row for row in rows + required}
    check(len(rows) == RELEASE.game_files and len(required) == 1794 and
          len({key.casefold() for key in target}) == len(rows) + len(required), 'Wrong R17 installation inventory')
    for row in channel['files']:
        blob = target[PUBLIC + managed.blob(row)]
        check((blob['sha256'], blob['bytes']) == (row['sha256'], row['bytes']), 'Missing signed client file')
    doc.update(release=RELEASE.name, deltaBase=BASE.name, serverBaseRevision=doc['sourceRevision'],
               sourceRevision=SOURCE, managedSequence=RELEASE.sequence, files=rows, requiredBaseline=required)
    return doc, sources, media


def seal(args, files, build):
    doc, sources, media = inventory(args, managed.public_key(files['release-public-key.xml']))
    table = io.StringIO(newline='')
    writer = csv.writer(table, lineterminator='\r\n')
    writer.writerow(['游戏相对路径', '服根来源', '字节', RELEASE.label+' SHA-256'])
    for row in doc['files']:
        key = row['path']
        if key in media:
            writer.writerow([key.removeprefix(GAME_DIR), key, row['bytes'], row['sha256']])
    put(build/f'FastDL-{BASE.label}-to-{RELEASE.label}.csv', table.getvalue().encode('utf-8-sig'))
    return admission.seal_payload(args, files, build, doc, sources, [row['path'] for row in doc['files']],
                                  BASE, RELEASE, RELEASE.accepted[managed.UI], room_protocol=3, fastdl=len(media),
                                  extra_tools=[Path(__file__), Path(previous.__file__)])


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ('server', 'setup', 'manifest', 'installed', 'mp', 'admin', 'client', 'signed', 'media', 'raid', 'output'):
        parser.add_argument('--'+option, type=lambda p: Path(p).absolute(), required=True)
    options = parser.parse_args()
    options.source = SOURCE
    options.delta = True
    oneclick.create(options.server, options.setup, options.output,
                    upgrade=lambda files, build: seal(options, files, build))
