#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Add the four verified machinegun cards, shared ammunition art and isolated flashes."""
import argparse
import importlib.util
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('hud', ROOT / 'tools/Prepare-CSOLHud.py')
hud = importlib.util.module_from_spec(spec)
spec.loader.exec_module(hud)
EXPECTED = {
    'weapon_mg3.txt': '809a8dd613cde6845b6bd7d8de9b0922d2bb5abb901d5725389e2be248836e77',
    'weapon_mg3xmas.txt': '0c3d0868a90afc182670fa5ecaff0294985539fd4c7a7699b3dc7bdcc7e3bdb5',
    'weapon_m134.txt': '9b3791129a717414a379d07c8b9c74e3df55068a8021b1de6e520e65f8f370b8',
    'weapon_m134xmas.txt': '518a5c0342f14ee4cb1af97835af72a7737f2ba73c4ec816bb3aa335f9697991',
    '640hud7.spr': '1d60497c8d534cdfb92f446a4720a045664ec9dd53abca7ba7ae02b0035eea58',
    '640hud28.spr': 'd7bf0b5674f33ff9525e7fc191afda6f9b635c410b69a73e514e0a768cf9b1dd',
    '640hud34.spr': '1ba27cc4bc67cf869e49a437de298ee8ab6e5eb1d5a4f4c12327a830880fa972',
    '640hud35.spr': 'b926aadf64ecd303ccf2643affc03f38818689c047ec697324883c7c9a273e98',
    '640hud43.spr': '1eadc296fa067da59eb1db9edbdfd68e58d89407a8a69274c4e64abbbb9c34b8',
    'muzzleflash2.spr': '5b402849cfafdcdbb49869299f7f5d9c21d49ee5dff0543b583dad73783544d9',
    'muzzleflash5.spr': 'bb68a51fbb9345a9f1b2cd8989bd6a7d038302d7114a0f3fbe15ce28ceb87bca',
    'muzzleflash6.spr': 'c2c72053d6e9c96b48108b3a8684e840edfa9487bda859a388d9ede8257f6efb',
}
WEAPONS = ('mg3', 'mg3xmas', 'm134', 'm134xmas')


def prepare(source, catalog, output):
    for path in (source, catalog, output):
        hud.no_reparse(path.absolute())
    source, catalog, output = (p.resolve() for p in (source, catalog, output))
    if not output.is_relative_to(ROOT / 'build') or output.exists() or output.is_relative_to(source):
        raise ValueError('Require a fresh workspace build directory')
    inputs, sprites, result, crops = {}, {}, {}, []

    def read(path):
        hud.no_reparse(path)
        data = path.read_bytes()
        inputs[str(path)] = hud.sha(data)
        return data

    def original(filename):
        # Use the same supplied CSO revision for descriptor, atlas and flash.
        data = read(source / 'sprites' / filename)
        if hud.sha(data) != EXPECTED[filename]:
            raise ValueError('Unexpected sprite revision ' + filename)
        return data

    data = read(catalog)
    if hud.sha(data) != '0e11c386bf61c4f6b911877ff6c9412631fe35865043f8ef5263a76f01ec2c7e':
        raise ValueError('Expected the reviewed R13 HUD v7 baseline')
    merged = json.loads(data)
    titles = {}
    for name in ('resource/cstrike_chn.txt', 'resource/cso_chn.txt'):
        titles.update(hud.tokens(read(hud.common_resource(source, name))))
    for weapon in WEAPONS:
        title = titles.get('cso_' + weapon)
        if not title or '�' in title:
            raise ValueError('Missing original weapon title ' + weapon)
        entry = dict(name='weapon_' + weapon, title=title, ammo2='')
        rows = hud.sprite_rows(original(entry['name'] + '.txt'), {'weapon', 'weapon_s', 'ammo', 'ammo2'})
        if ('ammo2', 640) in rows:
            raise ValueError('Unreviewed secondary ammunition')
        for role in ('weapon', 'weapon_s', 'ammo'):
            row = rows[role, 640]
            name = row['atlas']
            if name not in sprites:
                sprites[name] = hud.decode_sprite(original(hud.relative(name).name))
            aw, ah, rgba, _ = sprites[name]
            x, y, w, h = (row[k] for k in ('x', 'y', 'width', 'height'))
            if (w, h) != ((24, 24) if role == 'ammo' else (170, 45)) or min(x, y) < 0 or x+w > aw or y+h > ah:
                raise ValueError('Unexpected atlas crop ' + name)
            pixels = b''.join(rgba[((y+j)*aw+x)*4:((y+j)*aw+x+w)*4] for j in range(h))
            hud.validate_weapon_pixels(pixels, weapon + '/' + role)
            path = hud.RESOURCE + ('mg_ammo' if role == 'ammo' else weapon + '_' + role) + '.tga'
            image = hud.tga(w, h, pixels)
            if result.setdefault(path, image) != image:
                raise ValueError('Inconsistent shared ammunition icon')
            entry['selected' if role == 'weapon_s' else role] = path
            crops.append(dict(weapon=weapon, role=role, **row))
        merged['weapons'].append(entry)
    result['models/csol/hud_v8.json'] = (json.dumps(merged, ensure_ascii=False, separators=(',', ':')) + '\n').encode()
    for index in (2, 5, 6):
        filename = f'muzzleflash{index}.spr'
        result['sprites/csol/mg/' + filename] = original(filename)
    for path, sha in inputs.items():
        if hud.sha(Path(path).read_bytes()) != sha:
            raise ValueError('Input changed ' + path)
    for name, data in sorted(result.items()):
        path = output / 'cstrike' / hud.relative(name)
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open('xb') as stream:
            stream.write(data)
    manifest = dict(inputs=inputs, crops=crops, files={k: hud.sha(v) for k, v in result.items()})
    with (output / 'manifest.json').open('x', encoding='utf8') as stream:
        json.dump(manifest, stream, indent=2)
    return merged['weapons'][-4:]


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('source', 'catalog', 'output'):
        parser.add_argument('--' + key, type=Path, required=True)
    print(json.dumps(prepare(**vars(parser.parse_args())), ensure_ascii=False))
