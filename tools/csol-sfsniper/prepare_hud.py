#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Export the reviewed railgun HUD while preserving the current catalog."""
import argparse
import hashlib
import importlib.util
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools'))
spec = importlib.util.spec_from_file_location('csol_hud_export', ROOT / 'tools/Prepare-CSOLHud.py')
hud = importlib.util.module_from_spec(spec)
spec.loader.exec_module(hud)
PINNED = {
    'sprites/weapon_sfsniper.txt': 'cc1208b8d80c7fd3eb0235abdcb07ed2b6d2de567b319df7495c86eca4d80473',
    'sprites/640hud81.spr': '65355ced623e4a535d1d3346f82d75a3d1a2548c64cf580311c52d72c2b2c24e',
    'sprites/640hud2.spr': 'bbf8775630f84bfbfc0f8d240573d32441d13803051f6eb70f1433d1cd51d2c8',
}
EXPECTED = {
    'weapon': ('sprites/640hud81.spr', 0, 90, 170, 45),
    'weapon_s': ('sprites/640hud81.spr', 0, 135, 170, 45),
    'ammo': ('sprites/640hud2.spr', 221, 72, 24, 24),
}

def prepare(source, catalog, output, *, weapon="sfsniper"):
    for path in (source, catalog, output):
        hud.no_reparse(path.absolute())
    source, catalog, output = (p.resolve() for p in (source, catalog, output))
    if (not output.is_relative_to(ROOT / 'build') or output == ROOT / 'build' or
            output.exists() or output.is_relative_to(source)):
        raise ValueError('Require fresh workspace build output separate from source')
    inputs, exported, decoded, crops = {}, {}, {}, []
    def read(path):
        hud.no_reparse(path)
        data = path.read_bytes()
        inputs[str(path.resolve())] = hashlib.sha256(data).hexdigest()
        return data
    def original(name):
        data = read(hud.common_resource(source, name))
        if name in PINNED and hashlib.sha256(data).hexdigest() != PINNED[name]:
            raise ValueError('Unreviewed original resource: ' + name)
        return data
    descriptor_name = 'sprites/weapon_' + weapon + '.txt'
    descriptor = original(descriptor_name)
    rows = hud.sprite_rows(descriptor, set(EXPECTED))
    translations = {}
    for name in ('resource/cstrike_chn.txt', 'resource/cso_chn.txt'):
        translations.update(hud.tokens(original(name)))
    title = translations.get('cso_' + weapon)
    if not title or '\ufffd' in title:
        raise ValueError('Missing original railgun title')
    entry = dict(name='weapon_' + weapon, title=title, weapon='', ammo='', ammo2='', selected='')
    for role, expected in EXPECTED.items():
        row = rows.get((role, 640))
        if not row or tuple(row[k] for k in ('atlas', 'x', 'y', 'width', 'height')) != expected:
            raise ValueError('Original HUD descriptor changed: ' + role)
        name, x, y, width, height = expected
        if name not in decoded:
            decoded[name] = hud.decode_sprite(original(name))
        aw, ah, rgba, metadata = decoded[name]
        if x + width > aw or y + height > ah:
            raise ValueError('Crop exceeds original atlas')
        pixels = b''.join(rgba[((y + j)*aw + x)*4:((y + j)*aw + x + width)*4] for j in range(height))
        hud.validate_weapon_pixels(pixels, role)
        path = 'resource/csol/hud/v1/' + weapon + '_' + role + '.tga'
        exported[path] = hud.tga(width, height, pixels)
        entry['selected' if role == 'weapon_s' else role] = path
        crops.append(dict(role=role, atlas=name, xywh=[x, y, width, height], **metadata))
    current = json.loads(read(catalog))
    if current.get('version') != 1 or not isinstance(current.get('weapons'), list):
        raise ValueError('Require the current version-1 HUD catalog')
    untouched = [r for r in current['weapons'] if r.get('name') != entry['name']]
    merged = dict(current, weapons=untouched + [entry])
    if [r for r in merged['weapons'] if r['name'] != entry['name']] != untouched:
        raise ValueError('Unrelated catalog rows changed')
    exported['models/csol/hud_v7.json'] = (json.dumps(merged, ensure_ascii=False, separators=(',', ':')) + '\n').encode()
    # Host adaptation: the CSO atlas is isolated from Valve's same-named sprite.
    text = descriptor.decode('ascii')
    lines = text.splitlines(keepends=True)
    aliases = {row[0]: row[0].replace('sprites/', 'sprites/csol/', 1)
               for role, row in EXPECTED.items() if role in ('ammo', 'ammo2')}
    for i, line in enumerate(lines):
        fields = line.split()
        if len(fields) != 7:
            continue
        atlas = 'sprites/' + fields[2] + '.spr'
        if atlas in aliases:
            lines[i] = line.replace(fields[2], 'csol/' + fields[2], 1)
    exported[descriptor_name] = ''.join(lines).encode('ascii')
    for atlas in {row[0] for row in EXPECTED.values()}:
        exported[aliases.get(atlas, atlas)] = original(atlas)
    read(Path(__file__))
    for path, expected in inputs.items():
        if hashlib.sha256(Path(path).read_bytes()).hexdigest() != expected:
            raise ValueError('Input changed: ' + path)
    files = []
    for name, data in sorted(exported.items()):
        hud.relative(name)
        target = output / 'cstrike' / name
        target.parent.mkdir(parents=True, exist_ok=True)
        with target.open('xb') as stream:
            stream.write(data)
        digest = hashlib.sha256(data).hexdigest()
        if target.stat().st_nlink != 1 or hashlib.sha256(target.read_bytes()).hexdigest() != digest:
            raise ValueError('Output readback failed: ' + name)
        files.append(dict(path=name, bytes=len(data), sha256=digest))
    result = dict(success=True, inputs=inputs, files=files, additions=[entry], crops=crops,
                  unrelatedRowsPreserved=True, stockAtlasWritten=False, deployed=False, liveGameplay=False)
    (output / 'manifest.json').write_text(json.dumps(result, ensure_ascii=False, indent=2)+'\n', 'utf8')
    return result

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('source', 'catalog', 'output'):
        parser.add_argument('--'+name, type=Path, required=True)
    args = parser.parse_args()
    result = prepare(args.source, args.catalog, args.output)
    print(json.dumps(dict(success=True, files=len(result['files']), title=result['additions'][0]['title'])))

if __name__ == '__main__':
    main()
