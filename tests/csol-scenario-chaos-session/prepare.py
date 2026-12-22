# SPDX-License-Identifier: GPL-3.0-or-later
"""Prepare private original Chaos inputs without copying assets or source trees.

The decoder is the separately verified original-HW instruction oracle. Only
generated test adapters and identity receipts go into build; no compiler runs.
"""
from pathlib import Path
import argparse
import csv
import hashlib
import importlib.util
import io
import json
import re
import struct

ROOT = Path(__file__).resolve().parents[2]
PINS = {
    'maps/zs_chaos.bsp': '9b19100f318c0e29bcd4165f16dcc53d0ffe66f7b8e762f1f1ffcf078d0aafab',
    'resource/maplist.csv': 'bac9eba0f7adea01d099f0293748c21d853780ffcb49a805b3d0841682956212',
    'maps/ZBS_RRR_zs_chaos.cso': 'd169aa0f89c9668d528d386126e12d54183951e8bde189329d8df10ec8283abc',
    'maps/ZBS_TRG_zs_chaos.cso': '7873373eef6ee7ddc439b44e04a2811ce8988103099e2520121d55c91ab94c7a',
    'maps/zbs_zs_chaos.cso': '98bcbc31df866051db1c1e57d826f15132aaf4f89cee67304cf506de3230a78d',
}
FILES = [*PINS, 'maps/zbs_wave_zs_chaos.cso', 'maps/ZBS_ZT_zs_chaos.cso',
         'maps/ZBS_MAP_TRG_zs_chaos.cso', 'maps/zbs_sk_zs_chaos.cso',
         'maps/zbs_sp_zs_chaos.cso', 'maps/zbs_spn_zs_chaos.cso', 'maps/zs_chaos.nav']


def identity(path):
    path = path.resolve(strict=True)
    return dict(path=str(path), bytes=path.stat().st_size,
                sha256=hashlib.sha256(path.read_bytes()).hexdigest())


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    value = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(value)
    return value


def routes(plain):
    rows = list(csv.reader(io.StringIO(plain.decode('latin1'), newline='')))
    count = int(rows[0][1])
    blocks, block = [], []
    for row in rows[2:]:
        if row and row[0].startswith('*'):
            blocks.append(block)
            block = []
            if len(blocks) == count:
                break
        elif row:
            block.append(row)
    assert len(blocks) == 3
    result = []
    for index, block in enumerate(blocks):
        start = [int(r[1]) for r in block if r[0] == 'START']
        end = [int(r[1]) for r in block if r[0] == 'END']
        assert start == [[6], [1], [4]][index] and end == [7]
        exits = {r[0][1:]: int(r[1]) for r in block if r[0].startswith('g')}
        assert len(exits) == 12
        result.append(dict(start=start[0], end=end[0], exits=exits))
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('common', 'decoder', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    out = args.output.resolve()
    assert out.is_relative_to(ROOT / 'build') and not out.exists()
    for parent in (out, *out.parents):
        assert not parent.is_symlink() and not parent.is_junction()
    inputs = {name: identity(args.common / name) for name in FILES}
    for name, expected in PINS.items():
        assert inputs[name]['sha256'] == expected, name
    decoder = module('original_config_oracle', args.decoder)
    assert decoder.meta['sha256'] == 'c7bddfda93c2e0877ea126a15a318b83cce74c59bb95e38a7301b08033ac7783'
    oracle = decoder.ConfigOracle()
    plain = oracle.decode((args.common / 'maps/ZBS_RRR_zs_chaos.cso').read_bytes())
    assert hashlib.sha256(plain).hexdigest() == '9a76fddb874839ccf33d9f355c1d9917940b7cad55f8d18cec701de3a6e5581e'
    expected = routes(plain)
    markers = module('season_markers', ROOT / 'tests/csol-scenario-season1-maps/prepare.py')
    bsp = (args.common / 'maps/zs_chaos.bsp').read_bytes()
    entities, inventory = markers.generate('zs_chaos', bsp)
    offset, length = struct.unpack_from('<ii', bsp, 4)
    inventory['walls'] = len(re.findall(rb'"classname"\s*"zbsbreak"', bsp[offset:offset+length]))
    out.mkdir()
    (out / 'actual_entities.inc').write_text(entities, encoding='utf8')
    (out / 'resources.tsv').write_text(''.join(name + '\t' + row['path'] + '\n' for name, row in inputs.items()), encoding='utf8')
    lines = ['struct ExpectedRoute { int start, end; };', 'constexpr ExpectedRoute ExpectedRoutes[] = {']
    lines.extend('{%d,%d},' % (r['start'], r['end']) for r in expected)
    lines.append('};')
    lines.extend(['struct ExpectedExit { int route; const char* suffix; int destination; };',
                  'constexpr ExpectedExit ExpectedExits[] = {'])
    for index, route in enumerate(expected):
        lines.extend('{%d,%s,%d},' % (index, json.dumps(key), value) for key, value in route['exits'].items())
    lines.append('};')
    (out / 'expected_routes.inc').write_text('\n'.join(lines) + '\n', encoding='utf8')
    for name, row in inputs.items():
        assert identity(Path(row['path'])) == row, name
    receipt = dict(inputs=inputs, inventory=inventory, routes=expected,
                   decoder=identity(args.decoder), originalHW=decoder.meta['sha256'],
                   decoderVA='0x37c18460', compilerRun=False, sourceCopied=False,
                   outputs={p.name: identity(p) for p in out.iterdir()})
    (out / 'preparation.json').write_text(json.dumps(receipt, ensure_ascii=False, indent=2), encoding='utf8')
    print(json.dumps(dict(inventory=inventory, routes=expected), ensure_ascii=False))


if __name__ == '__main__':
    main()
