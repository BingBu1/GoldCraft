"""Explicit isolated-DB concurrent debit test; requires a private libpq service."""
from pathlib import Path
import argparse
import concurrent.futures
import json
import os
import re
import subprocess
import uuid

ROOT=Path(__file__).resolve().parents[2]
ACCOUNT=76561197960265729

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--psql',required=True,type=Path)
    parser.add_argument('--service',required=True)
    parser.add_argument('--output',required=True,type=Path)
    parser.add_argument('--confirm-isolated-test-database',action='store_true',required=True)
    args=parser.parse_args();output=args.output.resolve();psql=args.psql.resolve()
    if not psql.is_relative_to(ROOT/'.tools') or not psql.is_file():raise ValueError('Use workspace PostgreSQL client tools')
    if not re.fullmatch('[a-z0-9_]{1,48}',args.service):raise ValueError('Invalid service name')
    if output.exists() or not output.is_relative_to(ROOT/'build'):raise ValueError('Use fresh workspace output')
    def query(sql):
        # Only a service name enters argv. Service/passfile paths and secrets
        # remain in the operator's private environment. Never report stderr.
        result=subprocess.run([str(psql),'-X','-w','-A','-t','-v','ON_ERROR_STOP=1','service='+args.service],
            input=sql,encoding='utf-8',capture_output=True,timeout=20,env=os.environ.copy())
        if result.returncode:raise RuntimeError('Isolated SQL command failed; inspect PostgreSQL locally')
        return result.stdout.strip()
    if query('SELECT current_database();')!='goldcraft_persistence_test':raise ValueError('Refuse non-test database')
    if int(query('SHOW server_version_num;'))<180000:raise ValueError('PostgreSQL 18 required')
    if query(f'SELECT count(*) FROM goldcraft_inventory.account WHERE steam_id={ACCOUNT};')!='0':raise ValueError('Test identity already exists')
    ledger=query('SELECT ledger FROM goldcraft_inventory.schema_version WHERE singleton;')
    uuid.UUID(ledger);output.mkdir(parents=True)
    events=[str(uuid.uuid4()) for _ in range(16)];checks=[];created=False
    try:
        query("INSERT INTO goldcraft_inventory.asset VALUES('fixture_concurrency',2147483646);")
        created=True
        query(f"SELECT * FROM goldcraft_inventory.apply('{ledger}','{uuid.uuid4()}',{ACCOUNT},2::smallint,'fixture_concurrency',1);")
        def debit(event):return query(f"SELECT outcome FROM goldcraft_inventory.apply('{ledger}','{event}',{ACCOUNT},3::smallint,'fixture_concurrency',1);")
        with concurrent.futures.ThreadPoolExecutor(max_workers=8) as pool:outcomes=list(pool.map(debit,events))
        assert outcomes.count('applied')==1 and outcomes.count('insufficient')==15
        checks.append('16 simultaneous distinct debits spend exactly one item')
        winner=events[outcomes.index('applied')]
        with concurrent.futures.ThreadPoolExecutor(max_workers=8) as pool:replays=list(pool.map(debit,[winner]*16))
        assert replays==['applied']*16
        assert query(f"SELECT quantity FROM goldcraft_inventory.item WHERE steam_id={ACCOUNT} AND asset='fixture_concurrency';")=='0'
        checks.append('16 committed-event replays do not debit again')
        assert query(f'SELECT count(*) FROM goldcraft_inventory.event WHERE steam_id={ACCOUNT};')=='17'
        checks.append('one credit and sixteen distinct attempt records')
        (output/'result.json').write_text(json.dumps({'success':True,'checks':checks,'actualPostgreSQL':True,'liveGameplay':False},indent=2)+'\n')
        print('Isolated PostgreSQL concurrency tests passed.')
    finally:
        if created:query(f"BEGIN;DELETE FROM goldcraft_inventory.event WHERE steam_id={ACCOUNT};DELETE FROM goldcraft_inventory.item WHERE steam_id={ACCOUNT};DELETE FROM goldcraft_inventory.account WHERE steam_id={ACCOUNT};DELETE FROM goldcraft_inventory.asset WHERE name='fixture_concurrency';COMMIT;")

if __name__=='__main__':main()
