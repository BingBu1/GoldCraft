# SPDX-License-Identifier: GPL-3.0-or-later
"""Locate rotary-gun snapshots in one uninterrupted diagnostic capture.

The scene is read before the server query. The word 'release' in a label
does not prove that its client frame is already past the button transition.
The counter advances on every prediction, including replays. Scenes end on
first predictions. Use only pre-burst and settled counters to find the start
of recording. Never choose an offset by ammunition, events or seed shifts.
"""
from argparse import ArgumentParser
from pathlib import Path
import json

from command_trace import ATTACK, CLIENT, SERVER, compare, unpack


def align(rows, counters):
    if (len(counters) < 2 or any(type(c) is not int or c <= 0 for c in counters)
            or any(a >= b for a, b in zip(counters, counters[1:]))):
        raise ValueError('Invalid cumulative command counts')
    # Index zero corresponds to offset + 1. Intersect possible offsets for
    # all anchors, even if one candidate happens to agree with a clip count.
    candidates = range(max(0, counters[-1] - len(rows)), counters[0])
    for count in counters:
        candidates = [k for k in candidates if rows[count - k - 1][2]]
    if len(candidates) != 1:
        raise ValueError(f'Expected one capture offset, got {len(candidates)}')
    return candidates[0]


def inspect(server, client, gun, samples):
    host = list(unpack(server, SERVER))
    rows = list(unpack(client, CLIENT))
    if (gun not in (59, 76) or any(r[3] != gun for r in rows)
            or any(s[2] != gun or s[15] != host[0][15] for s in host)):
        raise ValueError('Expected one rotary gun and one server entity')
    prefix = f'{gun}-round'
    scenes = [v for v in samples if v['label'].startswith(prefix)]
    labels = [f'{prefix}{i}-{part}' for i in range(7) for part in ('before', 'release', 'settled')]
    if [v['label'] for v in scenes] != labels:
        raise ValueError('Expected seven complete ordered bursts')
    offset = align(rows, [s['gun']['commands'] for i, s in enumerate(scenes) if i % 3 != 1])
    matched = []
    for scene in scenes:
        m, h = scene['gun'], scene['host']
        count = m['commands']
        if type(count) is not int or not offset < count <= offset + len(rows):
            raise ValueError('Command outside capture')
        row = rows[count - offset - 1]
        counters = tuple(m[k] for k in ('predictedShots', 'localEvents', 'shells', 'impacts'))
        if (not row[2] or (matched and row[0] <= matched[-1][0]) or row[20:] != counters
                or row[7] != m['predictedClip'] or m['id'] != gun or h['weapon'] != gun
                or not h['current'] or h['ent'] != host[0][15]):
            raise ValueError('Snapshot does not match capture at ' + scene['label'])
        matched.append(row)

    strict = compare(server, client, gun, field_sequence=True)
    if len(strict['bursts']) != 7:
        raise ValueError('Missing or extra attack interval')
    live = {}
    for row in rows:
        if row[2]:
            live.setdefault(row[1], []).append(row)
    rounds = []
    for i, burst in enumerate(strict['bursts']):
        before, sample, settled = matched[3*i:3*i+3]
        a, b, z = (s['host'] for s in scenes[3*i:3*i+3])
        tail = burst['release']
        if burst['first'] not in live or burst['last'] not in live:
            raise ValueError('Missing attack boundary')
        first, last = live[burst['first']][0], live[burst['last']][-1]
        if (len(tail) != 3 or not before[0] < first[0] <= sample[0] < settled[0]
                or not last[0] < live[tail[0][0]][0][0] <= settled[0]
                or before[5] & ATTACK or settled[5] & ATTACK):
            raise ValueError('Incomplete or misplaced release interval')
        held = bool(sample[5] & ATTACK)
        later = [r[1] for r in rows[sample[0]+1:last[0]+1] if r[2] and r[16]]
        end = burst['lastClip']
        expected = (burst['shots'], burst['shots'], 2 * burst['shots'])
        tail_ok = True
        for j, (seed, authority, predicted) in enumerate(tail, 1):
            tail_ok &= ((seed-last[1]) & 0xffffffff) == j and authority == predicted == end
            for r in live[seed]:
                tail_ok &= (not (r[5] & ATTACK) and not r[16] and r[7] == end and
                            r[20:] == last[20:])
        settled_ok = (a['clip'] == before[7] == burst['startClip'] and
                      b['clip'] == z['clip'] == settled[7] == end and
                      not ((a['buttons'] | b['buttons'] | z['buttons']) & ATTACK) and
                      a['attackFrames'] < b['attackFrames'] == z['attackFrames'] and
                      settled[20:] == last[20:] and
                      tuple(settled[k]-before[k] for k in (20, 21, 22)) == expected)
        sampled_ok = not held and sample[0] > last[0] and sample[7] == end and sample[20:] == settled[20:]
        rounds.append(dict(round=i, sample=sample[1], held=held, finalHeld=last[1],
                           firstUp=tail[0][0], laterShots=later, sampledClip=sample[7], finalClip=end,
                           tailMatched=tail_ok, settledMatched=settled_ok, sampleMatched=sampled_ok))
    passed = strict['passed'] and all(r['sampleMatched'] and r['tailMatched'] and r['settledMatched']
                                      for r in rounds)
    return dict(gun=gun, offset=offset, passed=passed, predictionMatched=strict['passed'],
                predictionErrors=strict['errors'], rounds=rounds)


def inspect_capture(folder, gun):
    if gun not in (59, 76):
        raise ValueError('Expected a rotary gun')
    trace = folder / f'trace-{gun}'
    stats = json.loads((trace / 'stats.json').read_bytes())
    server, client = ((trace / name).read_bytes() for name in ('server.bin', 'client.bin'))
    if (any(stats[k] for k in ('active', 'invalid', 'overflow', 'localOverflow', 'rawOverflow'))
            or stats['written'] * 4 != len(server) or stats['rows'] * SERVER.size != len(server)
            or stats['localRows'] * CLIENT.size != len(client)):
        raise ValueError('Incomplete capture')
    data = json.loads((folder / 'status.json').read_bytes())
    return inspect(server, client, gun, data['samples'])


if __name__ == '__main__':
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('--gun', type=int, required=True, choices=(59, 76))
    args = parser.parse_args()
    result = inspect_capture(args.capture, args.gun)
    print(json.dumps(result, indent=2))
    raise SystemExit(int(not result['passed']))
