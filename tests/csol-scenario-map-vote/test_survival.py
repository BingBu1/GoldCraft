# SPDX-License-Identifier: GPL-3.0-or-later
"""Resource-independent failures of the survival audit protocol and BSP reader."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

import survival


def lump(body):
    return struct.pack('<3i', 30, 124, len(body)) + bytes(112) + body


def stages():
    for vote, count in survival.ROUNDS.items():
        for number in range(1, count + 1):
            time = 120 if vote in (16076, 60204, 60205) else 180
            pairs = 0 if number == 1 else 1
            yield f'stage {vote} {number} {time} 1 1 2 0 0 1 0 1 2 0 7 - 2700 - 0 {pairs} 0'


EXE = None


class Audit(unittest.TestCase):
    def test_lump(self):
        row = b'{"classname" "zombiespawn" "id" "1"}\n'
        self.assertEqual(list(survival.entities(lump(row + b'\0'))),
                         [{'classname': 'zombiespawn', 'id': '1'}])
        for broken in (b'', lump(row)[:-1], lump(b'{}?'), lump(b'{{}}'), lump(b'{"x"}'),
                       lump(b'{"x" "1"'), lump(b'{}\0{}'), lump(b'{"x" "a\\"b"}')):
            with self.subTest(data=broken[-32:]), self.assertRaises(ValueError):
                list(survival.entities(broken))

    def test_report(self):
        data = list(stages())
        self.assertEqual(len(survival.parse('\n'.join(data))), 380)
        for malformed in [data[:-1], data + data[-1:], data[:1] + data, data[::-1]]:
            with self.assertRaises(ValueError):
                survival.parse('\n'.join(malformed))
        for column, invalid in [(0, 'row'), (1, '1'), (2, '0'), (3, '-1'), (4, '0'), (5, '0'),
                                (6, '0'), (7, '-1'), (8, '1'), (9, '2'), (11, '0'), (13, '1'),
                                (14, '-'), (15, '36'), (16, '2700,2700'), (18, '2'),
                                (19, '1'), (20, '1')]:
            tokens = data[0].split()
            tokens[column] = invalid
            with self.subTest(column=column), self.assertRaises(ValueError):
                survival.parse('\n'.join([' '.join(tokens), *data[1:]]))

    def test_point_input(self):
        if EXE is None:
            self.skipTest('Provide the compiled auditor to check native stdin handling')
        points = [f'{name} {n} 1 {n} 0' for name, (count, _, _) in survival.MAPS.items()
                  for n in range(1, count + 1)]
        with tempfile.TemporaryDirectory() as directory:
            for suffix in ['zs_trap 61', 'zs_trap 61 1 62 0 junk', 'zs_trap 61 1 60 0',
                           'zs_trap 61 1 65537 0', 'zs_trap 62 2 1 0', 'zs_trap 62 1 1 -1',
                           'zs_trap 60 1 63 0', 'other 1 1 1 0', '', None]:
                lines = points[:-1] if suffix is None else [*points, suffix]
                # Include a real empty line but no terminal newline after a truncated field.
                text = '\n'.join(lines) + ('\n' if suffix == '' else '')
                result = subprocess.run([str(EXE), directory], input=text, capture_output=True,
                                        text=True, timeout=10)
                with self.subTest(suffix=suffix):
                    self.assertEqual(result.returncode, 1)
                    reason = 'spawn' if suffix is not None else 'incomplete monster points'
                    self.assertIn(reason, result.stderr)
                    self.assertFalse(result.stdout)


if __name__ == '__main__':
    EXE = Path(sys.argv.pop(1)).resolve(strict=True)
    unittest.main()
