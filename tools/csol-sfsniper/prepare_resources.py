#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Seal the original and generated railgun resource closure without deployment."""
import argparse, hashlib, json
from pathlib import Path
ROOT = Path(__file__).resolve().parents[2]

def digest(path):
    with Path(path).open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()

def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--common', type=Path, required=True)
    ap.add_argument('--build', type=Path, required=True)
    args = ap.parse_args()
    build = args.build.resolve()
    if not build.is_relative_to(ROOT/'build') or build == ROOT/'build':
        raise ValueError('Require an owned build directory')
    common = args.common.resolve()
    dependencies = json.loads((build/'resources/dependencies.json').read_bytes())
    scope = json.loads((build/'scope-assets/manifest.json').read_bytes())
    hud = json.loads((build/'hud-assets/manifest.json').read_bytes())
    files = {}
    def add(relative, source, consumer, expected=None):
        relative = str(relative).replace('\\', '/')
        if Path(relative).is_absolute() or '..' in Path(relative).parts:
            raise ValueError('Invalid resource path: '+relative)
        source = source.resolve(strict=True)
        value = digest(source)
        if expected is not None and value != expected:
            raise ValueError('Changed prepared resource: '+str(source))
        if relative in files:
            if files[relative]['sha256'] != value:
                raise ValueError('Conflicting resource: '+relative)
            files[relative]['consumers'].append(consumer)
        else:
            files[relative] = dict(path=relative, source=str(source), bytes=source.stat().st_size,
                                   sha256=value, consumers=[consumer])
    for row in dependencies:
        add(row['path'], common/row['source'], 'production model dependency scanner')
    for relative, consumer in {
        'sound/weapons/sfsniper-1.wav': 'original event 025AE120',
        'sound/weapons/sfsniper_insight1.wav': 'MP1119A260 acquisition',
        'sound/weapons/sfsniper_zoom.wav': 'MP1119A070 zoom',
        'sound/weapons/dryfire_rifle.wav': 'host rifle empty sound',
        'events/sfsniper.sc': 'original event registration',
        'sprites/laserbeam.spr': 'client original event beam',
        'sprites/sfscope.bik': 'original scope source and generic precache',
    }.items():
        add(relative, common/relative, consumer,
            scope['sourceSHA256'] if relative == 'sprites/sfscope.bik' else None)
    add(scope['path'], build/'scope-assets'/scope['path'], 'cold decoded scope atlas', scope['sha256'])
    for row in scope['originalResources']:
        add(row['path'], build/'scope-assets'/row['path'], 'original scope texture consumer', row['sha256'])
    for row in hud['files']:
        add(row['path'], build/'hud-assets/cstrike'/row['path'], 'modern HUD and original sprite descriptor', row['sha256'])
    # This alias is deliberate: the host 1.6 atlas has different pixels.
    if 'sprites/640hud2.spr' in files or 'sprites/csol/640hud2.spr' not in files:
        raise ValueError('The stock ammo atlas must remain untouched')
    for path, expected in hud['inputs'].items():
        if digest(path) != expected:
            raise ValueError('HUD preparation input changed: '+path)
    scanner = build/'resources/csol_resources.exe'
    scanner_receipt = json.loads((build/'resources/receipt.json').read_bytes())
    if digest(scanner) != scanner_receipt['executableSHA256'] or not scanner_receipt['success']:
        raise ValueError('Model scanner receipt does not match')
    rows = [files[name] for name in sorted(files)]
    output = build/'resource-plan.json'
    output.write_text(json.dumps(dict(success=True, files=rows, count=len(rows),
        bytes=sum(row['bytes'] for row in rows), modelDependencies=len(dependencies),
        stockAtlasWritten=False, deployed=False, liveGameplay=False,
        toolSHA256=digest(__file__), scannerSHA256=digest(scanner)), indent=2)+'\n', 'utf8')
    print(json.dumps(dict(success=True, count=len(rows), bytes=sum(row['bytes'] for row in rows),
                         output=str(output), deployed=False)))
if __name__ == '__main__':
    main()
