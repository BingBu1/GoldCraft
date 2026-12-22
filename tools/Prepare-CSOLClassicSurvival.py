"""Prepare classic CS2024 survival tables against an installed CSOL server's table layout."""
import argparse
import hashlib
import json
from pathlib import Path
from csol_table_codec import class_table_codec

MAPS = {'zs_lostcity': 50, 'zs_2gate': 20, 'zs_trap': 50}
LEGACY_DIFFICULTY = ((86, 'zs_lostcity', 'easy'), (79, 'zs_lostcity', 'hard'),
                     (87, 'zs_2gate', 'easy'), (80, 'zs_2gate', 'hard'))


def decode(data):
    return class_table_codec(data, encrypt=False).rstrip(b'\0')


def prepare_rounds(original, modern, expected):
    rows = decode(original).splitlines(keepends=True)
    current = decode(modern).splitlines(keepends=True)
    keys = lambda lines: [row.split(b',', 1)[0].lower() for row in lines]
    if (keys(rows[:6]) != [b'gametype', b'roundtime', b'wall', b'wall', b'rewardround', b'round']
            or keys(current[:7]) != keys(rows[:4]) + [b'wallexp'] + keys(rows[4:6])
            or current[4].split(b',')[1] != b'0'):
        raise ValueError('Unsupported survival round table metadata')
    if [int(n) for n in keys(rows[6:]) if n.strip()] != list(range(1, expected + 1)):
        raise ValueError('Unexpected original round sequence')
    plain = b''.join(rows[:4] + [current[4]] + rows[4:])
    encoded = class_table_codec(plain + b'\0' * (-len(plain) % 8), encrypt=True)
    if decode(encoded).splitlines(keepends=True)[7:] != rows[6:]:
        raise ValueError('Round records changed during conversion')
    return encoded


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--original', type=Path, required=True, help='extracted CS2024 cstrike directory')
    parser.add_argument('--current', type=Path, required=True, help='current server cstrike directory')
    parser.add_argument('--legacy-difficulty-source', type=Path,
                        help='extracted common directory with the original Easy/Hard tables')
    parser.add_argument('--output', type=Path, required=True, help='new staging directory')
    args = parser.parse_args()
    files = {}
    for name, count in MAPS.items():
        for prefix in ('zbs_', 'zbs_wave_', 'zbs_zt_'):
            relative = Path('maps') / f'{prefix}{name}.cso'
            data = (args.original / relative).read_bytes()
            if prefix == 'zbs_':
                data = prepare_rounds(data, (args.current / relative).read_bytes(), count)
            files[f'maps/{prefix}{name}_classic.cso'] = data
    if args.legacy_difficulty_source:
        for _, base, tier in LEGACY_DIFFICULTY:
            for prefix in ('zbs_', 'zbs_wave_', 'zbs_zt_'):
                relative = Path('maps') / f'{prefix}{base}{tier}.cso'
                data = (args.legacy_difficulty_source / relative).read_bytes()
                if prefix == 'zbs_':
                    data = prepare_rounds(data, (args.current / 'maps' / f'{prefix}{base}.cso').read_bytes(), 20)
                files[f'maps/{prefix}{base}_{tier}.cso'] = data
    args.output.mkdir(parents=True, exist_ok=False)
    (args.output / 'maps').mkdir()
    for filename, data in files.items():
        (args.output / filename).write_bytes(data)
    print(json.dumps({name: hashlib.sha256(data).hexdigest() for name, data in files.items()}, indent=2))


if __name__ == '__main__':
    main()
