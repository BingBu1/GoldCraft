#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Generate the trusted, compiled-in first-install migration. Never run SQL here."""
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[2]
SQL = ROOT / 'native/csol/server/persistence/sql'


BASE = ('001_inventory.sql', '002_scenario_consumables.sql',
        '003_loot_coins.sql', '004_scenario_store.sql')
FIELDS = '005_scenario_fields.sql'


def embedded(symbol, scripts):
    bodies = []
    for name in scripts:
        raw = (SQL / name).read_text(encoding='utf-8-sig')
        if raw.count('\nBEGIN;\n') != 1 or raw.count('\nCOMMIT;\n') != 1:
            raise ValueError(f'Unexpected transaction boundary in {name}')
        bodies.append(raw.split('\nBEGIN;\n', 1)[1].split('\nCOMMIT;\n', 1)[0])
    sql = '\n'.join(bodies)
    if ')GC_MIGRATION"' in sql or 'CREATE ROLE' in sql or 'CREATE DATABASE' in sql:
        raise ValueError('Unexpected migration content')
    return ('static constexpr char ' + symbol + '[] = R"GC_MIGRATION(\n' + sql + '\n)GC_MIGRATION";\n').encode()


def generate():
    return embedded('CoinSchema', BASE) + embedded('CoinFields', (FIELDS,))


if __name__ == '__main__':
    file = Path(sys.argv[1]).absolute()
    if file.resolve() != file or not file.is_relative_to(ROOT / 'build') or file.name != 'coin_schema.inc':
        raise ValueError('Use a new workspace build directory with coin_schema.inc')
    with file.open('xb') as out:
        out.write(generate())
