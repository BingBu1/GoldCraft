#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the real account lock and both SQL entry points on a disposable PG18 cluster."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from contextlib import contextmanager
from hashlib import sha256
import argparse
import json
import os
import secrets
import shutil
import socket
import subprocess
import uuid

ROOT = Path(__file__).resolve().parents[2]
SQL = ROOT / 'native/csol/server/persistence/sql'
OLD = ['001_inventory.sql', '002_scenario_consumables.sql', '003_loot_coins.sql',
       '004_scenario_store.sql', '005_scenario_fields.sql']
MIGRATION = '002_coin_debit.sql'
GAME = 'bingsang_coins_game'
OWNER = 'bingsang_coins_owner'
DATABASE = 'bingsang_coins'
ACCOUNT = 76561197960265758
CASES = 16


def create(path, value):
    if path.resolve() != path or not path.is_relative_to(ROOT/'build'):
        raise ValueError('Private test file must stay in the workspace')
    with path.open('xb') as stream:
        stream.write(value.encode('utf-8'))


class Cluster:
    def __init__(self, tools, out):
        self.bin = tools.resolve()
        self.out = out.resolve()
        if (self.out != out.absolute() or not self.out.is_relative_to(ROOT/'build') or
                self.out.exists() or not self.bin.is_relative_to(ROOT/'.tools')):
            raise ValueError('Use a new local build directory and workspace PostgreSQL tools')
        self.out.mkdir()
        self.temp = self.out / 'private'
        self.temp.mkdir()
        self.data = self.temp / 'data'
        self.env = {k: v for k, v in os.environ.items()
                    if not k.upper().startswith(('PG', 'GOLDCRAFT_CSO_PERSISTENCE'))}
        self.env.update(TMP=str(self.temp), TEMP=str(self.temp), PGCONNECT_TIMEOUT='4',
                        PGCLIENTENCODING='UTF8', PGPASSFILE=str(self.temp/'admin.conf'))
        self.port = ''
        self.tools = {}
        for name in ('initdb', 'postgres', 'psql', 'pg_ctl'):
            path = self.bin/(name+'.exe')
            if path.resolve() != path:
                raise ValueError('Use workspace local tools')
            self.tools[name] = sha256(path.read_bytes()).hexdigest()

    def run(self, name, *args, data=None, game=False, fail=False, log=False, timeout=90):
        env = self.env.copy()
        if game:
            env['PGPASSFILE'] = str(self.temp/'game.conf')
        executable = self.bin/(name+'.exe')
        output = subprocess.DEVNULL if log else subprocess.PIPE
        p = subprocess.run([executable, *args], cwd=self.temp, env=env,
                           stdin=None if data is not None else subprocess.DEVNULL,
                           input=data, stdout=output, stderr=output, timeout=timeout,
                           creationflags=subprocess.CREATE_NO_WINDOW)
        if p.returncode and not fail:
            raise RuntimeError(name + ' failed ' + str(p.returncode))
        return p

    def control(self, action):
        assert self.data.resolve() == self.data == self.out/'private/data'
        args = ['-D', self.data, '-l', self.temp/'server.log', '-w', '-t', '40']
        if action in ('stop', 'restart'):
            args.extend(['-m', 'fast'])
        p = self.run('pg_ctl', *args, action, fail=action == 'status', log=True)
        return not p.returncode

    def sql(self, text, *, database=DATABASE, game=False, denied=False):
        p = self.run('psql', '-h', '127.0.0.1', '-p', self.port, '-X', '-w', '-A', '-t',
                     '-q', '-v', 'ON_ERROR_STOP=1', '-d', database,
                     '-U', GAME if game else 'postgres', data=text.encode('utf-8'),
                     game=game, fail=denied)
        if denied:
            assert p.returncode and b'permission denied' in p.stderr.lower()
        return p.stdout.decode('utf-8').strip()

    def initialize(self):
        with socket.socket() as channel:
            channel.bind(('127.0.0.1', 0))
            self.port = str(channel.getsockname()[1])
        seed = self.temp/'init.once'
        secret = secrets.token_hex(32)
        create(self.temp/'admin.conf', f'127.0.0.1:{self.port}:*:postgres:{secret}\n')
        create(seed, secret+'\n')
        try:
            self.run('initdb', '-D', self.data, '--pwfile='+str(seed), '-U', 'postgres',
                     '-E', 'UTF8', '--locale=C', '--auth=scram-sha-256', '--no-instructions')
        finally:
            seed.unlink()
        with (self.data/'postgresql.conf').open('a', encoding='utf-8') as config:
            config.write(f"\nlisten_addresses='127.0.0.1'\nport={self.port}\n"
                         "shared_buffers='24MB'\nmax_connections=32\nfsync=on\nsynchronous_commit=on\n"
                         "log_statement='none'\nlog_min_error_statement='panic'\nlog_min_messages='warning'\n")
        self.control('start')
        path = self.sql("SELECT current_setting('data_directory')", database='postgres')
        assert Path(path).resolve() == self.data
        self.create_roles()

    def create_roles(self):
        secret = secrets.token_hex(32)
        create(self.temp/'game.conf', f'127.0.0.1:{self.port}:*:{GAME}:{secret}\n')
        self.sql(f"""
            CREATE ROLE {OWNER} NOLOGIN;
            CREATE ROLE {GAME} LOGIN NOINHERIT PASSWORD '{secret}';
            CREATE DATABASE {DATABASE} WITH OWNER={OWNER} TEMPLATE=template0;
            CREATE DATABASE goldcraft_persistence_test WITH OWNER={OWNER} TEMPLATE=template0;
        """, database='postgres')
        self.sql(f'REVOKE CREATE,TEMPORARY ON DATABASE {DATABASE} FROM PUBLIC;')

    @contextmanager
    def running(self):
        try:
            self.initialize()
            yield self
        finally:
            if (self.data/'PG_VERSION').is_file():
                if self.control('status'):
                    self.control('stop')
                if self.control('status') or (self.data/'postmaster.pid').exists():
                    raise RuntimeError('Temporary server is still running')
            if (self.temp.resolve() != self.temp or self.temp != self.out/'private' or
                    not self.temp.is_relative_to(ROOT/'build')):
                raise RuntimeError('Refuse redirected scratch cleanup')
            shutil.rmtree(self.temp)

    def migrate(self, scripts, database=DATABASE):
        for name in scripts:
            self.sql(f'SET ROLE {OWNER};\n' + (SQL/name).read_text('utf-8-sig'), database=database)

    def game_directory(self):
        base = self.temp/'fixture'
        (base/'cs/cstrike').mkdir(parents=True)
        private = base/'.bingsang-coins'
        private.mkdir()
        create(base/'isolated-coin-test.marker', 'isolated\n')
        create(private/'pgpass.conf', (self.temp/'game.conf').read_text('utf-8'))
        create(private/'pg_service.conf',
               '[bingsang_coins]\nhost=127.0.0.1\nhostaddr=127.0.0.1\ndbname=bingsang_coins\n'
               'user=bingsang_coins_game\nsslmode=disable\ngssencmode=disable\n'
               f'require_auth=scram-sha-256\nport={self.port}\n')
        config = json.loads((SQL.parent/'config.example.json').read_text('utf-8-sig'))
        config.update(enabled=True, service=DATABASE, hostAddress='127.0.0.1',
                      ledger=self.sql('SELECT goldcraft_inventory.scenario_ledger()', game=True))
        create(private/'config.json', json.dumps(config))
        return base


def transactions(db):
    report = {'version': db.sql('SHOW server_version_num'), 'tools': db.tools,
              'migrationSha256': sha256((SQL/MIGRATION).read_bytes()).hexdigest()}
    assert int(report['version']) >= 180000
    legacy = 'goldcraft_persistence_test'
    db.migrate([OLD[0], MIGRATION, MIGRATION], legacy)
    assert db.sql("SELECT to_regprocedure('goldcraft_inventory.scenario_apply("
                  "uuid,uuid,bigint,smallint,text,bigint,uuid)') IS NULL", database=legacy) == 't'
    assert db.sql(f"""SELECT outcome FROM goldcraft_inventory.apply(
        (SELECT ledger FROM goldcraft_inventory.schema_version),gen_random_uuid(),
        {ACCOUNT},5::smallint,'',10,NULL)""", database=legacy) == 'insufficient'
    db.migrate(OLD[1:] + [MIGRATION, MIGRATION], legacy)
    db.sql((ROOT/'tests/csol-coin-store/scenario_items.sql').read_text('utf8'), database=legacy)
    report.update(genericRepeat=True, originalInventoryRegression=True)
    db.migrate(OLD)
    ledger = db.sql('SELECT goldcraft_inventory.scenario_ledger()', game=True)
    uuid.UUID(ledger)

    def apply(op, amount, event=None, ref=None, steam=ACCOUNT, asset='', ledger_id=ledger,
              entry='scenario_apply'):
        link = f"'{ref}'" if ref else 'NULL'
        return db.sql(f"""SELECT outcome,coins,revision,replayed FROM goldcraft_inventory.{entry}(
            '{ledger_id}','{event or uuid.uuid4()}',{steam},{op}::smallint,
            '{asset}',{amount},{link})""", game=True)

    assert apply(5, 10).startswith('invalid|')
    assert apply(1, 1000) == 'applied|1000|1|f'
    assert apply(1, 1001).startswith('invalid|')
    db.migrate([MIGRATION, MIGRATION])
    assert db.sql('SELECT goldcraft_inventory.scenario_ledger()', game=True) == ledger
    assert apply(0, 0) == 'applied|1000|1|f'
    report.update(packagedRepeat=True, initialBalancePreserved=True)
    denied = [
        'SELECT * FROM goldcraft_inventory.account',
        'SELECT * FROM goldcraft_inventory.event',
        'UPDATE goldcraft_inventory.account SET coins=1',
        "SELECT * FROM goldcraft_inventory.apply(NULL,NULL,0,5::smallint,'',1,NULL)",
        'CREATE TABLE goldcraft_inventory.unwanted(i int)',
    ]
    for statement in denied:
        db.sql(statement, game=True, denied=True)
    assert db.sql("""SELECT count(*) FROM pg_proc p
        WHERE p.pronamespace='goldcraft_inventory'::regnamespace
        AND p.proname IN ('apply','scenario_apply') AND p.prosecdef
        AND p.proowner='bingsang_coins_owner'::regrole AND p.proconfig=ARRAY['search_path=pg_catalog']
        AND NOT EXISTS (SELECT FROM aclexplode(coalesce(p.proacl,acldefault('f',p.proowner))) a
            WHERE a.grantee=0 AND a.privilege_type='EXECUTE')""") == '2'
    report.update(denied=len(denied), entryOwnersAndPublic=True)
    assert apply(1, 1001, entry='coin_apply').startswith('invalid|')
    assert apply(5, 1, entry='coin_apply').startswith('invalid|')
    assert apply(1, 1150, steam=ACCOUNT+2, asset='csol_item_258') == 'applied|1150|1|f'
    assert apply(1, 1151, steam=ACCOUNT+2).startswith('invalid|')
    assert apply(5, 1, ledger_id=uuid.uuid4()).startswith('wrong_ledger|')
    assert apply(5, 0).startswith('invalid|')
    assert apply(5, -1).startswith('invalid|')
    assert apply(5, 10, ref=uuid.uuid4()).startswith('invalid|')
    assert apply(5, 10, asset='csol_item_260').startswith('invalid|')
    assert apply(6, 10).startswith('invalid|')
    assert apply(6, 10, ref=uuid.uuid4()).startswith('invalid|')
    assert apply(6, 10, ref=uuid.uuid4(), asset='csol_item_259').startswith('invalid|')
    assert apply(6, 10, uuid.UUID(int=10), uuid.UUID(int=10)).startswith('invalid|')
    report.update(oldRollbackInterfaceUnchanged=True, enhancedCreditMax=1150,
                  malformedAndLedger=True)
    keys = [uuid.uuid4() for _ in range(CASES)]
    with ThreadPoolExecutor(max_workers=CASES) as workers:
        replies = list(workers.map(lambda key: apply(5, 120, event=key), keys))
        spent = [key for key, row in zip(keys, replies) if row.startswith('applied|')]
        poor = [key for key, row in zip(keys, replies) if row.startswith('insufficient|')]
        assert len(spent) == 8 and len(poor) == 8
        assert apply(0, 0) == 'applied|40|9|f'
        for key, reply in zip(keys, replies):
            assert apply(5, 120, event=key) == reply[:-1]+'t'
        assert apply(5, 119, event=spent[0]).startswith('conflict|')
        assert apply(5, 120, event=spent[0], steam=ACCOUNT+1).startswith('conflict|')
        assert apply(6, 120, ref=spent[0], steam=ACCOUNT+1).startswith('invalid|')
        assert apply(6, 119, ref=spent[0]).startswith('invalid|')
        assert apply(6, 120, ref=poor[0]).startswith('invalid|')
        item = uuid.uuid4()
        assert apply(3, 1, item, asset='csol_item_260') == 'applied|40|10|f'
        assert apply(6, 1, ref=item).startswith('invalid|')
        assert apply(4, 1, ref=spent[1], asset='csol_item_260').startswith('invalid|')
        assert apply(4, 1, ref=item, asset='csol_item_260') == 'applied|40|11|f'
        refunds = list(workers.map(lambda _: apply(6, 120, ref=spent[0]), range(CASES)))
        assert refunds.count('applied|160|12|f') == 1
        assert sum(s.startswith('invalid|') for s in refunds) == CASES-1
        reference = uuid.uuid4()
        refunds = list(workers.map(lambda _: apply(6, 120, reference, spent[1]), range(CASES)))
        assert refunds.count('applied|280|13|f') == 1
        assert refunds.count('applied|280|13|t') == CASES-1
        same = uuid.uuid4()
        debit = list(workers.map(lambda _: apply(5, 80, same), range(CASES)))
        assert debit.count('applied|200|14|f') == 1
        assert debit.count('applied|200|14|t') == CASES-1
        assert apply(0, 0) == 'applied|200|14|f'
        report.update(concurrent=CASES, charged=len(spent), insufficient=len(poor),
                      rejectedDuplicateRefunds=CASES-1, replayedRefunds=CASES-1,
                      replayedDebits=CASES-1, revision=14)
    db.control('restart')
    assert apply(0, 0) == 'applied|200|14|f'
    assert apply(6, 120, reference, spent[1]) == 'applied|280|13|t'
    assert apply(5, 120, poor[0]) == 'insufficient|40|9|t'
    assert apply(0, 0) == 'applied|200|14|f'
    db.migrate([MIGRATION])
    assert apply(0, 0) == 'applied|200|14|f'
    report.update(restart=True, finalBalance=200, migrationOverExistingDebits=True)
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pg-bin', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    args = parser.parse_args()
    if not __debug__:
        raise RuntimeError('Run with assertions enabled')
    cluster = Cluster(args.pg_bin, args.output)
    with cluster.running():
        report = transactions(cluster)
    report.update(stopped=True, removedPrivateCluster=True)
    create(cluster.out/'receipt.json', json.dumps(report, indent=2)+'\n')
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
