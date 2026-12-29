#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the issued R15 and current local setup programs against disposable PG18 clusters."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import subprocess
import sys
import time
import uuid

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT/'tests/csol-persistence'))
from coin_debit import ACCOUNT, Cluster, DATABASE, GAME, OLD, OWNER, create

R15 = '8714ad01e9c39db2ea6f601642aa4e62bd66fd5ca21191546e217d321454ec05'


def digest(file):
    return sha256(file.read_bytes()).hexdigest()


class SetupCluster(Cluster):
    def create_roles(self):
        # Both roles, the database and all private files must come from the EXE.
        self.base = self.temp/'server'
        (self.base/'cs/cstrike/dlls').mkdir(parents=True)
        for name in ('Start.cmd', 'server-settings.json', 'cs/hlds.exe', 'cs/swds.dll', 'cs/cstrike/dlls/mp.dll'):
            create(self.base/name, 'fixture')
        self.private = self.base/'.bingsang-coins'

    def setup(self, program, mode, code=0, *, auth=True):
        args = [program, mode, self.base]
        if mode != '--check':
            args += [self.port, 'postgres', '--admin-passfile']
        env = self.env.copy()
        if not auth:
            env.pop('PGPASSFILE')
        result = subprocess.run(args, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                creationflags=subprocess.CREATE_NO_WINDOW, env=env, cwd=self.base, timeout=60)
        if result.returncode != code:
            # Do not copy arbitrary database, account or credential content into receipts.
            states = [x for x in result.stdout.splitlines() if x.startswith(b'PostgreSQL SQLSTATE ')]
            raise RuntimeError(f'{mode}: expected {code}, got {result.returncode}, SQL states={states}')
        return result.stdout

    def register(self):
        create(self.temp/'game.conf', (self.private/'pgpass.conf').read_text('utf8'))
        self.ledger = self.sql('SELECT goldcraft_inventory.scenario_ledger()', game=True)
        uuid.UUID(self.ledger)

    def apply(self, op, amount, asset='', event=None, ref=None):
        link = f"'{ref}'" if ref else 'NULL'
        return self.sql(f"""SELECT outcome,coins,item_count,revision,replayed FROM goldcraft_inventory.scenario_apply(
            '{self.ledger}','{event or uuid.uuid4()}',{ACCOUNT},{op}::smallint,'{asset}',{amount},{link})""", game=True)

    def snapshot(self):
        # Compare complete rows, including IDs, timestamps, quantities and revisions.
        rows = [self.sql(f'SELECT to_jsonb(t) FROM goldcraft_inventory.{table} t ORDER BY 1')
                for table in ('account', 'item', 'event', 'asset', 'schema_version')]
        files = {p.name: digest(p) for p in self.private.iterdir() if p.is_file()}
        return rows, files


def upgrade(db, prior, current):
    db.setup(prior, '--init')
    db.register()
    assert db.apply(1, 557) == 'applied|557|0|1|f'
    for i in range(10):
        assert db.apply(3, 1, 'csol_item_258') == f'applied|557|{9-i}|{2+i}|f'
    assert db.apply(5, 40).startswith('invalid|')
    assert db.sql('SELECT count(*) FROM goldcraft_inventory.event') == '11'
    before = db.snapshot()
    db.setup(prior, '--check')
    db.setup(current, '--check', 2, auth=False)
    db.setup(current, '--upgrade', 1, auth=False)
    assert db.snapshot() == before
    # Another room is still on this ledger. No forced disconnect or silent change.
    args = [db.bin/'psql.exe', '-h', '127.0.0.1', '-p', db.port, '-X', '-w', '-d', DATABASE, '-U', GAME]
    with subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                          creationflags=subprocess.CREATE_NO_WINDOW, env={**db.env, 'PGPASSFILE': str(db.temp/'game.conf')},
                          cwd=db.temp) as peer:
        try:
            until = time.monotonic() + 10
            while db.sql(f"SELECT count(*) FROM pg_stat_activity WHERE usename='{GAME}'") != '1':
                assert peer.poll() is None and time.monotonic() < until
                time.sleep(.05)
            assert b'Stop all servers' in db.setup(current, '--upgrade', 1)
            assert peer.poll() is None
        finally:
            peer.communicate(input=b'\\q\n', timeout=15)
    db.setup(current, '--check', 2)
    assert db.snapshot() == before
    db.setup(current, '--upgrade')
    db.setup(current, '--check', auth=False)
    db.setup(current, '--init', auth=False)
    db.setup(current, '--upgrade', auth=False)
    assert db.snapshot() == before
    assert db.apply(0, 0, 'csol_item_258') == 'applied|557|0|11|f'
    debit, refund = uuid.uuid4(), uuid.uuid4()
    assert db.apply(5, 40, event=debit) == 'applied|517|0|12|f'
    assert db.apply(5, 40, event=debit) == 'applied|517|0|12|t'
    assert db.apply(6, 40, event=refund, ref=debit) == 'applied|557|0|13|f'
    assert db.apply(6, 40, event=refund, ref=debit) == 'applied|557|0|13|t'
    assert db.apply(6, 40, ref=debit).startswith('invalid|557|')
    assert db.apply(5, 558).startswith('insufficient|557|')
    assert db.apply(0, 0) == 'applied|557|0|13|f'
    db.sql('SELECT * FROM goldcraft_inventory.account', game=True, denied=True)
    db.sql('UPDATE goldcraft_inventory.account SET coins=0', game=True, denied=True)
    db.setup(prior, '--check')  # Original game file rollback is still supported.
    original = db.snapshot()
    db.migrate([OLD[3]])  # A known legacy wrapper over the new ledger must be repaired.
    db.setup(current, '--check', 2)
    db.setup(current, '--upgrade')
    db.sql(f'SET ROLE {OWNER}; DROP INDEX goldcraft_inventory.one_coin_refund_per_debit')
    db.setup(current, '--check', 2)
    db.setup(current, '--upgrade')
    db.setup(current, '--check')
    assert db.snapshot() == original
    db.sql(f"""SET ROLE {OWNER}; DROP INDEX goldcraft_inventory.one_coin_refund_per_debit;
        CREATE INDEX one_coin_refund_per_debit ON goldcraft_inventory.event(asset)""")
    db.setup(current, '--check', 1)
    db.setup(current, '--upgrade', 1)
    db.sql(f'SET ROLE {OWNER}; DROP INDEX goldcraft_inventory.one_coin_refund_per_debit')
    db.setup(current, '--upgrade')
    db.sql(f"""SET ROLE {OWNER};
        ALTER FUNCTION goldcraft_inventory.apply(uuid,uuid,bigint,smallint,text,bigint,uuid)
        SET search_path=pg_catalog,pg_temp""")
    db.setup(current, '--check', 1)
    db.setup(current, '--upgrade', 1)
    assert db.snapshot() == original
    return dict(legacyCredit=557, legacyDebit='invalid', originalEvents=11, depletedItem=0, preservedRowsAndFiles=True,
                missingAdminRejected=True, activePeerPreserved=True, doubleRun=True, debit=40, afterDebit=517,
                afterRefund=557, idempotent=True, deniedDirectAccess=True, recoveredKnownMixedVersions=True,
                unknownSchemaRefused=True, previousSetupCheck=True)


def fresh(db, current):
    db.setup(current, '--upgrade', 1)
    assert not db.private.exists()
    db.setup(current, '--init')
    db.register()
    db.setup(current, '--check', auth=False)
    assert db.apply(1, 1150) == 'applied|1150|0|1|f'
    assert db.apply(5, 40) == 'applied|1110|0|2|f'
    assert db.apply(0, 0, 'csol_item_258') == 'applied|1110|10|2|f'
    return dict(freshInstall=True, upgradeCannotCreate=True, debitEnabled=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('pg-bin', 'output', 'r15', 'setup'):
        parser.add_argument('--'+name, type=Path, required=True)
    args = parser.parse_args()
    out, prior, current = (p.absolute() for p in (args.output, args.r15, args.setup))
    if not __debug__ or any(p != p.resolve() or not p.is_relative_to(ROOT/'build') for p in (out, prior, current)):
        raise ValueError('Use workspace builds with assertions enabled')
    receipt = json.loads((current.parent/'receipt.json').read_bytes())
    if digest(prior) != R15 or not receipt['success'] or receipt['sha256'] != digest(current):
        raise ValueError('Unrecognized R15 binary or missing current build receipt')
    out.mkdir()
    report = dict(previous=R15, current=digest(current))
    with SetupCluster(args.pg_bin, out/'existing').running() as db:
        report.update(upgrade(db, prior, current))
    with SetupCluster(args.pg_bin, out/'clean').running() as db:
        report.update(fresh(db, current))
    report.update(stopped=True, removedPrivateClusters=True)
    create(out/'receipt.json', json.dumps(report, indent=2)+'\n')
    print(json.dumps(report))


if __name__ == '__main__':
    main()
