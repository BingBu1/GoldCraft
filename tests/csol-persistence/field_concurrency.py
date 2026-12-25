#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Queue four real cold starts on a disposable PG18 ledger, then add two fields."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import re
import subprocess
import time
import uuid

ROOT = Path(__file__).resolve().parents[2]
HEADER = ROOT / 'native/csol/server/persistence/scenario_fields.hpp'
DATABASE = 'goldcraft_persistence_test'


def statement(ledger):
    """Exercise the real statement, including the order of its function calls."""
    text = HEADER.read_text('utf8')
    query = ''.join(re.findall(r'"([^"\n]+)"', text.split('VerifyFields[] =', 1)[1].split(';', 1)[0]))
    manifest = ''.join(re.findall(r'"([^"\n]+)"', text.split('ScenarioFields[] =', 1)[1].split(';', 1)[0]))
    if not re.fullmatch(r'\{[a-z0-9_.,]+\}', manifest) or not query.startswith('SELECT CASE WHEN '):
        raise ValueError('Update the test to match the compiled manifest')
    return query.replace('$1', "'" + str(uuid.UUID(ledger)) + "'").replace('$3', 'true'), manifest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--psql', type=Path, required=True)
    parser.add_argument('--port', type=int, required=True)
    parser.add_argument('--confirm-isolated-test-database', action='store_true', required=True)
    args = parser.parse_args()
    psql = args.psql.resolve(strict=True)
    if not psql.is_relative_to(ROOT / '.tools') or not 1024 <= args.port <= 65535:
        raise ValueError('Use a workspace client and a separate test server')
    cmd = [str(psql), '-X', '-w', '-Atq', '-v', 'ON_ERROR_STOP=1', '-h', '127.0.0.1',
           '-p', str(args.port), '-U', 'postgres', '-d', DATABASE]

    def sql(query):
        p = subprocess.run(cmd, input=query, text=True, capture_output=True, timeout=45)
        if p.returncode:
            raise RuntimeError('Test database operation failed')
        return p.stdout.strip()

    if sql("SELECT current_database(),inet_server_addr(),current_setting('server_version_num')::int>=180000;") != (
            DATABASE + '|127.0.0.1|t'):
        raise ValueError('Expected isolated PostgreSQL 18 test database')
    if sql("SELECT count(*) FROM pg_attribute WHERE attrelid='goldcraft_inventory.schema_version'::regclass "
           "AND attname='mp_fields' AND NOT attisdropped;") != '0':
        raise ValueError('Use a fresh isolated database with 001..005 installed and no game startup')
    check, fields = statement(sql("SELECT goldcraft_inventory.scenario_ledger();"))

    def wave(manifest):
        query = check.replace('$2', "'" + manifest + "'")
        job = ("BEGIN; SET LOCAL lock_timeout='24s'; SET LOCAL statement_timeout='30s'; "
               'SET LOCAL ROLE bingsang_coins_game; ' + query + '; COMMIT;')
        with ThreadPoolExecutor(max_workers=4) as pool, subprocess.Popen(
                cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True) as owner:
            try:
                owner.stdin.write("BEGIN; SELECT pg_advisory_xact_lock(18241922,135); SELECT 'held';\n")
                owner.stdin.flush()
                if owner.stdout.readline().strip() or owner.stdout.readline().strip() != 'held':
                    raise RuntimeError('Could not hold the cold-start lock')
                peers = [pool.submit(sql, job) for _ in range(4)]
                end = time.monotonic() + 18
                while time.monotonic() < end:
                    waiting = sql("SELECT count(*) FROM pg_locks WHERE locktype='advisory' AND classid=18241922 "
                                  "AND objid=135 AND NOT granted AND database=(SELECT oid FROM pg_database "
                                  "WHERE datname=current_database());")
                    if waiting == '4':
                        break
                    time.sleep(.05)
                else:
                    raise RuntimeError('The four starts did not overlap')
                reads = sql("SELECT count(*) FROM pg_locks WHERE relation='goldcraft_inventory.schema_version'::regclass "
                            "AND mode='AccessShareLock' AND granted AND pid<>pg_backend_pid();")
            finally:
                owner.communicate('COMMIT;\n', timeout=10)
            if reads != '0' or any(p.result() != 't' for p in peers):
                raise RuntimeError('A peer read the version table before serialization or failed to upgrade')
        if sql("SELECT mp_fields::text FROM goldcraft_inventory.schema_version;") != manifest:
            raise RuntimeError('Unexpected registry after concurrent starts')
        return len(peers)

    first = wave(fields)
    future = fields[:-1] + ',account.mp_fixture_a.int8,event.mp_fixture_b.bool}'
    second = wave(future)
    xid = sql("SELECT xmin FROM goldcraft_inventory.schema_version;")
    repeated = wave(future)
    if sql("SELECT xmin FROM goldcraft_inventory.schema_version;") != xid:
        raise RuntimeError('An unchanged manifest updated the registry')
    print(json.dumps(dict(initial=first, upgrade=second, unchanged=repeated, earlyReaders=0)))


if __name__ == '__main__':
    main()
