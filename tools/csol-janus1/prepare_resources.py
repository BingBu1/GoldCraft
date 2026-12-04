#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the combined JANUS-1 and railgun resource manifest from the original assets."""
import argparse
import hashlib
import json
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MODELS = ('models/v_janus1.mdl', 'models/p_janus1.mdl', 'models/w_janus1.mdl', 'models/shell_svdex.mdl')
ORIGINALS = (
    'sound/weapons/janus1-1.wav', 'sound/weapons/janus1-2.wav', 'sound/weapons/janus1_exp.wav',
    'sound/weapons/dryfire_pistol.wav', 'events/janus1.sc', 'sprites/smoke.spr',
    'sprites/fexplo.spr', 'sprites/eexplo.spr', 'sprites/scope_vip_grenade.spr',
)
STOCK_PATHS = {'sprites/640hud7.spr', 'sprites/640hud12.spr', 'sprites/muzzleflash2.spr'}
FLASH = 'sprites/csol/janus1/muzzleflash2.spr'


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('common', 'build', 'rail-plan'):
        parser.add_argument('--' + name, type=Path, required=True)
    parser.add_argument('--hud', type=Path, help='JANUS HUD output containing manifest.json and cstrike')
    parser.add_argument('--scanner', type=Path, help='Compiled csol_resources executable')
    args = parser.parse_args()
    out, common = args.build.resolve(), args.common.resolve(strict=True)
    if not out.is_relative_to(ROOT / 'build') or out == ROOT / 'build':
        raise ValueError('Require an owned build directory')
    hud = args.hud or out / 'hud-assets'
    scanner = (args.scanner or out / 'resource-scanner/csol_resources.exe').resolve(strict=True)
    rail = json.loads(args.rail_plan.read_bytes())
    catalog = json.loads((hud / 'manifest.json').read_bytes())
    if rail.get('success') is not True or catalog.get('success') is not True:
        raise ValueError('A resource manifest is incomplete')
    files = {}

    def add(name, source, consumer, expected=None):
        name = Path(name).as_posix()
        if Path(name).anchor or '..' in Path(name).parts or name.casefold() in STOCK_PATHS:
            raise ValueError('Invalid or shared stock destination: ' + name)
        source = source.resolve(strict=True)
        sha = digest(source)
        if expected is not None and sha != expected:
            raise ValueError('Input changed: ' + str(source))
        if name in files:
            if sha != files[name]['sha256']:
                raise ValueError('Conflicting input: ' + name)
            files[name]['consumers'].append(consumer)
        else:
            files[name] = dict(path=name, source=str(source), bytes=source.stat().st_size, sha256=sha,
                               consumers=[consumer])

    catalog_name = 'models/csol/hud_v7.json'
    prior, = (r for r in rail['files'] if r['path'] == catalog_name)
    if catalog['inputs'].get(str(Path(prior['source']).resolve())) != prior['sha256']:
        raise ValueError('JANUS catalog must extend this exact railgun catalog')
    for row in rail['files']:
        if row['path'] != catalog_name:
            add(row['path'], Path(row['source']), 'railgun', row['sha256'])
    for path, sha in catalog['inputs'].items():
        if digest(Path(path)) != sha:
            raise ValueError('HUD input changed: ' + path)
    scan = subprocess.run([str(scanner), str(common), '--json', *MODELS], capture_output=True, check=True)
    deps = json.loads(scan.stdout)
    if not any(row['path'] == FLASH and row['source'] == 'sprites/muzzleflash2.spr' for row in deps):
        raise ValueError('Resource scanner does not resolve the JANUS viewmodel flash')
    for row in deps:
        add(row['path'], common / row['source'], 'JANUS model')
    for name in ORIGINALS:
        add(name, common / name, 'JANUS event or projectile')
    for row in catalog['files']:
        add(row['path'], hud / 'cstrike' / row['path'], 'combined HUD', row['sha256'])
    rows = [files[key] for key in sorted(files)]
    result = dict(success=True, count=len(rows), bytes=sum(r['bytes'] for r in rows), files=rows,
                  scannerSHA256=digest(scanner), toolSHA256=digest(Path(__file__)), deployed=False, liveGameplay=False)
    (out / 'model-dependencies.json').write_bytes(scan.stdout)
    tmp = out / 'resource-plan.json.tmp'
    tmp.write_text(json.dumps(result, ensure_ascii=False, indent=2) + '\n', encoding='utf8')
    tmp.replace(out / 'resource-plan.json')
    print(json.dumps({k: result[k] for k in ('success', 'count', 'bytes')}))


if __name__ == '__main__':
    main()
