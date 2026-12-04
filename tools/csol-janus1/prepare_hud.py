#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Export JANUS-1's original HUD on top of the current merged catalog."""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('weapon_hud_export', ROOT / 'tools/csol-sfsniper/prepare_hud.py')
hud = importlib.util.module_from_spec(spec)
spec.loader.exec_module(hud)
hud.PINNED = {
    'sprites/weapon_janus1.txt': '65c5abb4f03459ed19edf3e0f0a1580aecd482b68eb67c843a7592cef813609b',
    'sprites/640hud12.spr': '26cc1234b1a146bf544126e108f9321aae04c5da8fc4cb348e9c1e8debaae7d5',
    'sprites/640hud7.spr': '1d60497c8d534cdfb92f446a4720a045664ec9dd53abca7ba7ae02b0035eea58',
    'sprites/640hud100.spr': 'bd86bda96417225ba866822674ad259240cf5dcadcfb4a0a2b9e9399517d27ee',
}
hud.EXPECTED = {
    'weapon': ('sprites/640hud100.spr', 0, 90, 170, 45),
    'weapon_s': ('sprites/640hud100.spr', 0, 135, 170, 45),
    'ammo': ('sprites/640hud7.spr', 192, 124, 24, 24),
    'ammo2': ('sprites/640hud12.spr', 97, 231, 24, 24),
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('source', 'catalog', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    scripts = (Path(__file__).resolve(), Path(hud.hud.__file__).resolve())
    inputs = {str(path): hashlib.sha256(path.read_bytes()).hexdigest() for path in scripts}
    result = hud.prepare(args.source, args.catalog, args.output, weapon='janus1')
    for name, digest in inputs.items():
        if hashlib.sha256(Path(name).read_bytes()).hexdigest() != digest:
            raise ValueError('HUD exporter changed: ' + name)
    result['inputs'].update(inputs)
    (args.output / 'manifest.json').write_text(json.dumps(result, ensure_ascii=False, indent=2) + '\n', 'utf8')
    print(json.dumps(dict(success=result['success'], files=len(result['files']),
                          title=result['additions'][0]['title']), ensure_ascii=False))


if __name__ == '__main__':
    main()
