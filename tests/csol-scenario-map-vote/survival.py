# SPDX-License-Identifier: GPL-3.0-or-later
"""Audit classic and Easy/Hard survival against local, installed game inputs."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess
import sys

from extract_client import extract

ROOT = Path(__file__).resolve().parents[2]
SERVER = ROOT / 'native/csol/server/scenario'


def bindings(output):
    """Keep timeout, completion and melee-lease logic in the actual server."""
    rules = (SERVER / 'core/game_rules_gate.cpp').read_text(encoding='utf-8-sig')
    attack = (SERVER / 'monsters/scenario_monster_attack.h').read_text(encoding='utf-8-sig')
    ordinary = (SERVER / 'monsters/scenario_monster_ordinary.h').read_text(encoding='utf-8-sig')

    def single(text, signature):
        if text.count(signature) != 1:
            raise ValueError('Cannot identify unique method ' + signature)
        return extract(text, signature)

    outcome = [single(rules, sig) for sig in ('void CheckSurvivalTimeout()', 'bool GoalReached()')]
    melee = [single(attack, sig) + ';' for sig in
             ('struct CSOLMonsterInterval', 'struct CSOLMonsterMeleeClocks')]
    melee.append('struct Lease {\n    CSOLMonsterMeleeClocks melee;\n    bool meleeDisabled{};\n    ' +
                 single(ordinary, 'void BeginMeleeLease(') + '\n};')
    output.mkdir(exist_ok=True, parents=True)
    for name, code in [('outcome', outcome), ('melee', melee)]:
        (output / f'survival_{name}.inc').write_text('\n\n'.join(code) + '\n', encoding='utf8')


MAPS = {
    'zs_lostcity': (58, 15, '5970511398eb588dc3949563eed5f5f42baecc976730744f0cf41335f946d56e'),
    'zs_2gate': (75, 15, 'bd2d95e5f3496cd60306eea42b88096eb4dd6474bea4c346888adbcfe13f32cc'),
    'zs_trap': (60, 12, 'f7372023653c79a17c095eeaf9db215318591dc603da00fa8ba66efb4a869d34'),
}
ROUNDS = {16074: 50, 16075: 20, 16076: 50, 16086: 20, 16079: 20, 16087: 20, 16080: 20,
          60201: 30, 60202: 30, 60203: 20, 60204: 50, 60205: 50}


def entities(raw):
    if len(raw) < 124:
        raise ValueError('Missing BSP header')
    version, offset, length = struct.unpack_from('<3i', raw)
    if version != 30 or offset < 124 or length < 1 or offset + length > len(raw):
        raise ValueError('Invalid BSP entity lump')
    blob = raw[offset:offset+length].rstrip(b'\0')
    if b'\\"' in blob or b'\0' in blob:
        raise ValueError('Unsupported BSP entity string')
    # These three maps only use braces and unescaped, quoted scalars.
    token = re.compile(rb'\s*("[^"\r\n]*"|[{}])')
    current = None
    key = None
    at = 0
    while at < len(blob):
        match = token.match(blob, at)
        if not match:
            if blob[at:].strip():
                raise ValueError('Invalid BSP token')
            break
        word, at = match[1], match.end()
        if current is None:
            if word != b'{':
                raise ValueError('Expected opening brace')
            current = {}
        elif word == b'}' and key is None:
            yield current
            current = None
        elif word[:1] != b'"':
            raise ValueError('Incomplete entity')
        elif key is None:
            key = word[1:-1].decode('latin1')
        else:
            current[key] = word[1:-1].decode('latin1')
            key = None
    if current is not None:
        raise ValueError('Unclosed entity')


def points(directory):
    result = []
    for name, (expected, players, digest) in MAPS.items():
        raw = (directory / 'maps' / (name + '.bsp')).read_bytes()
        if hashlib.sha256(raw).hexdigest() != digest:
            raise ValueError('Unreviewed BSP identity for ' + name)
        seen = set()
        starts = 0
        for index, fields in enumerate(entities(raw)):
            classname = fields.get('classname')
            if classname == 'info_player_start':
                starts += 1
            if classname == 'playerspawn':
                raise ValueError('Player spawn selection changed')
            if classname != 'zombiespawn':
                continue
            team = int(fields.get('team2', '1'))
            ident = int(fields['id'])
            quota = int(fields.get('maxspawn', '0'))
            if team != 1 or quota or not 0 <= ident <= 32767 or ident in seen:
                raise ValueError('Unsupported point in ' + name)
            seen.add(ident)
            result.append(f'{name} {index} {team} {ident} {quota}\n')
        if len(seen) != expected or starts != players:
            raise ValueError('Unexpected player or monster points in ' + name)
    return ''.join(result).encode('ascii')


def parse(stdout):
    headers = ('vote', 'number', 'seconds', 'waveReferences', 'dispatchedRows', 'scheduled',
               'events', 'has2600', 'attackTypes', 'disabledTypes', 'usablePoints', 'music',
               'playerSpawn', 'skills', 'missingPoints', 'types', 'missingWaves', 'skipped',
               'leasePairs', 'leaseRecoveries')
    lists = {'skills', 'missingPoints', 'types', 'missingWaves'}
    expected = [(vote, i+1) for vote, n in ROUNDS.items() for i in range(n)]
    stages = []
    for line, key in zip(stdout.splitlines(), expected, strict=True):
        tag, *tokens = line.split()
        row = {}
        for name, value in zip(headers, tokens, strict=True):
            if name in lists:
                row[name] = [] if value == '-' else [int(cell) for cell in value.split(',')]
            else:
                row[name] = int(value)
        if tag != 'stage' or (row['vote'], row['number']) != key:
            raise ValueError(f'Bad stage identity at {key}')
        row['usable'] = row['scheduled'] - row['skipped']
        pairs = len(stages[-1]['types']) * len(row['types']) if row['number'] > 1 else 0
        if (any(value < 0 for value in row.values() if isinstance(value, int)) or
                any(row[name] != sorted(set(row[name])) for name in lists) or
                not row['waveReferences'] or not row['usablePoints'] or not row['skills'] or
                not row['types'] or not row['dispatchedRows'] or row['playerSpawn'] or
                not 0 < row['usable'] <= row['scheduled'] or
                row['has2600'] != int(2600 in row['types']) or
                bool(row['skipped']) != bool(row['missingPoints']) or
                row['attackTypes'] + row['disabledTypes'] != len(row['types']) or
                row['seconds'] != (120 if row['vote'] in (16076, 60204, 60205) else 180) or
                row['leasePairs'] != pairs or row['leaseRecoveries'] > pairs):
            raise ValueError(f'Inconsistent counters at {key}')
        stages.append(row)
    return stages


def audit(executable, game, report):
    run = subprocess.run([str(executable.resolve()), str(game.resolve())], input=points(game),
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=90)
    if run.returncode not in (0, 3):
        raise RuntimeError('Survival check failed: ' + run.stdout[-140:].decode('ascii', 'replace') +
                           run.stderr.decode('utf8', 'replace'))
    stages = parse(run.stdout.decode('ascii'))
    missing = [r for r in stages if r['missingPoints'] or r['missingWaves']]
    if run.returncode != (3 if missing else 0):
        raise ValueError('Missing reference status did not match the rows')
    by_map = {}
    for vote in ROUNDS:
        rows = [r for r in stages if r['vote'] == vote]
        by_map[vote] = dict(
            stages=len(rows),
            unresolved=[r['number'] for r in rows if r['missingPoints'] or r['missingWaves']],
            noMelee=[r['number'] for r in rows if not r['attackTypes']],
            minimumUsable=min(r['usable'] for r in rows),
            **{field: sum(r[field] for r in rows)
               for field in ('scheduled', 'skipped', 'usable', 'leasePairs', 'leaseRecoveries')})
        print(vote, json.dumps(by_map[vote]))
    if report:
        data = dict(completeReferences=not missing, byMap=by_map, stages=stages)
        report.write_text(json.dumps(data, indent=2) + '\n', encoding='utf8')
    if missing:
        print(run.stderr.decode('utf8').strip(), file=sys.stderr)
    return run.returncode


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_subparsers(dest='action', required=True)
    make = mode.add_parser('bindings')
    make.add_argument('output', type=Path)
    run = mode.add_parser('audit')
    run.add_argument('executable', type=Path)
    run.add_argument('game', type=Path, help='Installed cstrike directory')
    run.add_argument('--report', type=Path)
    args = parser.parse_args()
    if args.action == 'bindings':
        bindings(args.output)
        return 0
    return audit(args.executable, args.game, args.report)


if __name__ == '__main__':
    sys.exit(main())
