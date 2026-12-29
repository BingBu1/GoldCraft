#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Generate the trusted, compiled-in first-install migration. Never run SQL here."""
from hashlib import sha256
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[2]
SQL = ROOT / 'native/csol/server/persistence/sql'


BASE = ('001_inventory.sql', '002_scenario_consumables.sql',
        '003_loot_coins.sql', '004_scenario_store.sql')
FIELDS = '005_scenario_fields.sql'
DEBIT = '002_coin_debit.sql'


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


def function_hash(script, name, tag):
    # pg_proc.prosrc stores exactly the text inside the dollar quotes.
    text = (SQL / script).read_text(encoding='utf-8-sig')
    marker = 'CREATE OR REPLACE FUNCTION goldcraft_inventory.' + name + '('
    if text.count(marker) != 1:
        raise ValueError('Unexpected function definition: ' + name)
    body = text.split(marker, 1)[1].split(' AS ' + tag, 1)[1].split(tag + ';', 1)[0]
    if not body.startswith('\n') or not body.endswith('\n'):
        raise ValueError('Unexpected function boundary: ' + name)
    return sha256(body.encode()).hexdigest()


def generate():
    # Keep the original 001..005 ordering. Only the local operator program
    # receives the subsequent debit migration and the known function identities.
    hashes = []
    for name, function, tag, original in (('Apply', 'apply', '$function$', BASE[0]),
                                           ('Wrapper', 'scenario_apply', '$sql$', BASE[3])):
        for label, script in (('Old', original), ('Current', DEBIT)):
            value = function_hash(script, function, tag)
            hashes.append(f'static constexpr char {label}{name}[] = "{value}";\n'.encode())
    return (embedded('CoinSchema', BASE) + embedded('CoinFields', (FIELDS,)) +
            embedded('CoinDebit', (DEBIT,)) + b''.join(hashes))


if __name__ == '__main__':
    file = Path(sys.argv[1]).absolute()
    if file.resolve() != file or not file.is_relative_to(ROOT / 'build') or file.name != 'coin_schema.inc':
        raise ValueError('Use a new workspace build directory with coin_schema.inc')
    with file.open('xb') as out:
        out.write(generate())
