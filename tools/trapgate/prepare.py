# SPDX-License-Identifier: GPL-3.0-or-later
"""Build a fresh local overlay from the supplied map, survey and R17e files.

No extraction, downloading, or changes to an installation. Ship the build
logic only in source control. See the map report for the private inputs.
"""
import argparse
import csv
import hashlib
import io
import json
from pathlib import Path
import re
import sys

from encounters import REMAP, TYPES, WARNING_BASE, schedule
import geometry

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from csol_table_codec import class_table_codec

PINS = {
    'maps/ZBS_message.cso': '81966658ab7b1237f69345ffc6aa0ef9fa24af9397491c5d786e620bb23af23d',
    'maps/classic/zbs_zs_trap.cso': '10e5546a965a9885dc3cbd581e99fa3ff9d7633964e5204ca80ee2b2a8bb10bd',
    'maps/classic/zbs_zt_zs_trap.cso': '5f2b8af9cb595fbb374b1552bf65720b97816be72997ed74c90c45ef11a275d5',
    'maps/classic/zbs_zt_zs_lastclue.cso': '80c1abf88ea9491713e7fb14940bec9f9b876f71e14ddabf2b44be571bb8aa46',
    'maps/classic/zbs_sk_zs_lastclue.cso': 'f3cb4d3b5cb058a658bcfed4380a732b0f4f2f72e061ed503697d974f6897235',
    'maps/ZBS_Difficulty_zs_trap.cso': '4c91292c2c6e16d910e4f66ca152ea2c64bafb6d2c6b9e4da99525e7709e07d4',
    'maps/ZBS_Champ_ZT_zs_trap.cso': '68dc72200d5626cf4fc6714618116daccd0341edd06ca5e8e0c205992b4487fe',
    'bonus_mon02.mdl': 'd9bcc4fe93db853d1f3247f6b609fae6e7daf58cde177dcd5c0319aed088e06d',
    'zbs_bossS_jun01.mdl': '7a4c18c390b2b8d1929485e6a0f896318bc0b91e8847f682519dce19225d8350',
    'observed.json': 'b8a196c759dc8bc9ae4ea1feebbcda222e4a9c22b98ad0deefd2f34b985add8c',
    'durations.json': '020108a6aa88c9b21270390f57935e05d4ea69917348f1953f8d5dfca5586a00',
    'hull3.json': 'f88ceca537d20b65da0e3f5e577914f2cebb3b8170f0b06ad6e76a7b2a0fbcbd',
    'cso_chn.txt': '59552e9f924df2ca0b41ed978634bb6fa57c16c6f7bd9d349b3ee60de6d4b0e9',
}


def digest(data):
    return hashlib.sha256(data).hexdigest()


def verified(root, name, pins=PINS):
    data = (root / name).read_bytes()
    if digest(data) != pins[name]:
        raise ValueError('Wrong input version for ' + name)
    return data


def plain(raw):
    return class_table_codec(raw, encrypt=False).rstrip(b'\0')


def parsed(raw):
    return list(csv.reader(io.StringIO(plain(raw).decode('latin1'), newline='')))


def encode(data):
    result = class_table_codec(data + b'\0' * (-len(data) % 8), encrypt=True)
    if plain(result) != data:
        raise ValueError('Resource did not round trip')
    return result


def table(rows):
    stream = io.StringIO(newline='')
    csv.writer(stream).writerows(rows)
    return stream.getvalue().encode('latin1')


def band(x, y, z):
    if z >= 140:
        return 'K'
    if x > 1500:
        return 'A' if y > 200 else 'B'
    if z > 50:
        return 'C'
    if z < -900:
        return 'D'
    if y > 1100:
        return 'E' if x < 450 else 'F'
    if y > 550:
        return 'G'
    if y > 0:
        return 'H'
    return 'I' if x < 725 else 'J'


def locations(survey):
    groups = {b: [] for b in 'ABCDEFGHIJK'}
    players = [(x, y, -470) for x in (-475, -283, -112) for y in (-267, -139, -11, 117, 245)]
    points = sorted(tuple(round(v) for v in xyz[:3]) for xyz in survey['slots'])
    for xyz in points:
        groups[band(*xyz)].append(xyz)
    if [len(v) for v in groups.values()] != [8, 8, 12, 12, 9, 9, 8, 2, 4, 4, 2]:
        raise ValueError('Unexpected surveyed entrance count')
    ids, rows = {}, [['P', 0, *xyz, 0, 0, 0, 2] for xyz in players]
    for key, positions in groups.items():
        for n, xyz in enumerate(positions):
            point = len(ids) + 1
            ids[f'{key}{n}'] = point
            yaw = (180 if key in 'ABHIJ' else 90 if key == 'C' else 270)
            rows.append(['Z', point, *xyz, 0, yaw, 0, 1])
    return ids, rows, players + points


def types(base, survey, variants):
    trap = parsed(verified(base, 'maps/classic/zbs_zt_zs_trap.cso'))
    stats = {int(row[0]): row for row in trap[1:]}
    clue = parsed(verified(base, 'maps/classic/zbs_zt_zs_lastclue.cso'))
    stats[200] = next(row for row in clue[1:] if row[0] == '200')
    out = [trap[0]]
    for key, (template, skill, speed) in TYPES.items():
        row = list(stats[template][:17])
        visual = variants[str({45: 17, 46: 30, 47: 13}.get(key, key))]
        row[0] = str(2800 + key)
        row[1] = survey['models'][str(visual['model'])]
        row[7] = str(speed)
        row[9] = '1' if 36 <= key <= 41 or key == 43 else '0'
        row[10] = str(skill)
        row[11] = ' '.join(map(str, visual['render'][3:])) if key != 46 else '237 227 39'
        if skill == 6:
            row[2:5] = stats[2200][2:5]
            row[13] = '102'
        if key in (18, 45, 47):
            row[13] = '114'
        elif key == 43:
            row[1] = 'trapgate_beast'
        elif key == 44:
            row[1] = 'trapgate_rush'
        if len(row) != 17:
            raise ValueError('Expected classic ZT through dropItem')
        out.append(row)
    return out


def messages(base, localization):
    # Use a fresh numeric namespace. The standard HUD resolves UTF-8 literal
    # rows before CP949 and leaves the original localization table untouched.
    src = verified(base, 'maps/ZBS_message.cso')
    lines = parsed(src)
    old = {int(row[0]): row for row in lines[1:] if row and row[0]}
    text = verified(localization.parent, localization.name).decode('utf-16')
    additions = []
    for number in REMAP:
        pattern = rf'(?im)^\s*"CSO_[^"]*?Warning_MSG_{number}"\s*"([^"\r\n]+)"'
        found = re.findall(pattern, text)
        if len(found) != 1 or number + WARNING_BASE in old:
            raise ValueError(f'Warning {number} unavailable or ambiguous')
        row = old[150 if number == 150 else 3].copy()
        row[0] = str(WARNING_BASE + number)
        row[1] = found[0].encode('utf8').decode('latin1')
        additions.append(row)
    data = plain(src)
    if not data.endswith(b'\n'):
        data += b'\r\n'
    result = encode(data + table(additions))
    if parsed(result) != lines + additions:
        raise ValueError('Earlier dialogue changed')
    return result


def gameplay(base, survey, variants, points):
    headers = parsed(verified(base, 'maps/classic/zbs_zs_trap.cso'))
    rounds = headers[:7]
    rounds[1][1] = '180'
    groups, waves = schedule(survey, points)
    for number, ids in groups:
        # Sample the 50-round Trap progression across the 20 combat periods.
        # Movement is fitted by presence, without stacking a second speed ramp.
        row = headers[7 + (number - 1) * 49 // 19].copy()
        row[0:3] = [number, ids, 0]
        row[7], row[10], row[11] = 0, 2, 0
        rounds.append(row)
    skills = parsed(verified(base, 'maps/classic/zbs_sk_zs_lastclue.cso'))
    sk = skills[:1] + [r for r in skills[1:] if len(r) > 1 and r[1] == '1000']
    if len(sk) != 16 or {r[2] for r in sk[1:]} != {'0', '1', '2'}:
        raise ValueError('Missing beast skills')
    zt = types(base, survey, variants)
    wave_header = 'waveID spawnPoint startTime endTime intervalTime zombi zombiRatio eventmessage'.split()
    return {'': rounds, 'wave_': [wave_header] + waves, 'zt_': zt, 'sk_': sk}


def build(base, evidence, localization, vote, destination):
    if destination.exists() or destination.resolve() != destination.absolute():
        raise ValueError('Need an unused, independent output directory')
    assets = evidence / 'cs24'
    pins = json.loads((evidence / 'map-sources.json').read_bytes())
    survey = json.loads(verified(evidence, 'observed.json'))
    variants = json.loads(verified(evidence, 'durations.json'))['variants']
    points, spawns, coordinates = locations(json.loads(verified(evidence, 'hull3.json')))
    tables = gameplay(base, survey, variants, points)
    tables['sp_'] = spawns
    data = {}
    for prefix, rows in tables.items():
        encoded = encode(table(rows))
        for scope in ('maps/', 'maps/classic/'):
            data[f'{scope}zbs_{prefix}zs_trapgate.cso'] = encoded
    data['maps/ZBS_Difficulty_zs_trapgate.cso'] = verified(base, 'maps/ZBS_Difficulty_zs_trap.cso')
    # An absent file selects default champions, which would change the cast.
    header = parsed(verified(base, 'maps/ZBS_Champ_ZT_zs_trap.cso'))[:1]
    data['maps/ZBS_Champ_ZT_zs_trapgate.cso'] = encode(table(header))
    data['maps/ZBS_message.cso'] = messages(base, localization)
    for file in ('bonus_mon02.mdl', 'zbs_bossS_jun01.mdl'):
        data['models/monster/trapgate/' + file] = verified(evidence / 'seqtest/dstrike/models/monster', file)
    bsp = geometry.restore((assets / 'dstrike/maps/zs_trapgate.bsp').read_bytes())
    data['maps/zs_trapgate.bsp'] = bsp
    data['maps/zs_trapgate.nav'], mesh = geometry.navigation(bsp, coordinates)
    for path in ('models/csol/mapvote_v5.json', 'gfx/csol/mapvote/v1/map-zs_trapgate.tga'):
        data[path] = (vote / path).read_bytes()
    for side in ('bk', 'dn', 'ft', 'lf', 'rt', 'up'):
        path = f'cstrike/gfx/env/de_storm{side}.tga'
        data[f'gfx/env/tg_storm{side}.tga'] = verified(assets, path, pins)
    for file in ('cstrike/br_breakfree.wad', 'cstrike/czde_stadium_pi.wad', 'dstrike/sbc2014.wad'):
        data[Path(file).name] = verified(assets, file, pins)
    for file, expected in pins.items():
        if file.startswith('cstrike/') and (file.endswith('.wad') or file.endswith(('.spr', '.wav'))):
            path = file.removeprefix('cstrike/')
            if path not in data and digest((base / path).read_bytes()) != expected:
                raise ValueError(f'Shared resource mismatch for {path}')
    report = dict(map='zs_trapgate', ticket=60209, mesh=mesh, entranceIds=points,
                  rounds=20, types=len(TYPES), waves=len(tables['wave_']) - 1,
                  warnings=sum(row[1] == 9999 for row in tables['wave_'][1:]),
                  files={k: digest(v) for k, v in data.items()})
    destination.mkdir()
    for name, content in data.items():
        path = destination / 'cstrike' / name
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open('xb') as output:
            output.write(content)
        if digest(path.read_bytes()) != report['files'][name]:
            raise OSError('Failed verification for ' + name)
    with (destination / 'report.json').open('x', encoding='utf8') as output:
        json.dump(report, output, indent=2)
    return report


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('base', 'evidence', 'localization', 'vote', 'destination'):
        parser.add_argument('--' + name, type=Path, required=True)
    print(json.dumps(build(**vars(parser.parse_args())), indent=2))
