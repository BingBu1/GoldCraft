"""Build the cumulative R14a one-click update from the immutable R14 archive.

Inputs are local validated products. The signing step runs separately. No
server settings, private ledger, user records or client cache are inputs.
"""
from pathlib import Path
import argparse
import csv
import io
import json
import re

import managed
import oneclick
from package import MP, MANIFEST, ROOT, cabinet, digest, folder, once, put, system, utf

RELEASE = '20261225-R14a'
SEQUENCE = 2026122503
RESOURCES = '386631c5db05cd33e5a3155de3730350d40d01f83333564c7f97d25606f65fe3'
SHOP = {'gfx/csol/buy/w692.tga', *(f'models/csol/buymenu_v{n}.json' for n in (28, 29, 30))}


def read(path):
    return json.loads(path.read_bytes())


def check(condition, message):
    if not condition:
        raise ValueError(message)


def product(receipt, name):
    info = read(receipt)
    path = Path(info['artifact']['path'])
    check(info['success'] and info['inputsUnchanged'] and info['sourceCopies'] == 0
          and path.name == name and path.resolve() == path and path.is_relative_to(ROOT/'build')
          and info['artifact']['sha256'] == digest(path), 'Build identity mismatch')
    if name == 'mp.dll':
        check(info['postgresEnabled'], 'PostgreSQL support is required')
    managed.image(path)
    return path


def resources(weapon, buy):
    table = {}
    for directory, shop in ((weapon, False), (buy, True)):
        check(directory.resolve() == directory and directory.is_relative_to(ROOT/'build'), 'Expected local product')
        doc = read(directory.with_name(directory.name + '.manifest.json'))
        if not shop:
            check(doc['weapon'] == 692 and len(doc['files']) == 73, 'Expected the complete weapon set')
        for row in doc['files']:
            name = row['path']
            if shop and name not in SHOP:
                continue
            path = directory / name
            check(path.is_relative_to(directory) and path.resolve() == path and name not in table,
                  'Unexpected resource location')
            table[name] = managed.checked(path, row)
    inventory = sorted((name, digest(path)) for name, path in table.items())
    check(len(table) == 77 and managed.sha(json.dumps(inventory, separators=(',', ':')).encode()) == RESOURCES,
          'Resource set differs from the accepted map download')
    return {'cs/cstrike/' + name: path for name, path in table.items()}


def verify_client(args, original, previous, ui):
    public = managed.public_key(original['release-public-key.xml'])
    old = managed.verify(managed.checked(args.contents / (previous['sha256'] + '.bin'), previous).read_bytes(), public)
    new = managed.verify(args.signed.read_bytes(), public)
    check(old['sequence'] == SEQUENCE-1 and new['sequence'] == SEQUENCE and new['version'] == '2026.12.25.3',
          'Unexpected sequence')
    check({k: v for k, v in old.items() if k not in ('version', 'sequence', 'files')} ==
          {k: v for k, v in new.items() if k not in ('version', 'sequence', 'files')}, 'Publication changed')
    libs = {managed.LINK: args.link, managed.UI: ui}
    check(read(args.link.parent/'receipt.json')['products'][args.link.name] == digest(args.link),
          'Room library build mismatch')
    previous_files = {r['path']: r for r in old['files']}
    for key, path in libs.items():
        replacement = dict(path=key, **managed.image(path))
        check(replacement != previous_files[key], 'Both client libraries must change')
        previous_files[key] = replacement
    check(len(new['files']) == 21 and sorted(new['files'], key=lambda r: r['path']) ==
          [previous_files[k] for k in sorted(previous_files)], 'Unexpected client changes')
    return new, {'cs/launcher-public/' + managed.blob(previous_files[k]): path for k, path in libs.items()}


def fastdl(build, old_csv, files, media):
    rows = list(csv.reader(io.StringIO(old_csv.decode('utf-8-sig'))))
    check(len(rows) == 254, 'Missing source FastDL rows')
    rows[0][-1] = 'R14a SHA-256'
    extra = []
    for path in sorted(media):
        row = files[path]
        extra.append([path[len('cs/cstrike/'):], path, str(row['bytes']), row['sha256']])
    for prefix, lines in [('R12', rows[1:] + extra), ('R14', extra)]:
        out = io.StringIO(newline='')
        check(len({row[1].casefold() for row in lines}) == len(lines), 'Duplicate FastDL paths')
        for relative, path, size, sha in lines:
            check('cs/cstrike/' + relative == path and not path.lower().endswith(('.dll', '.exe', '.amxx'))
                  and str(files[path]['bytes']) == size and files[path]['sha256'] == sha, 'FastDL mismatch')
        csv.writer(out, lineterminator='\r\n').writerows([rows[0], *lines])
        put(build / ('FastDL-' + prefix + '-to-R14a.csv'), out.getvalue().encode('utf-8-sig'))


def seal(args, files, build):
    tools = {str(path.relative_to(ROOT)): digest(path) for path in
             (Path(__file__), Path(managed.__file__), ROOT / 'tools/client-launcher/managed_release.py',
              Path(oneclick.__file__), ROOT / 'tools/rooms/package.py')}
    check(re.fullmatch('[0-9a-f]{40}', args.source), 'Use the reviewed source revision')
    doc = json.loads(files['update-manifest.json'])
    rows = {r['path']: r for r in doc['files']}
    required = {r['path']: r for r in doc['requiredBaseline']}
    check(doc['release'] == '20261225-R14' and doc['managedSequence'] == SEQUENCE-1 and
          len(rows) == 604 and len(required) == 810, 'Wrong cumulative base')
    server, ui = product(args.server_receipt, 'mp.dll'), product(args.client_receipt, 'CSOLSupport.dll')
    client, blobs = verify_client(args, files, rows[MANIFEST], ui)
    check(client['bundleId'] == doc['bundleId'], 'Wrong launcher channel')
    old_mp = rows[MP]['sha256']
    media = resources(args.weapon, args.buy)
    for name in set(required).intersection(media):
        managed.checked(media.pop(name), required[name])
    check(len(media) == 72 and not (rows.keys() & media.keys()), 'Unexpected resource collision')
    changes = {MP: server, MANIFEST: args.signed, **blobs, **media}
    sources = {}
    for name, row in rows.items():
        src = managed.checked(args.contents / (row['sha256'] + '.bin'), row)
        if name not in changes:
            sources[row['sha256']] = src
    for name, path in changes.items():
        old = rows.get(name)
        prior = sorted(set(old['priorSha256'] + [old['sha256']])) if old else []
        sha = digest(path)
        check(sha not in prior and name not in required, 'Wrong replacement')
        rows[name] = dict(path=name, bytes=path.stat().st_size, sha256=sha, priorSha256=prior)
        sources[sha] = path
    check(len(rows) == 678 and len({p.casefold() for p in (*rows, *required)}) == 1488,
          'Unexpected file count or path collision')
    all_rows = {**required, **rows}
    for row in client['files']:
        item = all_rows['cs/launcher-public/' + managed.blob(row)]
        check((item['bytes'], item['sha256']) == (row['bytes'], row['sha256']), 'Missing signed component')
    doc.update(release=RELEASE, serverBaseRevision=doc['sourceRevision'], sourceRevision=args.source,
               managedSequence=SEQUENCE, files=[rows[p] for p in sorted(rows)])
    fastdl(build, files['FastDL-R12-to-R14.csv'], rows, media)
    print('Packing', len(rows), 'paths and', len(sources), 'distinct files', flush=True)
    work = folder(build / 'payload')
    cab = cabinet(work, rows, sources)
    out = folder(work / 'verify')
    system('expand.exe', [work/'cab/data.cab', '-F:*', out], work)
    check({p.name for p in out.iterdir()} == {h+'.bin' for h in sources}, 'CAB file list mismatch')
    for h, p in sources.items():
        check(digest(out / (h+'.bin')) == h == digest(p), 'CAB round trip failed')
    new_doc = (json.dumps(doc, ensure_ascii=False, indent=2)+'\n').encode()
    src = files['Update-Server.ps1'].decode('utf-8-sig').replace('\r\n', '\n')
    src = once(src, '20261225-R14', RELEASE, 2)
    src = once(src, managed.sha(files['update-manifest.json']), managed.sha(new_doc))
    src = once(src, managed.sha(files['data.cab']), managed.sha(cab))
    src = once(src, old_mp, rows[MP]['sha256'])
    payload = {'data.cab': cab, 'update-manifest.json': new_doc, 'Update-Server.ps1': utf(src)}
    files.update(payload)
    sealed = dict(verified=True, release=RELEASE, previous=oneclick.SERVER, source=args.source,
                  sequence=client['sequence'], files=len(rows), unique=len(sources), baseline=len(required),
                  fastdl=len(media), ui=digest(ui), link=digest(args.link), server=digest(server),
                  sealed={name: managed.sha(data) for name, data in payload.items()},
                  changes=sorted(changes), tools=tools)
    put(build/'sealed.json', (json.dumps(sealed, indent=2)+'\n').encode())
    return sealed


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for flag in ('server', 'contents', 'signed', 'server-receipt', 'client-receipt', 'link',
                 'weapon', 'buy', 'setup', 'output'):
        parser.add_argument('--'+flag, type=lambda x: Path(x).absolute(), required=True)
    parser.add_argument('--source', required=True)
    args = parser.parse_args()
    for path in vars(args).values():
        if isinstance(path, Path):
            check(path.resolve() == path and path.is_relative_to(ROOT), 'Expected isolated workspace paths')
    oneclick.create(args.server, args.setup, args.output, upgrade=lambda files, build: seal(args, files, build))


if __name__ == '__main__':
    main()
