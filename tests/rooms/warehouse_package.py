#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Independently check each R16a installation path, including predecessor and FastDL data."""
import argparse
import csv
from dataclasses import replace
import json
from pathlib import Path

import admission_package
import managed
import warehouse_update as release
from package import MANIFEST, MP, digest
from soul_update import check, read


def check_content(rows, required, original, sealed, delta):
    installed = rows | required
    weapon = release.weapon
    combined = sealed.get('deltaBase') == weapon.BASE.name
    extra = {MANIFEST, release.blob(sealed['ui'])}
    current = release.blob(sealed['ui'])
    retired = release.blob(weapon.BASE.accepted[managed.UI] if combined else release.OLD_UI)
    media = set(installed) - set(original) - {current}
    check(retired in original and current not in original and
          not any(k.startswith('cs/launcher-public/parts/') or k == 'cs/launcher-public/app.json'
                  for k in installed), 'Wrong previous client or embedded launcher')
    if combined:
        extra.update({MP, *media})
        entries = sorted((name.removeprefix('cs/cstrike/'), installed[name]['sha256']) for name in media)
        check(len(entries) == 29 and all(k.startswith('cs/cstrike/') for k in media) and
              managed.sha(json.dumps(entries, separators=(',', ':')).encode()) == weapon.MEDIA and
              all(not rows[k]['priorSha256'] for k in media), 'Wrong weapon media')
    else:
        check(not media, 'Unexpected additional payload')
    expected = (set(original) | {current, *media}) - (set() if delta else {retired})
    check(set(installed) == expected and set(sealed['changes']) == extra <= rows.keys() and
          all((installed[k]['sha256'], installed[k]['bytes']) == (original[k]['sha256'], original[k]['bytes'])
              for k in expected - extra), 'Unexpected file change')
    for k in ({MP, MANIFEST} if combined else {MANIFEST}):
        accepted = {original[k]['sha256']}
        if not delta:
            accepted.update(original[k]['priorSha256'])
        check(set(rows[k]['priorSha256']) == accepted, 'Wrong rollback hashes')
    check(installed[MP]['sha256'] == sealed['server'] == release.SERVER and
          not rows[current]['priorSha256'] and rows[current]['sha256'] == sealed['ui'] and
          sealed['resourceClient'] == weapon.RESOURCE_CLIENT and
          sealed['fastdl'] == (0 if delta and not combined else 29), 'Wrong native artifacts')


def verify(app, build, previous, scratch):
    weapon = release.weapon
    combined = digest(previous) == weapon.PREVIOUS
    base = weapon.BASE if combined else release.BASE
    target = (replace(release.RELEASE, previous=weapon.PREVIOUS, base_sequence=base.sequence)
              if combined else release.RELEASE)
    result = admission_package.verify(app, build, previous, scratch, base=base, target=target,
                                      check_content=check_content, delta_count=32 if combined else 2)
    check(not combined or result['delta'], 'R15a needs the combined delta')
    doc = read(build/'CS-R14/update-manifest.json')
    check(digest(build/'CS-R14/update-manifest.json') == read(build/'verified.json')['manifest'],
          'FastDL input differs from the EXE')
    installed = {item['path']: item for item in doc['files'] + doc['requiredBaseline']}
    tables = {} if result['delta'] else dict(weapon.FASTDL)
    if combined or not result['delta']:
        tables['R15a'] = 0
    files = {f'FastDL-{label}-to-{target.label}.csv' for label in tables}
    check({p.name for p in build.glob('FastDL-*.csv')} == files, 'Extra or missing FastDL tables')
    counts = {}
    for label, count in tables.items():
        table = build/f'FastDL-{label}-to-{target.label}.csv'
        check(table.resolve() == table, 'Unexpected FastDL path')
        with table.open(encoding='utf-8-sig', newline='') as stream:
            header, *rows = csv.reader(stream)
        check(header[-1] == target.label+' SHA-256' and
              len({entry[0].casefold() for entry in rows}) == len(rows) == count + 29, 'Wrong FastDL table')
        for entry in rows:
            key = entry[1]
            check(key.startswith('cs/cstrike/') and not key.lower().endswith(('.exe', '.amxx', '.dll')) and
                  entry == [key[11:], key, str(installed[key]['bytes']), installed[key]['sha256']], 'Wrong media row')
        media = sorted((entry[0], entry[3]) for entry in rows[-29:])
        check(managed.sha(json.dumps(media, separators=(',', ':')).encode()) == weapon.MEDIA, 'Wrong weapon list')
        counts[label] = len(rows)
    return dict(result, tables=counts)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('app', 'build', 'previous', 'scratch'):
        parser.add_argument('--'+name, type=lambda x: Path(x).absolute(), required=True)
    print(json.dumps(verify(**vars(parser.parse_args()))))
