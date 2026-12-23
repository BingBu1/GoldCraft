# SPDX-License-Identifier: GPL-3.0-or-later
"""Offline tests for the diagnostic snapshot alignment, independent of gameplay."""
import json
import unittest
from pathlib import Path
from tempfile import TemporaryDirectory

from command_trace import CLIENT, SERVER
from release_trace import align, inspect, inspect_capture
from test_command_trace import capture, pack


def sample_run(gun=59, early=False):
    host, view = capture(gun=gun, presses=[False] + [True] * 6)
    samples = []
    for i in range(7):
        start = i * 6
        for label, pos, authority in [('before', start, start),
                                      ('release', start+1 if early else start+3, start+3),
                                      ('settled', start+5+int(i == 6), start+5)]:
            row = view[pos]
            samples.append(dict(
                label=f'{gun}-round{i}-{label}',
                gun=dict(id=gun, commands=101+pos, predictedClip=row[7],
                         predictedShots=row[20], localEvents=row[21], shells=row[22], impacts=row[23]),
                host=dict(current=1, weapon=gun, ent=60, clip=host[authority][9],
                          buttons=0, attackFrames=(i + int(label != 'before')) * 2)))
    return host, view, samples


def run(data):
    host, view, samples = data
    gun = host[0][2]
    return inspect(pack(SERVER, host), pack(CLIENT, view), gun, samples)


class ReleaseCases(unittest.TestCase):
    def test_capture_counts(self):
        host, view, samples = sample_run()
        with TemporaryDirectory() as home:
            folder = Path(home)
            trace = folder / 'trace-59'
            trace.mkdir()
            (folder / 'status.json').write_text(json.dumps(dict(samples=samples)))
            (trace / 'server.bin').write_bytes(pack(SERVER, host))
            (trace / 'client.bin').write_bytes(pack(CLIENT, view))
            stats = dict(active=0, invalid=0, overflow=0, localOverflow=0, rawOverflow=0,
                         written=len(host) * 16, rows=len(host), localRows=len(view))
            record = trace / 'stats.json'
            record.write_text(json.dumps(stats))
            self.assertTrue(inspect_capture(folder, 59)['passed'])
            for k in stats:
                record.write_text(json.dumps({**stats, k: stats[k]+1}))
                with self.subTest(k=k), self.assertRaises(ValueError):
                    inspect_capture(folder, 59)

    def test_complete(self):
        for gun in (59, 76):
            report = run(sample_run(gun))
            self.assertTrue(report['passed'], report)
            self.assertEqual(report['offset'], 100)
            self.assertTrue(all(r['tailMatched'] for r in report['rounds']))

    def test_held_snapshot_is_not_a_release(self):
        data = sample_run(early=True)
        result = run(data)
        self.assertFalse(result['passed'])
        self.assertTrue(result['predictionMatched'])
        self.assertTrue(all(r['tailMatched'] and r['held'] for r in result['rounds']))

    def test_last_shot_after_sample_before_release(self):
        host, view, samples = sample_run(early=True)
        # Move the actual shot to the final held command on both sides.
        host[7][9] = host[8][5] = 200
        view[7][7] = view[8][6] = 200
        view[7][16], view[8][16] = 0, 1
        view[7][20:] = view[6][20:]
        samples[4]['gun'].update(predictedClip=200, predictedShots=0, localEvents=0, shells=0)
        report = run((host, view, samples))
        self.assertFalse(report['passed'])
        self.assertTrue(report['predictionMatched'])
        self.assertEqual(report['rounds'][1]['laterShots'], [view[8][1]])
        self.assertTrue(report['rounds'][1]['tailMatched'])

    def test_wrong_clip_on_first_unpressed_command(self):
        host, view, samples = sample_run()
        view[9][7] += 1
        samples[4]['gun']['predictedClip'] += 1
        result = run((host, view, samples))
        self.assertFalse(result['passed'])
        self.assertFalse(result['rounds'][1]['tailMatched'])

    def test_first_shot_error_not_hidden_by_matching_tail(self):
        host, view, samples = sample_run()
        view[7][7] = view[8][6] = 200
        view[7][16], view[8][16] = 0, 1
        view[7][20:] = view[6][20:]
        result = run((host, view, samples))
        self.assertTrue(result['rounds'][1]['tailMatched'])
        self.assertFalse(result['predictionMatched'])
        self.assertFalse(result['passed'])

    def test_ambiguous_offset_and_bad_counts(self):
        _, view, _ = sample_run()
        for counters in ((10, 12), (0, 50), (1, 1), (1, 91), (True, 5), (3, 1)):
            with self.subTest(counters=counters), self.assertRaises(ValueError):
                align(view, counters)

    def test_replay_is_not_an_anchor(self):
        _, view, _ = sample_run()
        view[1][2] = 0
        self.assertEqual(align(view[:4], [14, 16]), 13)
        view[0][2] = 0
        with self.assertRaises(ValueError):
            align(view[:4], [14, 16])

    def test_samples_are_not_used_to_select_ammo(self):
        for field in ('localEvents', 'shells', 'predictedClip', 'predictedShots', 'impacts', 'id'):
            data = sample_run()
            data[2][4]['gun'][field] += 1
            with self.subTest(field=field), self.assertRaises(ValueError):
                run(data)

    def test_missing_shuffled_or_stale(self):
        for edit in ('missing', 'repeated', 'order', 'stale', 'moved', 'other_entity', 'other_gun'):
            data = sample_run()
            samples = data[2]
            if edit == 'missing':
                del samples[4]
            elif edit == 'repeated':
                samples.append(samples[-1])
            elif edit == 'order':
                samples[4], samples[5] = samples[5], samples[4]
            elif edit == 'stale':
                samples[4]['gun']['commands'] = samples[3]['gun']['commands']
            elif edit == 'moved':
                samples[-1]['gun']['commands'] += 80
            elif edit == 'other_entity':
                samples[4]['host']['ent'] += 1
            else:
                data[1][5][3] = 76
            with self.subTest(edit=edit), self.assertRaises(ValueError):
                run(data)


if __name__ == '__main__':
    unittest.main()
