#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build a throwaway, game-free admission corpus with a captured GCI2 size distribution."""
import argparse
import hashlib
import json
from pathlib import Path
from statistics import median
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[2]


def prepare(source, out):
    out = out.absolute()
    if out.resolve() != out or not out.is_relative_to(ROOT / 'build') or out.exists():
        raise ValueError('Use a new directory in the workspace build folder')
    raw = source.read_bytes()
    if not raw.startswith(b'GCI\x02'):
        raise ValueError('Expected a committed GCI2 catalog')
    entries = []
    cursor = 4
    total = 0
    while cursor < len(raw):
        flag, length = raw[cursor:cursor + 2]
        cursor += 2 + length
        size, key = struct.unpack_from('<I32s', raw, cursor)
        cursor += 36
        total += size
        if flag > 1 or not length or not 0 < size <= 64 * 1024**2 or total > 4 * 1024**3 or len(entries) >= 16384:
            raise ValueError('Invalid bounded catalog')
        entries.append((flag, size, key))
    if not any(item[0] for item in entries) or all(item[0] for item in entries):
        raise ValueError('A mixture of native files and short objects is required')
    out.mkdir()
    for folder in ['game/models', 'cache', 'cstrike_downloads']:
        (out / folder).mkdir(parents=True)
    # No original file names, paths or bodies. Keep repeated content, file
    # sizes, distribution and previous overlay hints. The real SHA reader
    # must read each distinct body before its first verified commit.
    index = bytearray(raw[:4])
    lines = []
    slots = {}
    for i, (flag, size, key) in enumerate(entries):
        name = f'models/replay_{i:05d}.mdl'
        data = (key * ((size + 31) // 32))[:size]
        digest = hashlib.sha256(data).digest()
        if flag:
            slot = digest.hex()[:8]
            if slot in slots and slots[slot] != digest:
                raise ValueError('Synthetic prefix collision. Use a different fixture.')
            if slot not in slots:
                (out / 'cache' / (slot + '.mdl')).write_bytes(data)
                slots[slot] = digest
        else:
            (out / 'game' / name).write_bytes(data)
        index.extend(bytes((flag, len(name))) + name.encode() + struct.pack('<I32s', size, digest))
        lines.append(f'"{name}" {size} {digest.hex()} {flag}\n')
    (out / 'cache/index.bin').write_bytes(index)
    (out / 'manifest.txt').write_text(''.join(lines), encoding='ascii')
    print(len(entries), 'files,', sum(x[0] for x in entries), 'bound,', total, 'bytes')


def compare(before, after, filesystem, corpus, output, rounds=5):
    if not __debug__ or not 3 <= rounds <= 15:
        raise ValueError('Use assertions and 3 to 15 paired rounds')
    for p in (before, after, corpus, output):
        if p.absolute() != p.resolve() or not p.resolve().is_relative_to(ROOT/'build'):
            raise ValueError('Use plain workspace build paths')
    output = output.absolute()
    output.mkdir()
    manifest = corpus/'manifest.txt'
    shape = manifest.read_text('ascii').splitlines()
    files = len(shape)
    bound = sum(line.endswith(' 1') for line in shape)
    keys = ('restart', 'reconnect', 'map-change', 'map-delta', 'map-return')
    sources = {'baseline': before, 'candidate': after, 'vfs': filesystem, 'manifest': manifest,
               'catalog': corpus/'cache/index.bin'}

    def hashes():
        return {key: hashlib.sha256(path.read_bytes()).hexdigest() for key, path in sources.items()}

    initial = hashes()
    if initial['vfs'] != '07a432b6214c6ea5ea4a988d5c8384d3ab35a531b49fe71c354f3fed5ce9f316':
        raise ValueError('Use the matched x86 filesystem')
    result = []
    for index in range(rounds):
        order = ('candidate', 'baseline') if index % 2 else ('baseline', 'candidate')
        for which in order:
            with (output/f'{index}-{which}.log').open('xb') as stream:
                subprocess.run([sources[which].absolute(), filesystem.absolute(), corpus.absolute(),
                                'http://127.0.0.1:1/', 'replay'], cwd=output, stdin=subprocess.DEVNULL,
                               stdout=stream, stderr=subprocess.STDOUT, creationflags=subprocess.CREATE_NO_WINDOW,
                               check=True, timeout=300)
            lines = (output/f'{index}-{which}.log').read_text('utf8').splitlines()
            rows = [json.loads(line) for line in lines if line.startswith('{')]
            assert lines[-1].startswith('PASS replay ') and tuple(row['run'] for row in rows) == keys
            assert all(row['hashedBytes'] == 0 for row in rows[1:])
            assert rows[0]['hashedBytes'] > 0 or rows[0].get('persisted', 0) > 0
            if which == 'candidate':
                assert all(row['openCalls'] == files for row in rows[:3])
                assert all(row['openCalls'] == files + min(32, bound) for row in rows[3:])
                assert all(row['leased'] == bound and row['cacheOpenCalls'] == bound for row in rows[:2])
            assert hashes() == initial
            result.append(dict(index=index, version=which, rows=rows))
            print(index, which, [row['elapsedMs'] for row in rows], flush=True)
    summary = {}
    for which in ('baseline', 'candidate'):
        runs = [run['rows'] for run in result if run['version'] == which]
        summary[which] = {key: {field: median(row[i][field] for row in runs)
                                for field in runs[0][i] if field != 'run'} for i, key in enumerate(keys)}
        summary[which]['worstPumpMs'] = max(row['pumpMaxMs'] for run in runs for row in run)
    report = dict(rounds=rounds, sources=initial, files=files, bound=bound, hostHz=31,
                  bytes=sum(int(line.split()[1]) for line in shape),
                  medians=summary, raw=result, boundary='x86 VFS and updater only, generated content, no game client')
    with (output/'result.json').open('x', encoding='utf8') as f:
        json.dump(report, f, indent=2)
    return report


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('catalog', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--compare', type=Path, nargs=4, metavar=('OLD', 'NEW', 'FILESYSTEM', 'RESULTS'))
    args = parser.parse_args()
    prepare(args.catalog, args.output)
    if args.compare:
        before, after, filesystem, output = args.compare
        compare(before, after, filesystem, args.output, output)
