# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare loopback machine gun commands, including the first frames after release.

The server records CmdStart/CmdEnd pairs. The client records Predict after
stepping timers. Only runFunctions rows can present a new round. Replays are
kept separately. Shared seed numbers are meaningful only for one test interval
with the engine's normal matching command seeds. No index shifting is allowed.
"""
from argparse import ArgumentParser
from collections import defaultdict
from itertools import groupby
from pathlib import Path
import json
import math
import struct


SERVER = struct.Struct('<16i')
CLIENT = struct.Struct('<24i')
GUNS = {45, 59, 76, 77}
ATTACK = 1


def unpack(blob, layout):
    limit = 6144 if layout == SERVER else 65536
    if not blob or len(blob) % layout.size or len(blob) > layout.size * limit:
        raise ValueError('Empty, truncated or oversized command capture')
    for index, row in enumerate(layout.iter_unpack(blob)):
        if row[0] != index:
            raise ValueError(f'Nonconsecutive row {index}')
        if layout == SERVER:
            gun, elapsed, buttons, clip, end = row[2], row[3], row[4], row[5], row[9]
            floats = (7, 8, 11, 12, 13)
        else:
            gun, elapsed, buttons, clip, end = row[3:8]
            if row[2] not in (0, 1) or row[16] not in (0, 1):
                raise ValueError(f'Bad prediction flags at row {index}')
            floats = (10, 11, 12, 13, 14, 15, 18)
        if gun not in GUNS or not 0 <= elapsed <= 255 or not 0 <= buttons <= 65535:
            raise ValueError(f'Invalid weapon or usercmd at row {index}')
        if not 0 <= clip <= 200 or not 0 <= end <= 200:
            raise ValueError(f'Invalid clip at row {index}')
        if any(not math.isfinite(as_float(row[i])) for i in floats):
            raise ValueError(f'Non-finite time at row {index}')
        yield row


def as_float(value):
    return struct.unpack('<f', struct.pack('<i', value))[0]


RAW = struct.Struct('<12i')


def compare_selection(blob, gun):
    """Check the scheduled MG3 shot, two taps, then a held confirmation.

    CreateMove records row, stage, incoming/outgoing buttons, pending choice
    before/after processing, active ID, previous/current consumption, key count,
    weaponselect and frame time. The fixture has one knife in its third slot.
    """
    if gun not in (45, 77) or not blob or len(blob) % RAW.size or len(blob) > RAW.size * 32768:
        raise ValueError('Invalid selection capture')
    stages = defaultdict(list)
    previous = 0
    for i, row in enumerate(RAW.iter_unpack(blob)):
        _, stage, buttons, forwarded, _, _, _, was, consumed, held, select, seconds = row
        if (row[0] != i or stage < previous or not 0 <= stage <= 4 or
                not 0 <= buttons <= 65535 or not 0 <= forwarded <= 65535 or
                was not in (0, 1) or consumed not in (0, 1) or not 0 <= held <= 2 or
                not 0 <= select <= 255 or not math.isfinite(as_float(seconds)) or as_float(seconds) < 0):
            raise ValueError(f'Invalid CreateMove row {i}')
        previous = stage
        stages[stage].append(row)
    errors = []
    counts = []
    switch_to = None
    if any((r[2] ^ r[3]) & ~ATTACK for rows in stages.values() for r in rows):
        errors.append('unrelated button changed')
    if any((r[2] | r[3]) & ATTACK for r in stages[0]):
        errors.append('unexpected lead-in attack')
    for stage in range(1, 5):
        rows = stages[stage]
        pressed = [i for i, row in enumerate(rows) if row[2] & ATTACK]
        passed = sum(r[3] & ATTACK for r in rows)
        counts.append(dict(stage=stage, raw=len(pressed), forwarded=passed))
        if not pressed or pressed[-1] == len(rows)-1 or pressed[-1]-pressed[0]+1 != len(pressed):
            errors.append(f'incomplete or repeated press at stage {stage}')
            continue
        if stage == 1:
            if any(r[2] != r[3] or r[6] != gun or r[8] for r in rows):
                errors.append('normal attack modified')
            continue
        first = rows[pressed[0]]
        if stage == 2:
            switch_to = first[4]
            if switch_to <= 1 or switch_to in GUNS:
                errors.append('missing alternate weapon')
        source, target = (switch_to, gun) if stage == 3 else (gun, switch_to)
        if (first[4:9] != (target, 0, source, 0, 1) or rows[-1][6] != target or
                any(r[10] for r in rows) or rows[-1][8] or rows[-1][9]):
            errors.append(f'selection or release at stage {stage}')
        if (stage != 4 and len(pressed) != 1) or (stage == 4 and len(pressed) < 2):
            errors.append(f'wrong press length at stage {stage}')
        if passed or any(not rows[i][8] or not rows[i][9] for i in pressed):
            errors.append(f'confirmation reached attack at stage {stage}')
        if any(not rows[i][7] or rows[i][4] or rows[i][5] for i in pressed[1:]):
            errors.append(f'held selection repeated at stage {stage}')
    return dict(gun=gun, passed=not errors, errors=errors, stages=counts, alternate=switch_to)


def split_command(msec):
    # ReHLDS SV_RunCmd recursively runs two truncated halves with the same seed.
    if msec <= 50:
        return (msec,)
    return 2 * split_command(msec // 2)


# Both the host and the client may split a long command before the callbacks.
# The byte msec was not retained. Only allow shapes reachable by this engine.
SPLITS = frozenset(split_command(ms) for ms in range(51, 256))


def matched_split(rows, batch):
    spans = tuple(c[4] for c in rows)
    return (spans in SPLITS and spans == tuple(s[3] for s in batch) and
            rows[-1][0] - rows[0][0] + 1 == len(rows) and
            batch[-1][0] - batch[0][0] + 1 == len(batch) and
            all(c[5] == rows[0][5] for c in rows))


def field_effect_errors(all_client, gun):
    """The isolated field capture contains local gunfire without remote events.

    Rows 20..23 count presented shots, local events, shells and impacts.
    A local MG3 shot ejects one shell and M134 ejects two. Impacts depend
    on the trace. Only their absence on silent rows is deterministic.
    """
    per_shot = 2 if gun in (59, 76) else 1
    for index in range(1, len(all_client)):
        row, prior = all_client[index], all_client[index-1]
        if row[3] != gun or prior[3] != gun:
            continue
        shown = row[20] - prior[20]
        shells = row[22] - prior[22]
        impacts = row[23] - prior[23]
        if not row[2]:
            if shells or impacts:
                yield dict(reason='replay effects', row=index, seed=row[1],
                           shells=shells, impacts=impacts)
            continue
        if not shown and not (row[5] & ATTACK) and (shells or impacts):
            yield dict(reason='idle effects', row=index, seed=row[1],
                       shells=shells, impacts=impacts)
            continue
        if shells != per_shot * shown:
            yield dict(reason='local shell count', row=index, seed=row[1],
                       expected=per_shot * shown, got=shells)
        if not shown and impacts:
            yield dict(reason='impact without local shot', row=index, seed=row[1],
                       impacts=impacts)


def compare(server_blob, client_blob, gun, *, minimum_bursts=1, release_rows=3, field_sequence=False):
    """Inspect one weapon, with a separate unpressed lead-in and tail per burst."""
    if gun not in GUNS or minimum_bursts < 1 or release_rows < 1:
        raise ValueError('Missing weapon or invalid coverage requirement')
    server = [s for s in unpack(server_blob, SERVER) if s[2] == gun]
    all_client = list(unpack(client_blob, CLIENT))
    client = [c for c in all_client if c[3] == gun]
    first, replay = defaultdict(list), defaultdict(list)
    duplicates = []
    for c in client:
        (first if c[2] else replay)[c[1]].append(c)
    if not first or not server:
        raise ValueError('No first prediction or server recording for this weapon')
    commands = []
    observed = set()
    for seed, batch in groupby(server, key=lambda s: s[1]):
        group = list(batch)
        if seed in observed:
            duplicates.append(seed)
        observed.add(seed)
        commands.append(group)

    errors = []
    def issue(reason, seed=None, **values):
        errors.append(dict(reason=reason, seed=seed, **values))

    by_seed = {group[0][1]: group for group in commands}
    for seed, rows in first.items():
        if len(rows) > 1 and not matched_split(rows, by_seed.get(seed, ())):
            duplicates.append(seed)
    for key in sorted(set(duplicates)):
        issue('ambiguous seed', key)
    # A switch can legitimately start/end coverage while idle. A client-only
    # firing command or a missing first prediction during a burst cannot pass.
    for row in client:
        if row[1] not in observed and row[2] and (row[5] & ATTACK or row[16]):
            issue('unmatched attack on client', row[1], row=row[0])
    groups = []
    for down, batches in groupby(enumerate(commands), lambda pair: bool(pair[1][0][4] & ATTACK)):
        if down:
            group = list(batches)
            groups.append((group[0][0], group[-1][0] + 1))
    if len(groups) < minimum_bursts:
        issue('insufficient attack intervals', expected=minimum_bursts, got=len(groups))
    summary = []
    replay_errors = []
    timing_errors = []
    covered = set()
    for number, (start, end) in enumerate(groups):
        bound = groups[number+1][0] if number+1 < len(groups) else len(commands)
        key = commands[start][0][1]
        if not start or bound - end < release_rows:
            issue('incomplete press or release', key, tail=bound-end)
        before = first.get(commands[start-1][0][1], (None,))[-1] if start else None
        if not before or before[5] & ATTACK:
            issue('missing pre-press prediction', key)
        initial = commands[start][0][5]
        item = commands[start][0][15]
        if before and before[7] != initial:
            issue('clip before press', key, host=initial, client=before[7])
        previous = before
        shots = predicted = shown = replay_changes = matched = 0
        samples, differences, timers = [], [], []
        last = initial
        for pos in range(start, min(bound, end+release_rows)):
            batch = commands[pos]
            seed = batch[0][1]
            covered.add(seed)
            rows = first.get(seed)
            step = pos-start
            if not rows:
                issue('missing first prediction', seed, step=step)
                continue
            c = rows[0]
            if not seed or not previous or c[0] <= previous[0]:
                issue('missing or out-of-order prediction', seed, step=step)
            if pos and (seed - commands[pos-1][0][1]) & 0xffffffff != 1:
                issue('nonconsecutive server commands', seed, step=step)
            if batch[-1][0] - batch[0][0] + 1 != len(batch) or (
                    pos and commands[pos-1][-1][0] + 1 != batch[0][0]):
                issue('interleaved server commands', seed)
            if pos == start and c[6] != initial:
                issue('client clip at attack start', seed, host=initial, client=c[6])
            if len(rows) > 1:
                if not matched_split(rows, batch):
                    issue('duration or split mismatch', seed, host=[s[3] for s in batch],
                          client=[r[4] for r in rows])
                    continue
            elif tuple(s[3] for s in batch) != split_command(c[4]):
                issue('duration or split mismatch', seed, host=[s[3] for s in batch], client=c[4])
            if any((s[4] ^ c[5]) & ATTACK for s in batch):
                issue('attack state mismatch', seed)
            for s in batch:
                if s[5] != last or s[15] != item or s[14] or s[5]-s[9] not in (0, 1):
                    issue('inventory discontinuity', seed, row=s[0])
                if not s[4] & ATTACK and s[5] != s[9]:
                    issue('host shot after release', seed)
                last = s[9]
            # One aggregate client callback can cover a whole host batch.
            # With split callbacks compare every boundary, including a shot
            # moved between substeps that leaves the same final clip.
            for part, c in enumerate(rows):
                head = batch[0] if len(rows) == 1 else batch[part]
                tail = batch[-1] if len(rows) == 1 else head
                host_delta = head[5] - tail[9]
                client_delta = c[16]
                event = c[20]-previous[20] if previous else None
                local = c[21]-previous[21] if previous else None
                if (host_delta != client_delta or tail[9] != c[7] or event != host_delta or
                        local != host_delta or (part and c[6] != previous[7])):
                    reason = 'release mismatch' if pos >= end else 'attack mismatch'
                    issue(reason, seed, host=tail[9], client=c[7], hostShots=host_delta, part=part,
                          computed=client_delta, presented=event, localEvents=local)
                    if not differences or differences[-1] != seed:
                        differences.append(seed)
                if (as_float(tail[11]) <= 0) != (as_float(c[11]) <= 0):
                    timers.append(seed)
                    timing_errors.append(dict(reason='different cooldown eligibility', seed=seed,
                                              host=as_float(tail[11]), client=as_float(c[11]), part=part))
                shots += host_delta
                predicted += client_delta
                shown += event or 0
                previous = c
            if pos >= end:
                samples.append([seed, last, rows[-1][7]])
            matched += 1
            reruns = replay.get(seed, ())
            if len(reruns) % len(rows):
                replay_errors.append(dict(reason='incomplete split replay', seed=seed))
            for i, row in enumerate(reruns):
                part = i % len(rows)
                original = rows[part]
                if part and row[0] != reruns[i-1][0]+1:
                    replay_errors.append(dict(reason='interleaved split replay', seed=seed, row=row[0]))
                if row[0] < rows[-1][0]:
                    replay_errors.append(dict(reason='replay before first prediction', seed=seed, row=row[0]))
                if row[4:6] != original[4:6]:
                    replay_errors.append(dict(reason='replay input mismatch', seed=seed, row=row[0]))
                if row[0] and row[20:22] != all_client[row[0]-1][20:22]:
                    replay_errors.append(dict(reason='replay event', seed=seed, row=row[0]))
                if row[16] != original[16] or row[7] != original[7]:
                    replay_changes += 1
                    replay_errors.append(dict(reason='replay changed shot or clip', seed=seed,
                                              row=row[0], clip=row[7], computed=row[16], part=part))
        summary.append(dict(first=key, last=commands[end-1][0][1], matched=matched,
                            attackMs=sum(s[3] for batch in commands[start:end] for s in batch),
                            startClip=initial, lastClip=last, shots=shots,
                            computed=predicted, presented=shown, release=samples,
                            mismatches=differences, cooldownSignDifferences=timers,
                            changedReplays=replay_changes))
    for row in client:
        seed = row[1]
        if not row[2] or seed in covered or row[5] & ATTACK:
            continue
        prior = all_client[row[0]-1] if row[0] else None
        if row[16] or (prior and prior[3] == gun and prior[20:22] != row[20:22]):
            issue('idle event', seed, row=row[0])
    if not any(b['shots'] > 0 for b in summary):
        issue('no host shots')
    if field_sequence:
        # The scheduled field run is a single MG3 burst, or one short
        # spin without a shot followed by six live M134 bursts.
        expected = [True] if gun in (45, 77) else [False] + [True] * 6
        actual = [b['shots'] > 0 for b in summary]
        if actual != expected:
            issue('burst pattern mismatch', expected=expected, got=actual)
        for error in field_effect_errors(all_client, gun):
            (replay_errors if error['reason'] == 'replay effects' else errors).append(error)
    findings = errors + replay_errors + timing_errors
    return dict(gun=gun, passed=not findings, firstPassMatched=not errors,
                replaysStable=not replay_errors, cooldownsAligned=not timing_errors,
                errors=findings, bursts=summary,
                firstRows=sum(map(len, first.values())), firstCommands=len(first),
                splitCommands=sum(len(rows) > 1 for rows in first.values()),
                replayRows=sum(map(len, replay.values())),
                hostRows=len(server), hostCommands=len(commands))


if __name__ == '__main__':
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('server', type=Path)
    parser.add_argument('client', type=Path)
    parser.add_argument('--gun', type=int, required=True, choices=sorted(GUNS))
    parser.add_argument('--minimum-bursts', type=int, default=1)
    parser.add_argument('--release-rows', type=int, default=3)
    parser.add_argument('--field-sequence', action='store_true',
                        help='Check local effects and require one MG3 burst or a dry M134 spin followed by six bursts')
    parser.add_argument('--selection', type=Path,
                        help='Also check the MG3 CreateMove confirmation schedule')
    args = parser.parse_args()
    report = compare(args.server.read_bytes(), args.client.read_bytes(), args.gun,
                     minimum_bursts=args.minimum_bursts, release_rows=args.release_rows,
                     field_sequence=args.field_sequence)
    if args.selection:
        report['selection'] = compare_selection(args.selection.read_bytes(), args.gun)
        report['passed'] = report['passed'] and report['selection']['passed']
    print(json.dumps(report, indent=2))
    raise SystemExit(int(not report['passed']))
