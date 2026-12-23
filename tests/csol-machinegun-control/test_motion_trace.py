# SPDX-License-Identifier: GPL-3.0-or-later
"""Fault injection for the motion comparator. Uses no recorded gameplay or game assets."""
import struct
import unittest

from command_trace import CLIENT, SERVER, as_float
from motion_trace import FIELDS, VECTOR, WIRE, direction, signed_bits, single, verify_motion
from test_command_trace import capture, pack


# Artificial input. The live runner requires the separately pinned game SDK.
TABLE = tuple(i * 37 + 13 for i in range(256))


def fixture(gun=45):
    host, view = capture(gun=gun, presses=[True] * 3)
    wire = [[i, c[1], 20, 0, 0, 0, 0, 0, 21, signed_bits(c[4] * .001), 0, 1] for i, c in enumerate(view)]
    events, vectors = [], []
    for c in view:
        if not c[16]:
            continue
        n = len(events)
        accuracy = single((.2, .40588236, .40588236)[n])
        spread, x, y = direction(TABLE, c[1], accuracy)
        sample = [n, gun, c[1], c[6], signed_bits(accuracy), int(n < 2),
                  signed_bits(220 if n else 0), 0, x, y]
        events.append(dict(zip(FIELDS, sample)))
        vectors.append(sample + [spread, 20, c[0], n + 1, 1, 1])
    return events, vectors, wire, host, view


def verify(events, vectors, wire, host, view, gun=45):
    return verify_motion(gun, events, pack(VECTOR, vectors), pack(WIRE, wire),
                         pack(SERVER, host), pack(CLIENT, view), TABLE)


class MotionTests(unittest.TestCase):
    def test_variants_and_input_stages(self):
        for gun in (45, 77):
            result = verify(*fixture(gun), gun=gun)
            self.assertTrue(result['passed'], result)
            self.assertEqual(result['poses']['server'], ['still', 'moving', 'air'])

    def test_single_bit_or_field_changes(self):
        for dataset, fields in [(0, ['i', 'g', 's', 'clip', 'ground', 'x', 'y']),
                                (1, [1, 2, 3, 5, 8, 9, 10, 11, 12, 13, 14, 15]),
                                (2, [1, 2, 8, 9, 10, 11]), (3, [1, 4, 9]), (4, [1, 2, 16, 20, 21, 22])]:
            for field in fields:
                with self.subTest(dataset=dataset, field=field):
                    data = fixture()
                    data[dataset][1][field] ^= 16 if dataset == 2 and field != 1 else 1
                    self.assertFalse(verify(*data)['passed'])

    def test_input_and_effective_accuracy_are_independent(self):
        for gun in (45, 77):
            events, vectors, wire, host, view = fixture(gun)

            def checked(raw):
                return verify_motion(gun, events, pack(VECTOR, vectors), pack(WIRE, wire),
                                     pack(SERVER, host), pack(CLIENT, view), TABLE, accuracy_blob=raw)

            raw = [row[4] for row in vectors]
            self.assertFalse(verify(events, vectors, wire, host, view, gun)['incomingChecked'])
            self.assertTrue(checked(struct.pack('<3i', *raw))['passed'])
            raw[1] = signed_bits(.405)
            result = checked(struct.pack('<3i', *raw))
            self.assertTrue(result['passed'] and result['incomingChecked'])
            self.assertEqual(result['conversions'], [dict(index=1, incoming=raw[1], used=vectors[1][4])])
            for invalid in (raw[1] - 1, raw[1] + 1, signed_bits(.447), 0x7fc00000, 0):
                with self.subTest(gun=gun, value=invalid):
                    raw[1] = invalid
                    self.assertFalse(checked(struct.pack('<3i', *raw))['passed'])
            for invalid in (b'', bytes(8), bytes(13)):
                with self.assertRaises(ValueError):
                    checked(invalid)

    def test_quantized_but_internally_consistent_prediction(self):
        events, vectors, *rest = fixture()
        c = vectors[1]
        q = single(int(as_float(c[4]) * 1000) / 1000)
        c[4] = signed_bits(q)
        c[10], c[8], c[9] = direction(TABLE, c[2], q)
        result = verify(events, vectors, *rest)
        self.assertFalse(result['passed'])
        self.assertTrue(result['timing']['passed'])
        self.assertFalse(result['errors'])
        self.assertEqual([x['index'] for x in result['differences']], [1])

    def test_equal_wrong_directions_fail(self):
        events, vectors, *rest = fixture()
        events[1]['x'] = vectors[1][8] = 0
        result = verify(events, vectors, *rest)
        self.assertFalse(result['passed'])
        self.assertEqual({x['reason'] for x in result['errors']}, {'server direction', 'client direction'})

    def test_truncated_or_corrupt_rows(self):
        for i in (0, 1):
            data = fixture()
            data[i].pop()
            self.assertFalse(verify(*data)['passed'])
        for index, field, value in [(0, 'acc', 0x7f800000), (0, 'ground', 3), (0, 'x', None),
                                    (1, 12, -1), (1, 6, 0x7fc00000), (0, 'clip', 2**32)]:
            with self.subTest(field=field), self.assertRaises(ValueError):
                data = fixture()
                data[index][0][field] = value
                verify(*data)
        a, b, w, s, c = fixture()
        for v, wire in [(pack(VECTOR, b)[:-1], pack(WIRE, w)), (pack(VECTOR, b), pack(WIRE, w[:-1]))]:
            with self.assertRaises(ValueError):
                verify_motion(45, a, v, wire, pack(SERVER, s), pack(CLIENT, c), TABLE)

    def test_each_stage_belongs_to_its_entire_burst(self):
        events, vectors, wire, host, view = fixture()
        # Add a second shot on the second command of the first held interval.
        host[2][9] -= 1
        view[2][7] -= 1
        view[2][16] = 1
        for s, c in zip(host[3:], view[3:]):
            for k in (5, 9):
                s[k] -= 1
            for k in (6, 7):
                c[k] -= 1
        for c in view[2:]:
            for k in (20, 21, 22):
                c[k] += 1
        v = vectors[1].copy()
        v[2], v[6], v[12], v[13] = view[2][1], 0, 2, 1
        v[10], v[8], v[9] = direction(TABLE, v[2], as_float(v[4]))
        vectors.insert(1, v)
        for n, vector in enumerate(vectors):
            vector[0], vector[3] = n, 200 - n
        events = [dict(zip(FIELDS, r)) for r in vectors]
        self.assertTrue(verify(events, vectors, wire, host, view)['passed'])
        v[13] = 2
        self.assertFalse(verify(events, vectors, wire, host, view)['passed'])

    def test_equal_fabricated_accuracy_fails(self):
        for n, a in ((0, .40588236), (1, .2), (2, .4), (2, .405)):
            with self.subTest(shot=n, accuracy=a):
                events, vectors, *rest = fixture()
                v = vectors[n]
                v[4] = signed_bits(a)
                v[10], v[8], v[9] = direction(TABLE, v[2], as_float(v[4]))
                events[n] = dict(zip(FIELDS, v))
                self.assertFalse(verify(events, vectors, *rest)['passed'])

    def test_invalid_snapshot_inputs(self):
        for field, value in ((2, 28), (8, 29), (9, signed_bits(.011)), (10, 1), (11, 0), (4, 0x7fc00000)):
            with self.subTest(field=field):
                data = fixture()
                data[2][0][field] = value
                self.assertFalse(verify(*data)['passed'])

    def test_missing_fast_ground_or_jump(self):
        for role, field, replacement in [(0, 'vx', 0), (1, 6, signed_bits(140))]:
            data = fixture()
            data[role][1][field] = replacement
            self.assertFalse(verify(*data)['passed'])
        for vector in (False, True):
            events, vectors, *rest = fixture()
            if vector:
                vectors[2][5] = 1
            else:
                events[2]['ground'] = 1
            self.assertFalse(verify(events, vectors, *rest)['passed'])


if __name__ == '__main__':
    unittest.main()
