# SPDX-License-Identifier: GPL-3.0-or-later
"""Small binary command receipts test the comparator, never game fidelity."""
import unittest

from command_trace import CLIENT, RAW, SERVER, compare, compare_selection, split_command


def capture(*, gun=59, presses=(True,), ticks=10):
    host, view = [], []
    clip, seed, shots = 200, 6330, 0

    def tick(attack, shot, ms=10):
        nonlocal clip, seed, shots
        start = clip
        for index, span in enumerate(split_command(ms)):
            after = clip - int(shot and index == 0)
            host.append([len(host), seed, gun, span, int(attack), clip, 0, 0, 0, after, 0, 0, 0, 0, 0, 60])
            clip = after
        shots += int(shot)
        view.append([len(view), seed, 1, gun, ms, int(attack), start, clip] +
                    [0] * 8 + [int(shot), 0, 0, 0, shots, shots, shots * (2 if gun in (59, 76) else 1), 0])
        seed += 1

    tick(False, False)
    for press in presses:
        tick(True, press, ticks)
        tick(True, False)
        for _ in range(4):
            tick(False, False)
    return host, view


def pack(fmt, rows):
    return b''.join(fmt.pack(i, *row[1:]) for i, row in enumerate(rows))


def check(h, v, **options):
    return compare(pack(SERVER, h), pack(CLIENT, v), h[0][2], **options)


class SelectionCases(unittest.TestCase):
    def capture(self, gun=45):
        rows = []
        def row(stage, before, after, source, incoming, outgoing, was=0, used=0):
            rows.append([len(rows), stage, incoming, outgoing, before, after,
                         source, was, used, incoming & 1, 0, 0])
        row(0, 0, 0, gun, 0, 0)
        row(1, 0, 0, gun, 1, 1)
        row(1, 0, 0, gun, 0, 0)
        for stage in (2, 3, 4):
            source, target = (908, gun) if stage == 3 else (gun, 908)
            row(stage, target, target, source, 0, 0)
            row(stage, target, 0, source, 3, 2, 0, 1)
            if stage == 4:
                row(stage, 0, 0, source, 3, 2, 1, 1)
                row(stage, 0, 0, target, 3, 2, 1, 1)
            row(stage, 0, 0, target, 0, 0)
        return rows

    def test_confirmations(self):
        for gun in (45, 77):
            result = compare_selection(pack(RAW, self.capture(gun)), gun)
            self.assertTrue(result['passed'], result)
            self.assertEqual([s['forwarded'] for s in result['stages']], [1, 0, 0, 0])

    def test_invalid_or_escaped_confirmation(self):
        for index, field, value in ((-2, 3, 3), (-2, 3, 0), (-2, 7, 0), (-1, 6, 45),
                                    (4, 5, 908), (4, 10, 45), (1, 3, 0), (1, 8, 1)):
            with self.subTest(index=index, field=field, value=value):
                rows = self.capture()
                rows[index][field] = value
                self.assertFalse(compare_selection(pack(RAW, rows), 45)['passed'])
        rows = self.capture()
        for partial in (rows[:-1], rows[:-3]+rows[-1:], rows[:3]+rows[6:]):
            self.assertFalse(compare_selection(pack(RAW, partial), 45)['passed'])
        for data in (b'', pack(RAW, rows)[1:], pack(RAW, rows)[48:]):
            with self.assertRaises(ValueError):
                compare_selection(data, 45)
        with self.assertRaises(ValueError):
            compare_selection(pack(RAW, rows), 76)


class CommandCases(unittest.TestCase):
    def test_all_variants(self):
        for gun in (45, 59, 76, 77):
            with self.subTest(gun=gun):
                host, view = capture(gun=gun, presses=[False] + [True] * 6)
                result = check(host, view, minimum_bursts=7)
                self.assertTrue(result['passed'], result)
                self.assertEqual([b['shots'] for b in result['bursts']], [0]+[1]*6)
                self.assertEqual(result['bursts'][-1]['lastClip'], 194)
                self.assertEqual(len(result['bursts'][-1]['release']), 3)

    def test_split_is_recursive_and_truncated(self):
        self.assertEqual(split_command(51), (25, 25))
        self.assertEqual(split_command(201), (50,) * 4)
        host, view = capture(ticks=201)
        self.assertTrue(check(host, view)['passed'])
        host[2][3] += 1
        self.assertIn('duration or split mismatch', self.errors(host, view))

    def errors(self, host, view, **options):
        report = check(host, view, **options)
        self.assertFalse(report['passed'])
        return {e['reason'] for e in report['errors']}

    def test_same_final_clip_different_command(self):
        host, view = capture()
        view[1][7] = view[2][6] = 200
        view[1][16], view[2][16] = 0, 1
        view[1][20] = view[1][21] = 0
        report = check(host, view)
        burst = report['bursts'][0]
        self.assertFalse(report['passed'])
        self.assertEqual(burst['shots'], burst['computed'])
        self.assertEqual(burst['shots'], burst['presented'])
        self.assertEqual(burst['mismatches'], [6331, 6332])

    def test_single_frame_release_rebound(self):
        host, view = capture()
        view[3][7] += 1
        self.assertEqual(self.errors(host, view), {'release mismatch'})
        self.assertEqual(check(host, view)['bursts'][0]['release'][0], [6333, 199, 200])

    def test_only_first_presents(self):
        host, view = capture()
        repeat = view[1].copy()
        repeat[2], repeat[7], repeat[16] = 0, 200, 0
        view.insert(2, repeat)
        report = check(host, view)
        self.assertFalse(report['passed'])
        self.assertTrue(report['firstPassMatched'])
        self.assertFalse(report['replaysStable'])
        self.assertEqual(report['replayRows'], 1)
        self.assertEqual(report['bursts'][0]['changedReplays'], 1)
        view[3][20] += 1
        self.assertIn('attack mismatch', self.errors(host, view))

    def test_missing_ambiguous_and_reordered(self):
        host, view = capture()
        self.assertIn('insufficient attack intervals', self.errors(host, view, minimum_bursts=2))
        self.assertIn('incomplete press or release', self.errors(host[:5], view))
        self.assertIn('missing first prediction', self.errors(host, view[:1]+view[2:]))
        self.assertIn('ambiguous seed', self.errors(host, view+[view[1]]))
        self.assertIn('ambiguous seed', self.errors(host+[host[1]], view))
        self.assertIn('missing or out-of-order prediction', self.errors(host, view[:1]+view[2:3]+view[1:2]+view[3:]))
        self.assertIn('unmatched attack on client', self.errors(host[:1]+host[2:], view))
        self.assertIn('nonconsecutive server commands', self.errors(host[:2]+host[3:], view[:2]+view[3:]))

    def test_replayed_shot_may_not_reemit(self):
        host, view = capture()
        again = view[1].copy()
        again[2] = 0
        view.insert(2, again)
        self.assertTrue(check(host, view)['passed'])
        again[21] += 1
        self.assertIn('replay event', self.errors(host, view))
        again[21] -= 1
        again[4] += 1
        self.assertIn('replay input mismatch', self.errors(host, view))
        again[4] -= 1
        view[1], view[2] = view[2], view[1]
        self.assertIn('replay before first prediction', self.errors(host, view))

    def test_cooldown_sign_is_not_a_clean_result(self):
        host, view = capture()
        host[2][11] = 1
        report = check(host, view)
        self.assertTrue(report['firstPassMatched'])
        self.assertFalse(report['passed'])
        self.assertFalse(report['cooldownsAligned'])
        self.assertEqual(report['bursts'][0]['cooldownSignDifferences'], [6332])

    def test_real_shots_required(self):
        host, view = capture(presses=[False] * 7)
        self.assertIn('no host shots', self.errors(host, view, minimum_bursts=7))
        self.assertIn('burst pattern mismatch', self.errors(host, view, field_sequence=True))
        host, view = capture(presses=[False] + [True] * 6)
        self.assertTrue(check(host, view, field_sequence=True)['passed'])
        host, view = capture(presses=[True] * 7)
        self.assertIn('burst pattern mismatch', self.errors(host, view, field_sequence=True))
        host, view = capture(gun=45)
        self.assertTrue(check(host, view, field_sequence=True)['passed'])
        host, view = capture(gun=77, presses=[True] * 2)
        self.assertIn('burst pattern mismatch', self.errors(host, view, field_sequence=True))

    def test_duplicate_event_and_late_release(self):
        host, view = capture()
        view[2][21] += 1
        self.assertIn('attack mismatch', self.errors(host, view))
        view[2][21] -= 1
        view[3][5] |= 1
        self.assertIn('attack state mismatch', self.errors(host, view))
        view[3][5] = 0
        view[-1][20] += 1
        self.assertIn('idle event', self.errors(host, view))

    def test_interleaved_and_duplicate_subcommand(self):
        host, view = capture(ticks=51)
        other = host[1].copy()
        other[2] = 45
        rows = host[:2] + [other] + host[2:]
        self.assertIn('interleaved server commands', self.errors(rows, view))
        self.assertIn('duration or split mismatch', self.errors(host[:2]+host[1:], view))
        view[1][6] -= 1
        self.assertIn('client clip at attack start', self.errors(host, view))

    def test_no_tail_beyond_capture_or_empty_seed(self):
        host, view = capture()
        self.assertIn('incomplete press or release', self.errors(host[:-2], view))
        self.assertIn('missing first prediction', self.errors(host, view[:-2]))
        host[2][1] = view[2][1] = 0
        self.assertIn('missing or out-of-order prediction', self.errors(host, view))

    def test_paired_substeps(self):
        for ms in (51, 72, 101, 201, 255):
            with self.subTest(ms=ms):
                host, view = capture(ticks=ms)
                parts = split_command(ms)
                steps = [view[1].copy() for _ in parts]
                for i, row in enumerate(steps):
                    row[4] = parts[i]
                    if i:
                        row[6], row[16] = 199, 0
                repeats = [row.copy() for row in steps]
                for row in repeats:
                    row[2] = 0
                full = view[:1] + steps + repeats + view[2:]
                result = check(host, full)
                self.assertTrue(result['passed'], result)
                self.assertEqual(result['splitCommands'], 1)
                self.assertEqual(result['firstRows'], len(steps) + len(view) - 1)
                self.assertEqual(result['bursts'][0]['presented'], 1)
                repeats[-1][16] = 1
                self.assertIn('replay changed shot or clip', self.errors(host, full))
                repeats[-1][16] = 0
                self.assertIn('incomplete split replay',
                              self.errors(host, view[:1]+steps+repeats[:-1]+view[2:]))
                steps[0][7] = steps[1][6] = 200
                steps[0][16], steps[1][16] = 0, 1
                steps[0][20] = steps[0][21] = 0
                report = check(host, view[:1]+steps+view[2:])
                self.assertEqual(report['bursts'][0]['mismatches'], [6331])
                self.assertEqual([e['part'] for e in report['errors']
                                  if e['reason'] == 'attack mismatch'], [0, 1])

    def test_rejects_impossible_split_shapes(self):
        host, view = capture(ticks=72)
        a, b = view[1].copy(), view[1].copy()
        a[4] = b[4] = 36
        b[6], b[16] = 199, 0
        rows = view[:1]+[a, b]+view[2:]
        self.assertTrue(check(host, rows)['passed'])
        gap = b.copy()
        gap[2] = 0
        self.assertIn('ambiguous seed', self.errors(host, rows[:2]+[gap]+rows[2:]))
        b[5] = 0
        self.assertIn('ambiguous seed', self.errors(host, rows))
        b[5] = 1
        for pair in ((24, 24), (26, 27), (51, 51)):
            host[1][3], host[2][3] = a[4], b[4] = pair
            self.assertIn('ambiguous seed', self.errors(host, rows))
            self.assertIn('duration or split mismatch', self.errors(host, rows))

    def test_local_shells_are_checked_at_each_discharge(self):
        for gun in (45, 77, 59, 76):
            rotary = gun in (59, 76)
            presses = [False] + [True] * 6 if rotary else [True]
            host, view = capture(gun=gun, presses=presses)
            row = next(i for i, sample in enumerate(view) if sample[16])
            with self.subTest(gun=gun):
                self.assertEqual(view[row][22], 2 if rotary else 1)
                self.assertTrue(check(host, view, field_sequence=True)['passed'])
                # Move the brass to the next frame, keeping final counts.
                view[row][22] = 0
                errors = self.errors(host, view, field_sequence=True)
                self.assertIn('local shell count', errors)
                view[row][22] = 2 if rotary else 1
                view[row][22] += 1
                self.assertIn('local shell count', self.errors(host, view, field_sequence=True))

    def test_replay_and_idle_cannot_emit_effects(self):
        for field in (22, 23):
            host, view = capture(gun=45)
            # A hit is optional. A penetrating shot may hit more than once.
            for row in view[1:]:
                row[23] = 3
            echo = view[1].copy()
            echo[2] = 0
            view.insert(2, echo)
            with self.subTest(field=field):
                self.assertTrue(check(host, view, field_sequence=True)['passed'])
                echo[field] += 1
                self.assertIn('replay effects', self.errors(host, view, field_sequence=True))
                echo[field] -= 1
                view[-1][field] += 1
                self.assertIn('idle effects', self.errors(host, view, field_sequence=True))
                view[-1][field] -= 1
                view[2] = view[-1].copy()
                view[2][2] = 0
                view[2][field] += 1
                self.assertIn('replay effects', self.errors(host, view, field_sequence=True))

    def test_no_impacts_during_dry_spin(self):
        host, view = capture(presses=[False] + [True] * 6)
        for row in view[1:]:
            row[23] = 1
        report = check(host, view, field_sequence=True)
        self.assertEqual([e['reason'] for e in report['errors']], ['impact without local shot'])
        self.assertFalse(report['firstPassMatched'])

    def test_effects_must_not_migrate_between_split_parts(self):
        host, view = capture(gun=77, ticks=72)
        left, right = view[1].copy(), view[1].copy()
        left[4] = right[4] = 36
        right[6], right[16] = 199, 0
        both = view[:1] + [left, right] + view[2:]
        self.assertTrue(check(host, both, field_sequence=True)['passed'])
        left[22] = 0
        result = check(host, both, field_sequence=True)
        self.assertFalse(result['passed'])
        self.assertEqual([e['row'] for e in result['errors']
                          if e['reason'] == 'local shell count'], [1, 2])

    def test_rejects_bad_records(self):
        host, view = capture()
        valid = pack(SERVER, host)
        for b in (b'', valid[1:], valid[64:], valid[:64] * 6145):
            with self.assertRaises(ValueError):
                compare(b, pack(CLIENT, view), 59)
        for field, value in ((3, 1), (4, 256), (7, 201), (11, 0x7f800000), (16, 2)):
            with self.subTest(field=field), self.assertRaises(ValueError):
                _, bad = capture()
                bad[1][field] = value
                check(host, bad)

    def test_rejects_inventory_changes(self):
        host, view = capture()
        host[2][15] = 61
        self.assertIn('inventory discontinuity', self.errors(host, view))
        host[2][15] = 60
        host[3][9] -= 1
        self.assertIn('host shot after release', self.errors(host, view))


if __name__ == '__main__':
    unittest.main()
