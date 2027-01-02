# SPDX-License-Identifier: GPL-3.0-or-later
"""Prepare a private, offline Win32 resource for the room UI before FastDL is mounted."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

from lobby_artwork import SOURCES, render

ROOT = Path(__file__).resolve().parents[2]
CATALOG = 'models/csol/mapvote_v5.json'
# Pin the complete existing vote artwork, including the associations between
# ticket, thumbnail and variant. The game binary never reads a server path here.
VOTE_DIGEST = '18523c65c07e6328b7077cfd87877f3688b42e64c97ab6d36072ca02cb2e018f'


def local(path, *allowed):
    path = Path(os.path.abspath(path))
    if path.resolve() != path or not any(path.is_relative_to(ROOT / base) for base in allowed):
        raise ValueError(f'Expected a local project path in {allowed}')
    return path


def digest(path):
    with path.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def vote_files(root):
    root = local(root, 'sandbox', 'build')
    catalog = local(root / CATALOG, 'sandbox', 'build')
    if digest(catalog) != 'b8099bb14a804eeea5a100c14b768fbace30333fbd9bd6a769ad756642bd1fb2':
        raise ValueError('Expected the v5 map vote descriptor')
    doc = json.loads(catalog.read_bytes())
    files = {CATALOG: catalog, doc['fontResource']: root / doc['fontResource']}

    def textures(v):
        if isinstance(v, list):
            for child in v:
                textures(child)
        elif isinstance(v, dict):
            if 'path' in v:
                files[v['path']] = root / v['path']
            else:
                for child in v.values():
                    textures(child)
    textures(doc)
    hashes = {key: digest(local(f, 'sandbox', 'build')) for key, f in files.items()}
    encoded = json.dumps(hashes, sort_keys=True, separators=(',', ':')).encode()
    if hashlib.sha256(encoded).hexdigest() != VOTE_DIGEST:
        raise ValueError('Vote images or font do not match the verified catalog')
    # IDs 2200+ follow map_vote::Resources(), sorted and deduplicated by path.
    tgas = sorted(k for k in files if k.endswith('.tga'))
    if len(tgas) != 76 or len(doc['maps']) != 30:
        raise ValueError('Incomplete room presentation')
    result = {2100: catalog, 2103: files[doc['fontResource']]}
    result.update({2200 + i: files[name] for i, name in enumerate(tgas)})
    return result


def artwork(folder, dest):
    for name, expected in SOURCES.items():
        if digest(local(folder / name, 'build', 'sandbox')) != expected:
            raise ValueError('Launcher artwork mismatch: ' + name)
    return render(folder, dest)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root', type=Path, required=True, help='Verified v5 map-vote resource root')
    parser.add_argument('--art', type=Path, default=ROOT / 'build/client-launcher-edition')
    parser.add_argument('--output', type=Path, default=ROOT / 'sandbox/room-lobby')
    parser.add_argument('--rc', default='rc.exe')
    args = parser.parse_args()
    rc = shutil.which(args.rc)
    if not rc:
        raise FileNotFoundError('Use the Windows SDK rc.exe')
    files = vote_files(args.root)
    dest = local(args.output, 'sandbox', 'build')
    if dest.exists():
        raise FileExistsError('Use a fresh output directory')
    dest.mkdir(parents=True)
    files.update(artwork(args.art, dest))
    with tempfile.TemporaryDirectory(dir=dest) as tmp:
        src = Path(tmp) / 'rooms.rc'
        body = ['#pragma code_page(65001)', 'LANGUAGE 0, 0']
        for key, f in sorted(files.items()):
            body.append(f'{key} RCDATA "{f.as_posix()}"')
        src.write_text('\n'.join(body) + '\n', encoding='utf8')
        target = dest / 'lobby.res'
        before = {key: digest(f) for key, f in files.items()}
        subprocess.run([rc, '/nologo', '/fo', str(target), str(src)], cwd=dest,
                       creationflags=subprocess.CREATE_NO_WINDOW, check=True)
        if before != {key: digest(f) for key, f in files.items()} or not target.stat().st_size:
            raise ValueError('Inputs changed while compiling the room resource')
    result = dict(entries=before, sha256=digest(target), bytes=target.stat().st_size)
    (dest / 'receipt.json').write_text(json.dumps(result, indent=2) + '\n', encoding='utf8')
    print(f'Room artwork: {len(files)} private resources, {result["bytes"]} bytes, {result["sha256"]}')


if __name__ == '__main__':
    main()
