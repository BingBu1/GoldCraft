#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Drive the complete x86 drop SDK fixture against an isolated PG18 server."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import re
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT/'tests/csol-persistence'))
from coin_debit import Cluster, MIGRATION, OLD, SQL, create

ACCOUNT = 76561197960267421


def exercise(db, exe, resources):
    if (exe.resolve() != exe or not exe.is_relative_to(ROOT/'build') or
            resources.resolve() != resources or not resources.is_relative_to(ROOT)):
        raise ValueError('Use a local workspace test binary and read-only fixture resources')
    report = {'version': db.sql('SHOW server_version_num'), 'tools': db.tools,
              'sdk': sha256(exe.read_bytes()).hexdigest(),
              'migration': sha256((SQL/MIGRATION).read_bytes()).hexdigest(), 'cases': []}
    db.migrate(OLD)
    local = db.temp/'local'
    (local/'cs/cstrike').mkdir(parents=True)
    create(local/'isolated-coin-test.marker', 'isolated\n')
    base = db.game_directory()
    games = base/'cs'
    game_env = {k: v for k, v in db.env.items() if not k.upper().startswith('PG')}
    journal = base/'.bingsang-coins/outbox'

    def receipts():
        return list(journal.glob('*.pending'))

    def coins():
        result = db.sql(f'SELECT coins FROM goldcraft_inventory.account WHERE steam_id={ACCOUNT}')
        return int(result) if result else 0

    def check(mode, raw, code):
        result = raw.decode('utf8', 'replace')
        match = re.search(r'coin-sdk checks=(\d+) failures=0', result)
        if code != 0 or not match:
            errors = [line[:240] for line in result.splitlines()
                      if line.startswith(('FAIL', 'coin-sdk', 'print:[coins]'))]
            raise RuntimeError(f'{mode} exited {code}. ' + ' '.join(errors[-12:]))
        report['cases'].append(dict(mode=mode, checks=int(match[1]), balance=coins()))
        print(json.dumps(report['cases'][-1]), flush=True)

    def run(mode, amount, *, cwd=games, ticket=40):
        p = subprocess.run([exe, mode, resources, str(amount), str(ticket)], cwd=cwd, env=game_env,
                           creationflags=subprocess.CREATE_NO_WINDOW, input=b'', stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, timeout=80)
        check(mode, p.stdout, p.returncode)

    run('wallet-local', 0, cwd=local/'cs')
    run('wallet-legacy', 0)
    assert coins() == 1000 and not receipts()
    db.migrate([MIGRATION, MIGRATION])
    run('wallet-pg', 1000)
    assert coins() == 2310 and not receipts()
    events = f'goldcraft_inventory.event WHERE steam_id={ACCOUNT}'
    assert db.sql(f"SELECT COUNT(*) FROM {events} AND operation=5 AND outcome='insufficient'") == '1'
    assert db.sql(f"SELECT COUNT(*) FROM {events} AND operation=5 AND outcome='applied'") == '7'
    amounts = db.sql(f"""SELECT amount FROM {events} AND operation=6 AND outcome='applied'
                       ORDER BY amount""")
    assert [int(x) for x in amounts.splitlines()] == [17, 20, 39, 61, 126, 244]
    assert db.sql(f"""SELECT COUNT(*) FROM goldcraft_inventory.event r
        JOIN goldcraft_inventory.event d ON r.reference=d.id
        WHERE d.operation=5 AND r.operation=6 AND r.outcome='applied'
        AND r.amount=d.amount AND r.steam_id=d.steam_id AND r.steam_id={ACCOUNT}""") == '6'
    # Pause main-thread delivery until a separate PG session observes the
    # committed debit. Normal process shutdown preserves its single journal.
    with subprocess.Popen([exe, 'wallet-abandon', resources, '2310'], cwd=games, env=game_env,
                          creationflags=subprocess.CREATE_NO_WINDOW, stdin=subprocess.PIPE,
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as worker:
        deadline = time.monotonic()+35
        try:
            while worker.poll() is None and time.monotonic() < deadline and coins() != 2270:
                time.sleep(.03)
            assert coins() == 2270 and len(receipts()) == 1
            pending = receipts()[0].stem
        finally:
            raw = worker.communicate(input=b'shutdown\n', timeout=20)[0]
            check('wallet-abandon', raw, worker.returncode)
        assert b'wallet-awaiting-restart' in raw
    assert len(receipts()) == 1 and receipts()[0].stem == pending and coins() == 2270
    assert db.sql(f"SELECT amount FROM {events} AND operation=5 AND id='{pending}'") == '40'
    db.control('restart')
    run('wallet-restart', 2310)
    assert not receipts() and coins() == 2310
    run('wallet-restart', 2310)
    assert db.sql(f"""SELECT COUNT(*) FROM {events} AND operation=6 AND reference='{pending}'
        AND amount=40 AND outcome='applied'""") == '1'
    run('credit', 2310, ticket=1)
    run('read', 2510)
    assert not receipts() and coins() == 2510
    assert db.sql(f"SELECT COUNT(*) FROM {events} AND operation=6 AND outcome='applied'") == '7'
    report.update(finalBalance=coins(), automaticRefunds=7, restartRefunds=1, abandonedOrders=1,
                  legacyBaseCredit=1000, enhancedCredit=1150, pending=0)
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for flag in ('pg-bin', 'output', 'exe', 'resources'):
        parser.add_argument('--'+flag, required=True, type=Path)
    args = parser.parse_args()
    if not __debug__:
        raise RuntimeError('Run with assertions enabled')
    db = Cluster(args.pg_bin, args.output)
    with db.running():
        report = exercise(db, args.exe.absolute(), args.resources.absolute())
    report.update(stopped=True, removedPrivateCluster=True)
    create(db.out/'receipt.json', json.dumps(report, indent=2)+'\n')
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
