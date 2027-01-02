#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Make the offline player's allowlist from a verified pair of model directories."""
import argparse
import hashlib
from pathlib import Path
import re


def inventory(player):
    rows = {}
    for folder in player.iterdir():
        match = re.fullmatch(r'csol([1-9]\d{0,4})', folder.name)
        if not match:
            continue
        path = folder / (folder.name + '.mdl')
        if not path.is_file() or path.resolve() != path.absolute():
            raise ValueError(f'Expected a regular model in {folder}')
        with path.open('rb') as f:
            rows[int(match[1])] = (path.stat().st_size, hashlib.file_digest(f, 'sha256').hexdigest())
    return rows


def generate(old, new):
    if not old or old.keys() != new.keys():
        raise ValueError('The player sets differ or are empty')
    names = set()
    for number in sorted(old):
        size, digest = old[number]
        total, target = new[number]
        if not 244 < total < size <= 128 * 1024 * 1024:
            raise ValueError(f'Unexpected model sizes for csol{number}')
        for key in (digest, target):
            if key[:8] in names:
                raise ValueError('Short cache name conflict')
            names.add(key[:8])
        yield f'    {{{number}, {size}, {total}, "{digest}", "{target}"}},\n'


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('original', type=Path)
    parser.add_argument('compact', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    data = ''.join(generate(inventory(args.original), inventory(args.compact)))
    with args.output.open('x', encoding='ascii', newline='\n') as stream:
        stream.write(data)
