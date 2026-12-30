#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Seal game-only R16 releases against the signed R15a cumulative inventory."""
import argparse
import csv
import io
import json
from pathlib import Path
import re

import admission_update as previous
import feedback_update as package
import managed
import oneclick
from package import MANIFEST, MP, ROOT, digest, put
from soul_update import check, product, read

BASE = previous.RELEASE
PREVIOUS = '6668dc0b01e81044159e650fcd2bacd72a9c0e6e1118966b03c9735d40e54569'
GAME = '9b0ad8e6d7942ed50f9297a07401f4465df324a776ba756dd1ca999c2e92bb94'
OLD_SERVER = '48786b6f945da7a78a0e1d4c5d1dfa7348f131bffdab9fb67e2975e7d1506eb2'
RESOURCE_CLIENT = '26d150d9e63f897de55c9bf21a7a47431a8ce7c170141b360fdf87f7455d1796'
MEDIA = 'fd46a15816aa10e1ff8de8dd52257f2d2593047da216d39b1d20dbcc2f74433f'
RELEASE = package.Release('20261230-R16', 2026123001, '2026.12.30.1', PREVIOUS, BASE.sequence, 841,
                          {k: v for k, v in BASE.accepted.items() if k != managed.UI})
FASTDL = {'R12': 395, 'R14': 142, 'R14a': 70, 'R14d': 69, 'R14f': 65}


def compose(publication, public, client):
    channel = previous.replace_plugin(publication, public, client, BASE, RELEASE, GAME,
                                      managed.UI, BASE.accepted[managed.UI])
    core, = [row for row in channel['files'] if row['path'] == previous.CLIENT]
    check(core['sha256'] == RESOURCE_CLIENT, 'R15a map verification plug-in changed')
    return channel


def resources(args, original):
    """Check both producer manifests, including the resources inherited from R15a."""
    media = {}
    seen = set()
    for root, report, expected in ((args.arms, args.arms.with_suffix('.json'), 103),
                                   (args.menu, args.menu.with_suffix('.manifest.json'), 127)):
        check(root == root.resolve() and root.is_relative_to(ROOT/'build') and report.resolve() == report,
              'Use a staged workspace resource directory')
        doc = read(report)
        check(len(doc['files']) == expected, 'Incomplete resource build')
        for row in doc['files']:
            relative = row['path']
            path = root / relative
            check(re.fullmatch(r'[a-zA-Z0-9_/.\-#]+', relative) and '..' not in relative
                  and path.is_relative_to(root) and relative.casefold() not in seen, 'Invalid resource entry')
            seen.add(relative.casefold())
            managed.checked(path, row)
            name = 'cs/cstrike/' + relative
            if name in original:
                managed.checked(path, original[name])
            else:
                media[name] = path
    items = sorted((name.removeprefix('cs/cstrike/'), digest(path)) for name, path in media.items())
    check(len(media) == 29 and managed.sha(json.dumps(items, separators=(',', ':')).encode()) == MEDIA,
          'WaterGun, shared impact resources or shop revisions changed')
    return media


def inventory(args, public):
    check(args.manifest.resolve() == args.manifest and digest(args.manifest) == PREVIOUS, 'Expected R15a inventory')
    check(re.fullmatch(r'[0-9a-f]{40}', args.source), 'Provide a reviewed revision')
    doc = read(args.manifest)
    rows = {row['path']: row for row in doc['files']}
    required = {row['path']: row for row in doc['requiredBaseline']}
    check(doc['release'] == BASE.name and doc['managedSequence'] == BASE.sequence
          and len(rows) == len(doc['files']) == BASE.game_files and len(required) == 809
          and not rows.keys() & required.keys() and rows[MP]['sha256'] == OLD_SERVER
          and rows[MANIFEST]['sha256'] == GAME and doc['launcherPolicy'] == 'preserve'
          and 'deltaBase' not in doc and 'launcherSha256' not in doc, 'Expected complete R15a base')
    server = product(args.server_receipt, 'mp.dll')
    ui = product(args.client_receipt, 'CSOLSupport.dll')
    channel = compose(args.publication, public, ui)
    check(args.signed.resolve() == args.signed and managed.verify(args.signed.read_bytes(), public) == channel
          and channel['bundleId'] == doc['bundleId'], 'Signed game release mismatch')
    old_ui = BASE.accepted[managed.UI]
    retired = 'cs/launcher-public/' + managed.blob(dict(path=managed.UI, sha256=old_ui))
    active = 'cs/launcher-public/' + managed.blob(dict(path=managed.UI, sha256=digest(ui)))
    check(rows[retired]['sha256'] == old_ui and active not in rows and active not in required,
          'Unexpected prior UI identity')
    media = resources(args, {**rows, **required})
    changes = {MP: server, MANIFEST: args.signed, active: ui, **media}
    sources = {}
    if args.delta:
        doc['deltaBase'] = BASE.name
        doc['requiredBaseline'].extend(dict(row, baselineRelease=BASE.name)
                                       for name, row in rows.items() if name not in changes)
    else:
        # Leave the old blob on existing servers for rollback. Fresh servers only need the signed generation.
        rows.pop(retired)
        for name, row in rows.items():
            if name not in changes:
                sources[row['sha256']] = managed.checked(args.contents / name, row)
    for name, file in changes.items():
        prior = [rows[name]['sha256']] if name in rows else []
        if not args.delta and prior:
            prior = sorted(set(prior + rows[name]['priorSha256']))
        key = digest(file)
        check(name not in required and key not in prior, 'Invalid replacement')
        rows[name] = dict(path=name, sha256=key, bytes=file.stat().st_size, priorSha256=prior)
        sources[key] = file
    doc.update(release=RELEASE.name, serverBaseRevision=doc['sourceRevision'], sourceRevision=args.source,
               managedSequence=RELEASE.sequence, files=[rows[k] for k in sorted(changes if args.delta else rows)])
    installed = {row['path']: row for row in doc['files'] + doc['requiredBaseline']}
    check(len(doc['files']) == (32 if args.delta else RELEASE.game_files)
          and len(installed) == len(doc['files']) + len(doc['requiredBaseline']) == 1650 + int(args.delta)
          and all(not name.startswith('cs/launcher-public/parts/') and name != 'cs/launcher-public/app.json'
                  for name in installed), 'Unexpected release size, duplicate path or embedded launcher')
    for item in channel['files']:
        blob = installed['cs/launcher-public/' + managed.blob(item)]
        check((blob['sha256'], blob['bytes']) == (item['sha256'], item['bytes']), 'Missing signed game component')
    return doc, sources, sorted(changes), installed, media, digest(ui)


def fastdl(args, build, installed, media, *, version=RELEASE):
    def row(name):
        return [name.removeprefix('cs/cstrike/'), name, str(installed[name]['bytes']), installed[name]['sha256']]

    extra = [row(name) for name in sorted(media)]
    for base, count in {**({} if args.delta else FASTDL), 'R15a': 0}.items():
        table = []
        if count:
            path = args.fastdl / f'FastDL-{base}-to-R15.csv'
            check(path == path.resolve(), 'Unexpected FastDL source')
            table = list(csv.reader(io.StringIO(path.read_text('utf-8-sig'))))[1:]
        check(len(table) == count, 'Incomplete earlier FastDL inventory')
        table += extra
        check(len({r[1].casefold() for r in table}) == len(table), 'Duplicate download')
        for entry in table:
            name = entry[1]
            check(name.startswith('cs/cstrike/') and not name.endswith(('.dll', '.amxx', '.exe'))
                  and entry == row(name), 'Invalid download')
        out = io.StringIO(newline='')
        writer = csv.writer(out, lineterminator='\r\n')
        writer.writerow(['游戏相对路径', '服根来源', '字节', version.label + ' SHA-256'])
        writer.writerows(table)
        put(build/f'FastDL-{base}-to-{version.label}.csv', out.getvalue().encode('utf-8-sig'))


def seal(args, files, build):
    public = managed.public_key(files['release-public-key.xml'])
    doc, sources, changes, installed, media, ui = inventory(args, public)
    fastdl(args, build, installed, media)
    return previous.seal_payload(args, files, build, doc, sources, changes, BASE, RELEASE, ui,
                                 extra_tools=[Path(__file__)], fastdl=len(media))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ('server', 'setup', 'manifest', 'contents', 'publication', 'signed', 'arms', 'menu',
                   'client-receipt', 'server-receipt', 'fastdl', 'output'):
        parser.add_argument('--'+option, type=lambda p: Path(p).absolute(), required=True)
    parser.add_argument('--source', required=True)
    parser.add_argument('--delta', action='store_true')
    options = parser.parse_args()
    oneclick.create(options.server, options.setup, options.output, upgrade=lambda files, build: seal(options, files, build))
