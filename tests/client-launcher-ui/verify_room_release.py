"""Exercise a signed launcher channel over a running loopback RoomHost."""
from argparse import ArgumentParser
from base64 import b64decode
from hashlib import sha256
from http.client import HTTPConnection
import json
from pathlib import Path
import sys

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import padding

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools/client-launcher'))
import publish_app as channel


def require(check, reason):
    if not check:
        raise ValueError(reason)


def verify(port, bundle, exe, game):
    def get(name, limit):
        c = HTTPConnection('127.0.0.1', port, timeout=20)
        try:
            c.request('GET', '/goldcraft/launcher/v1/' + name, headers={'Connection': 'close'})
            response = c.getresponse()
            data = response.read(limit + 1)
            require(response.status == 200 and 0 < len(data) <= limit, 'Incomplete response for ' + name)
            return data
        finally:
            c.close()

    config = json.loads(bundle.read_bytes())
    key = serialization.load_pem_public_key(config['publicKeyPem'].encode())
    original = game.read_bytes()
    require(get('manifest.json', 8 << 20) == original, 'The original game release changed')
    wrapped = json.loads(original)
    body = b64decode(wrapped['payload'], validate=True)
    key.verify(b64decode(wrapped['signature'], validate=True), body, padding.PKCS1v15(), hashes.SHA256())
    game_doc = json.loads(body)
    app = channel.verify(get('app.json', 32 << 10), key)
    require(app['bundleId'] == config['bundleId'] == game_doc['bundleId'] and
            app['product'] == channel.PRODUCT and app['version'] == channel.file_version(exe),
            'Unexpected product, version or channel')
    require(0 < app['bytes'] == exe.stat().st_size <= channel.LIMIT and
            len(app['parts']) == (app['bytes'] + channel.BLOCK - 1) // channel.BLOCK, 'Invalid part count')
    whole = sha256()
    with exe.open('rb') as stream:
        for name in app['parts']:
            block = stream.read(channel.BLOCK)
            require(name == sha256(block).hexdigest(), 'Signed part does not match local EXE')
            received = get('parts/' + name + '.bin', channel.BLOCK)
            require(received == block, 'Received different bytes over the native HTTP listener')
            whole.update(received)
        require(not stream.read(1) and whole.hexdigest() == app['sha256'], 'Reassembled EXE mismatch')
    require(get('manifest.json', 8 << 20) == original, 'Game release changed during the download')
    require(json.loads(get('status.json', 16 << 10))['online'], 'Lobby is offline')
    return dict(version=app['version'], parts=len(app['parts']), bytes=app['bytes'], sha256=app['sha256'],
                gameSequence=game_doc['sequence'], gameSha256=sha256(original).hexdigest())


if __name__ == '__main__':
    p = ArgumentParser(description=__doc__)
    p.add_argument('--port', type=int, required=True)
    for field in ('bundle', 'exe', 'game'):
        p.add_argument('--' + field, type=Path, required=True)
    print(json.dumps(verify(**vars(p.parse_args())), indent=2))
