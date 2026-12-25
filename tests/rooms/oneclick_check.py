"""Exercise the shipped one-click EXE on an isolated, installed R14 room sample.

The caller starts an isolated PostgreSQL instance with an existing verified
game ledger. This check never accepts admin data or uses the production root.
"""
import argparse
import base64
import hashlib
import http.client
import json
import os
from pathlib import Path
import socket
import subprocess as sp
import time

ROOT = Path(__file__).resolve().parents[2]


def read(path):
    return json.loads(path.read_text('utf-8-sig'))


def sha(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def require(value, message):
    if not value:
        raise RuntimeError(message)


def plain(path):
    require(path.resolve() == path and path.is_relative_to(ROOT) and
            not any(p.is_junction() or p.is_symlink() for p in (path, *path.parents)), 'Use a plain workspace path')
    return path


def run(build, server, output):
    server, build, output = map(plain, (server, build, output))
    require(build.is_relative_to(ROOT/'build') and output.is_relative_to(ROOT/'build') and
            server.is_relative_to(ROOT/'sandbox') and
            server.relative_to(ROOT/'sandbox').parts[0].startswith('rooms-setup-'), 'Use a dedicated room test only')
    settings = read(plain(server/'server-settings.json'))
    pg = plain(server/'.bingsang-coins')
    private = plain(pg/'pg_service.conf')
    service = private.read_text('utf-8-sig').splitlines()
    ports = [line for line in service if line.startswith('port=')]
    require(settings['bindAddress'] == '127.0.0.1' and not settings['publicListing'] and
            settings['httpPublicUrl'].startswith('http://127.0.0.1:') and 'hostaddr=127.0.0.1' in service and
            len(ports) == 1 and ports[0] in {'port=' + str(p) for p in range(55574, 55580)},
            'Require private loopback fixtures')
    for key, kind in [('csPort', socket.SOCK_DGRAM), ('httpPort', socket.SOCK_STREAM)]:
        with socket.socket(socket.AF_INET, kind) as test:
            test.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
            test.bind(('127.0.0.1', settings[key]))
    output.mkdir()
    receipt = read(build/'verified.json')
    app = plain(build/'冰桑一键更新开服.exe')
    require(receipt['verified'] and receipt['sha256'] == sha(app), 'Build identity changed')
    payload = read(build/'CS-R14/update-manifest.json')
    for row in payload['files'] + payload['requiredBaseline']:
        target = plain(server/row['path'])
        require(target.is_file() and target.stat().st_nlink == 1 and sha(target) == row['sha256'],
                'Require exact preinstalled sample')
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(('PG', 'GOLDCRAFT_', 'STEAM_'))}
    env.update(TEMP=str(output), TMP=str(output))
    host = plain(server/'RoomHost.exe')

    def call(args):
        return sp.run(list(map(str, args)), cwd=server, env=env, creationflags=sp.CREATE_NO_WINDOW,
                      stdin=sp.DEVNULL, stdout=sp.PIPE, stderr=sp.STDOUT, timeout=600)

    def fetch(path):
        client = http.client.HTTPConnection('127.0.0.1', settings['httpPort'], timeout=15)
        try:
            client.request('GET', '/goldcraft/launcher/v1/' + path)
            resp = client.getresponse()
            require(resp.status == 200, 'HTTP failed')
            return resp.read()
        finally:
            client.close()

    def installed():
        return {p.name: sha(plain(p)) for p in [server/'server-settings.json', server/'rooms.json',
                pg/'config.json', pg/'pgpass.conf', private, server/'cs/launcher-public/manifest.json']}

    cmd = [app, '--root', server]
    original = installed()
    plan = call(cmd + ['--plan'])
    require(plan.returncode == 0 and b'baselineVerified' in plan.stdout and installed() == original,
            'Read-only plan failed')
    # Hold only the selected loopback UDP port to reproduce a pre-existing
    # listener. It is never terminated by the updater.
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as blocker:
        blocker.bind(('127.0.0.1', settings['csPort']))
        blocked = call(cmd)
        require(blocked.returncode and b'unavailable' in blocked.stdout and installed() == original,
                'An unowned listener did not block startup')
    started = False
    try:
        for _ in range(2):
            proc = call(cmd)
            require(proc.returncode == 0 and b'Lobby ready.' in proc.stdout, 'Update and start failed')
            started = True
            require(installed() == original and b'Already configured.' in proc.stdout, 'Setup was not idempotent')
        state = json.loads(fetch('status.json'))
        require(state['online'] and state['players'] == 0 and state['map'].startswith('0 '), 'Expected zero rooms')
        manifest = fetch('manifest.json')
        require(hashlib.sha256(manifest).hexdigest() == original['manifest.json'], 'Wrong launcher release')
        release = json.loads(base64.b64decode(json.loads(manifest)['payload']))
        for row in release['files']:
            raw = fetch('blobs/' + row['sha256'] + '/' + Path(row['path']).name)
            require(len(raw) == row['bytes'] and hashlib.sha256(raw).hexdigest() == row['sha256'], 'Core mismatch')
        result = dict(sha256=receipt['sha256'], release=release['sequence'], files=len(release['files']),
                      emptyLobby=True, duplicateLaunch=True, noAdmin=True, occupiedPortDenied=True)
    finally:
        if started:
            require(call([host, '--stop', server]).returncode == 0, 'Lobby did not stop')
    limit = time.monotonic() + 15
    while True:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as test:
            try:
                test.bind(('127.0.0.1', settings['csPort']))
                break
            except OSError:
                if time.monotonic() >= limit:
                    raise
                time.sleep(.2)
    require(installed() == original, 'Configuration drift')
    with (output/'test.json').open('x') as f:
        json.dump(result, f, indent=2)
    print(json.dumps(result))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('build', 'server', 'output'):
        parser.add_argument('--'+key, required=True, type=Path)
    a = parser.parse_args()
    run(a.build.absolute(), a.server.absolute(), a.output.absolute())
