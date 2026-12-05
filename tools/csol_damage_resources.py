"""Exact, hash-pinned original damage resources; no game content is embedded.

Stage into a new workspace directory or verify an existing game resource root.
Installers use the same contract instead of trusting a recursive directory walk.
"""
from pathlib import Path
import argparse
import hashlib
import json
import re
import shutil

from csol_table_codec import class_table_codec

ROOT = Path(__file__).resolve().parents[1]
CONTRACT = ROOT / 'resources/csol/damage-resources.json'


def safe(path):
    path = Path(path).absolute()
    if any(p.is_symlink() or p.is_junction() for p in (path, *path.parents)):
        raise ValueError('Resource path contains a link/junction: ' + str(path))
    return path


def contract():
    data = json.loads(CONTRACT.read_text('utf-8'))
    names = set()
    for row in data['files']:
        name = row['path']
        if (name in names or not name.startswith(('resource/FloatingDamage/', 'resource/font/')) or
                '\\' in name or ':' in name or any(p in ('', '.', '..') for p in name.split('/'))):
            raise ValueError('Invalid damage resource contract: ' + name)
        if row['bytes'] <= 0 or len(row['sha256']) != 64:
            raise ValueError('Invalid damage resource identity: ' + name)
        names.add(name)
    return data


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def verify(resource_root):
    resource_root = safe(resource_root)
    data = contract()
    failures = []
    for row in data['files']:
        path = safe(resource_root / row['path'])
        if not path.is_file():
            failures.append('missing ' + row['path'])
        elif path.stat().st_size != row['bytes'] or digest(path) != row['sha256']:
            failures.append('different ' + row['path'])
    if failures:
        raise ValueError('Incomplete CSOL damage resources (' + str(len(failures)) + '): ' + '; '.join(failures[:8]))
    return data


def prepare_downloads(resource_root, destination):
    """Build the FastDL catalog and AMXX precache list from the pinned originals."""
    data = verify(resource_root)
    destination = safe(destination)
    if not destination.is_relative_to(ROOT / 'build'):
        raise ValueError('Generate damage download metadata inside build')
    encoded = (resource_root / data['catalog']).read_bytes()
    decoded = class_table_codec(encoded, encrypt=False).rstrip(b'\0')
    # Original comments use another encoding. Keep quoted strings verbatim.
    uncommented = re.sub(rb'("(?:\\.|[^"\\])*")|//[^\r\n]*', lambda m: m[1] or b'', decoded)
    document = json.loads(uncommented)
    if len(document['FLOATING_DMG_STYLE']['STYLE_SET']) != data['skins']:
        raise ValueError('Catalog skin count differs from the resource contract')
    names = [Path(row['path']).name for row in data['files'] if row['path'].endswith('.tga')]
    if len(set(names)) != len(names) or not all(re.fullmatch(r'[A-Za-z0-9_]+\.tga', n) for n in names):
        raise ValueError('Invalid image in the damage download list')
    outputs = {
        'models/csol/damage_skins.json': json.dumps(document, separators=(',', ':')),
        'resource/FloatingDamage/downloads.lst': '\n'.join(names) + '\n',
    }
    for relative, body in outputs.items():
        path = safe(destination / relative)
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open('x', encoding='utf-8', newline='\n') as stream:
            stream.write(body)
    return data


def verify_rows(rows, prefix, required=True):
    """Validate actual package output, before archive publication."""
    indexed = {r['path'].casefold(): r for r in rows}
    if not required and not any((prefix + r['path']).casefold() in indexed for r in contract()['files']):
        return
    for expected in contract()['files']:
        row = indexed.get((prefix + expected['path']).casefold())
        if row is None or any(row.get(k) != expected[k] for k in ('bytes', 'sha256')):
            raise ValueError('Incomplete CSOL damage payload: ' + prefix + expected['path'])


def stage(source, destination):
    source, destination = safe(source), safe(destination)
    if (not destination.is_relative_to(ROOT / 'build') or destination.exists() or
            source.is_relative_to(destination) or destination.is_relative_to(source)):
        raise ValueError('Staging requires a new independent workspace build directory')
    data = verify(source)  # Validate every input before writing any output.
    destination.mkdir(parents=True)
    for row in data['files']:
        incoming, outgoing = safe(source / row['path']), safe(destination / row['path'])
        outgoing.parent.mkdir(parents=True, exist_ok=True)
        # The original common directory is external to this workspace, so copy;
        # never hard-link it to a game or a workspace stage.
        shutil.copy2(incoming, outgoing)
    verify(destination)
    (destination / 'damage-resource-receipt.json').write_text(json.dumps(data, indent=2) + '\n', 'utf-8')
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=('verify', 'stage', 'downloads'))
    parser.add_argument('resource_root', type=Path)
    parser.add_argument('--destination', type=Path)
    args = parser.parse_args()
    if args.action in ('stage', 'downloads'):
        if args.destination is None:
            parser.error(args.action + ' requires --destination')
        prepare = stage if args.action == 'stage' else prepare_downloads
        data = prepare(args.resource_root, args.destination)
    else:
        data = verify(args.resource_root)
    print(json.dumps(dict(verified=True, files=len(data['files']), skins=data['skins'],
                         knownMissing=data['knownMissing'])))


if __name__ == '__main__':
    main()
