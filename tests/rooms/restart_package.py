#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Verify the actual R16b EXE, its game-only delta and the six inherited download inventories."""
import argparse
import csv
import hashlib
import json
from pathlib import Path

import admission_package
import managed
import restart_update as release
from package import MANIFEST, MP, digest
from soul_update import check, read


def check_content(rows, required, original, sealed, delta):
    installed = rows | required
    new = 'cs/launcher-public/blobs/'+sealed['resourceClient']+'/GoldCraft.dll'
    old = 'cs/launcher-public/blobs/'+release.OLD_CLIENT+'/GoldCraft.dll'
    changed = {MANIFEST, new}
    check(new not in original and old in original and
          set(installed) == (set(original) | {new}) - (set() if delta else {old}) and
          set(sealed['changes']) == changed <= rows.keys(), 'Wrong active or retired client')
    check(not any(k.startswith('cs/launcher-public/parts/') or k == 'cs/launcher-public/app.json'
                  for k in installed), 'Unexpected launcher')
    for key in installed.keys() - changed:
        check(all(installed[key][k] == original[key][k] for k in ('sha256', 'bytes')),
              'Unexpected game or server change')
    previous = {release.GAME}
    if not delta:
        previous.update(original[MANIFEST]['priorSha256'])
    check(set(rows[MANIFEST]['priorSha256']) == previous and not rows[new]['priorSha256'] and
          rows[new]['sha256'] == sealed['resourceClient'] and sealed['ui'] == release.UI and
          installed[MP]['sha256'] == sealed['server'] == release.warehouse.SERVER and sealed['fastdl'] == 0,
          'Wrong predecessor or native artifacts')


def verify(app, build, previous, scratch):
    result = admission_package.verify(app, build, previous, scratch, base=release.BASE,
                                      target=release.RELEASE, check_content=check_content, delta_count=2)
    path = build/'CS-R14/update-manifest.json'
    check(digest(path) == read(build/'verified.json')['manifest'], 'Wrong table reference')
    doc = read(path)
    installed = {item['path']: item for item in doc['files'] + doc['requiredBaseline']}
    tables = {} if result['delta'] else release.TABLES
    check({p.name for p in build.glob('FastDL-*.csv')} ==
          {f'FastDL-{key}-to-R16b.csv' for key in tables}, 'Missing or unexpected FastDL table')
    inventory = hashlib.sha256()
    counts = {}
    for label, count in sorted(tables.items()):
        table = build/f'FastDL-{label}-to-R16b.csv'
        check(table.resolve() == table, 'Unexpected table path')
        with table.open(encoding='utf-8-sig', newline='') as f:
            header, *rows = csv.reader(f)
        check(header[-1] == 'R16b SHA-256' and len({r[0].casefold() for r in rows}) == len(rows) == count+29,
              'Invalid FastDL report')
        for rel, full, size, sha in rows:
            check('cs/cstrike/'+rel == full and not full.lower().endswith(('.exe', '.dll', '.amxx')) and
                  (str(installed[full]['bytes']), installed[full]['sha256']) == (size, sha), 'Wrong download')
        prior = table.read_bytes().replace(b'R16b SHA-256', b'R16a SHA-256', 1)
        inventory.update(hashlib.sha256(prior).digest())
        counts[label] = len(rows)
    check(not tables or inventory.hexdigest() == release.TABLE_DIGEST, 'Changed FastDL body')
    return dict(result, tables=counts)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('app', 'build', 'previous', 'scratch'):
        parser.add_argument('--'+name, type=lambda x: Path(x).absolute(), required=True)
    print(json.dumps(verify(**vars(parser.parse_args()))))
