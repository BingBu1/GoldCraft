#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare compiled family state output with existing SHA-pinned original replays."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess

MP = "39f962f34816411e615f01e5279d914204f7fd07c5a5112b0b303acafe0308b2"

def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--exe', required=True, type=Path)
    ap.add_argument('--evidence', required=True, type=Path)
    ap.add_argument('--output', required=True, type=Path)
    a = ap.parse_args()
    paths = [a.evidence / name for name in (
        'b7-primary-replay-20261202.json', 'b1-b5-primary-replay-20261202.json',
        'b9-charge-original-replay-20261201.json')]
    b7, guns, knife = [json.loads(p.read_text('utf8')) for p in paths]
    assert b7['moduleSha256'] == guns['moduleSha256'] == knife['sample'] == MP
    assert b7['success'] and guns['success'] and not b7['failures'] and not guns['failures']
    failures, fields, cases = [], 0, 0
    def capture(flag):
        run = subprocess.run([str(a.exe.resolve()), flag], capture_output=True, text=True, timeout=30)
        assert run.returncode == 0, (run.stdout, run.stderr)
        return [line.split() for line in run.stdout.splitlines()]
    def compare(key, expected, actual):
        nonlocal fields, cases
        cases += 1
        fields += len(expected)
        if actual != expected:
            failures.append(dict(case=key, original=expected, host=actual))
    rows = capture('--original')
    assert len(rows) == len(b7['rows'])
    for source, row in zip(b7['rows'], rows):
        kind = source['kind']
        assert row[0] == kind
        if kind == 'P':
            actual_input = [int(row[1], 16), *map(int, row[2:8])]
            actual_result = [int(v, 16) for v in row[8:]]
        else:
            actual_input = list(map(int, row[1:4]))
            actual_result = [*map(int, row[4:7]), int(row[7], 16)]
        assert actual_input == source['input'], (actual_input, source['input'])
        compare([kind, source['input']], source['result'], actual_result)
    rows = capture('--original15')
    assert len(rows) == len(guns['rows'])
    for source, row in zip(guns['rows'], rows):
        assert row[0] == 'G' and int(row[1]) == source['family']
        actual_input = [int(row[2], 16), *map(int, row[3:9])]
        assert actual_input == source['input']
        compare([source['family'], source['input']], source['result'], [int(v, 16) for v in row[9:]])
    rows = capture('--original9')
    expected_rows = [r for r in knife['chargeResults'] if r['variant'] == 'balrog9']
    assert len(rows) == len(expected_rows)
    for source, row in zip(expected_rows, rows):
        assert row[0] == 'N' and list(map(int, row[1:4])) == [source['state'], source['now'], source['old']]
        expected = [source['nextState'], source['animations'][0][0] if source['animations'] else -1]
        for offset in ('0x134', '0x13c', '0x144'):
            expected += [source['clocks'][offset]['valueBits'], source['clocks'][offset]['deltaBits']]
        compare(['knife9', source['state'], source['now'], source['old']], expected,
                [*map(int, row[4:6]), *[int(v, 16) for v in row[6:]]])
    result = dict(success=not failures, cases=cases, comparedFields=fields, failures=failures,
                  executableSha256=hashlib.sha256(a.exe.read_bytes()).hexdigest(),
                  evidence={str(p): hashlib.sha256(p.read_bytes()).hexdigest() for p in paths},
                  boundary='Compiled state consumers and knife helper clocks; not complete weapon or gameplay')
    a.output.write_text(json.dumps(result, ensure_ascii=False, indent=2)+'\n', 'utf8')
    print(json.dumps(result, ensure_ascii=False))
    return bool(failures)

if __name__ == '__main__':
    raise SystemExit(main())
