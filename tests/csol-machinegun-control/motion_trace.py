# SPDX-License-Identifier: GPL-3.0-or-later
"""Check a single loopback MG3 movement recording against the matched game DLL.

Use the held command trace for timing. Check the direction of every actual
event separately, even if an earlier difference already failed the run.
"""
import hashlib
import math
from pathlib import Path
import re
import struct

from command_trace import CLIENT, SERVER, as_float, compare, field_effect_errors, unpack


VECTOR = struct.Struct('<16i')
WIRE = struct.Struct('<12i')
FIELDS = ('i', 'g', 's', 'clip', 'acc', 'ground', 'vx', 'vy', 'x', 'y')
MOVING_SHOT = 16
PRIMARY = 4
SPIN = 8
LIMIT = 96


def signed_bits(value):
    return struct.unpack('<i', struct.pack('<f', value))[0]


def single(value):
    return as_float(signed_bits(value))


def load_table(path):
    """Read the pinned local SDK, keeping third-party tables outside this repository."""
    text = Path(path).read_text(encoding='utf-8')
    start = text.index('unsigned int seed_table[256]')
    region = text[start:text.index('NOXREF void UTIL_ParametricRocket', start)]
    if hashlib.sha256(region.encode()).hexdigest() != '0e838b713f70ba2bd9bcd0c8fae4d5e0a021de8c5aeff7f822e180132d31de4a':
        raise ValueError('Unexpected SDK shared random implementation')
    values = tuple(map(int, re.findall(r'\d+', region.split('{', 1)[1].split('}', 1)[0])))
    if len(values) != 256:
        raise ValueError('Bad seed table')
    return values


# MP 111384B0 increments before updating the MG3 accuracy. A held or
# released trigger can change the counter without resetting the old accuracy.
# Check membership only. An incoming network float can be quantized, so keep
# client rounding differences separate from invalid authoritative readings.
INITIAL = signed_bits(.2)
UPDATED = frozenset(signed_bits(min(1., single(.4) + single(n ** 3 / 170.))) for n in range(1, 6))


def shared(table, seed):
    # The two endpoint float bit patterns for [-.5,.5] have zero low bytes.
    state = table[seed & 255]
    for _ in range(3):
        state = (state * 69069) & 0xffffffff
        state = (state + table[state & 255] + 1) & 0xffffffff
    return (state & 65535) / 65536 - .5


def direction(table, seed, accuracy):
    spread = single(single(.04) * accuracy)
    offsets = []
    for key in (seed, seed + 2):
        offset = shared(table, key) + shared(table, key + 1)
        offsets.append(signed_bits(offset * spread))
    return signed_bits(spread), *offsets


def pose(row):
    grounded = row[5]
    vx, vy = map(as_float, row[6:8])
    if grounded not in (0, 1) or not all(math.isfinite(v) and abs(v) <= 65536 for v in (vx, vy)):
        raise ValueError('Bad movement input')
    if not grounded:
        return 'air'
    speed = single(math.sqrt(single(single(vx * vx) + single(vy * vy))))
    return 'moving' if speed > 140 else 'still' if speed == 0 else 'slow'


def verify_motion(gun, host_rows, vector_blob, wire_blob, server_blob, client_blob, table, *, accuracy_blob=None):
    if gun not in (45, 77) or not 0 < len(host_rows) <= LIMIT:
        raise ValueError('Missing or invalid MG3 capture')
    if not 0 < len(vector_blob) <= LIMIT * VECTOR.size or len(vector_blob) % VECTOR.size:
        raise ValueError('Invalid predicted vector capture')
    host = list(unpack(server_blob, SERVER))
    view = list(unpack(client_blob, CLIENT))
    if len(wire_blob) != WIRE.size * len(view):
        raise ValueError('Snapshot count mismatch')
    snapshots = list(WIRE.iter_unpack(wire_blob))
    predicted = list(VECTOR.iter_unpack(vector_blob))
    # Older recordings contain only one value per shot. New recordings
    # distinguish the raw input snapshot from the value used in the event.
    incoming = None
    if accuracy_blob is not None:
        if len(accuracy_blob) != 4 * len(predicted):
            raise ValueError('Accuracy count mismatch')
        incoming = struct.unpack(f'<{len(predicted)}i', accuracy_blob)
    actual = []
    for row in host_rows:
        if set(row) != set(FIELDS) or any(type(v) is not int or not -2**31 <= v < 2**31 for v in row.values()):
            raise ValueError('Invalid game event fields')
        actual.append(tuple(row[k] for k in FIELDS))
    timing = compare(server_blob, client_blob, gun, minimum_bursts=3)
    errors = list(field_effect_errors(view, gun))
    poses = {'server': [], 'client': []}

    def issue(reason, index=None):
        errors.append(dict(reason=reason, index=index))

    if any(r[2] != gun for r in host) or any(r[3] != gun for r in view):
        issue('weapon changed')
    if len(timing['bursts']) != 3 or any(not b['shots'] for b in timing['bursts']):
        issue('expected three live bursts')
    for c, w in zip(view, snapshots):
        # Only MG3 samples taken alive, with the spin clock disabled.
        if (w[:2] != c[:2] or w[9:] != (signed_bits(c[4] * .001), 0, 1) or
                any(bits & (PRIMARY | SPIN | MOVING_SHOT) != PRIMARY | MOVING_SHOT for bits in (w[2], w[8])) or
                not all(math.isfinite(as_float(bits)) for bits in w[3:8])):
            issue('wrong snapshot or movement flag', c[0])
    fired = [(r[1], r[5]) for r in host if r[5] - r[9] == 1]
    if fired != [r[2:4] for r in actual]:
        issue('server command ownership')
    shown = [r[0] for r in view if r[2] and r[16]]
    if shown != [r[12] for r in predicted]:
        issue('client command ownership')
    for role, rows in [('server', actual), ('client', predicted)]:
        for index, row in enumerate(rows):
            if row[0] != index or row[1] != gun or row[3] != 200 - index:
                issue(role + ' shot sequence', index)
            poses[role].append(pose(row))
            accuracy = as_float(row[4])
            if not single(.2) <= accuracy <= 1 or not all(math.isfinite(as_float(n)) for n in row[8:10]):
                raise ValueError('Bad accuracy or direction')
            if role == 'server' and (row[4] != INITIAL if index == 0 else row[4] not in UPDATED):
                issue('invalid pre-shot server accuracy', index)
            spread, x, y = direction(table, row[2], accuracy)
            if (x, y) != row[8:10]:
                issue(role + ' direction', index)
            if role == 'client':
                n = row[12]
                if not 0 <= n < len(view):
                    raise ValueError('Invalid prediction reference')
                c = view[n]
                if (row[10] != spread or row[11] != snapshots[n][2] or row[14] != c[5] or
                        row[15] != c[2] or row[15] != 1 or not row[14] & 1 or row[2:4] != (c[1], c[6])):
                    issue('predicted shot inputs', index)
    conversions = []
    if incoming is not None:
        for index, (raw, row) in enumerate(zip(incoming, predicted)):
            used = row[4]
            if used != INITIAL and used not in UPDATED:
                issue('unreachable client accuracy', index)
            if raw != used:
                if raw != signed_bits(int(as_float(used) * 1000.) / 1000.):
                    issue('invalid accuracy reconstruction', index)
                conversions.append(dict(index=index, incoming=raw, used=used))
    if len(actual) != len(predicted):
        issue('unequal shot count')
    stages = [r[13] for r in predicted]
    expected_stages = [stage for stage, b in enumerate(timing['bursts'], 1) for _ in range(b['shots'])]
    if stages != expected_stages:
        issue('missing or unordered input stages')
    for role, samples in poses.items():
        for stage, expected in enumerate(('still', 'moving', 'air'), 1):
            if not any(value == expected and n == stage for value, n in zip(samples, stages)):
                issue(role + ' missing ' + expected)
    differences = []
    for i, (s, c) in enumerate(zip(actual, predicted)):
        if s[2:4] != c[2:4]:
            issue('different firing command', i)
        if s[4] != c[4] or s[8:10] != c[8:10]:
            differences.append(dict(index=i, seed=s[2], accuracy=[s[4], c[4]], host=s[8:10], client=c[8:10]))
    return dict(gun=gun, passed=timing['passed'] and not errors and not differences,
                poses=poses, errors=errors, differences=differences, timing=timing,
                incomingChecked=incoming is not None, conversions=conversions)
