"""Build the offline room operator EXE from an already signed launcher release."""
import argparse
import base64
import hashlib
import json
import os
from pathlib import Path
import runpy
import subprocess
import sys
import zipfile

from cryptography.hazmat.primitives import serialization

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(HERE.parent))
import publish_app as channel

# Known R14 room bootstrap, its matching script and the release with both HTTP routes.
ORIGINAL = '397a7de46779ab677587fa8a333ae90dd41839ac73bf6fc87b2affb35d6f6de3'
CURRENT = 'd8da307f70a9ecb2f5b025b009f3038ebdaefcfd918b66a0f386f819ce0bc42e'
START = '3a99beefd0d10a1c2ce0febddb198a42ddcdfe8925244c47d9558b4650c62a6a'
FILES = 'd44bc8b7eac8ea94e85f4f246ae311ca4b4d433e26a6d8bd10398ed3a0aa55a8'
OUTPUT = '冰桑启动器发布工具.exe'


def require(ok, message):
    if not ok:
        raise ValueError(message)


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def validate(args):
    bundle = json.loads(args.bundle.read_bytes())
    key = serialization.load_pem_public_key(bundle['publicKeyPem'].encode())
    manifest = channel.plain(args.channel / 'app.json')
    data = manifest.read_bytes()
    app = channel.verify(data, key)
    require(app['product'] == channel.PRODUCT and app['bundleId'] == bundle['bundleId']
            and app['version'] == channel.file_version(args.exe)
            and 0 < app['bytes'] == args.exe.stat().st_size <= channel.LIMIT
            and app['sha256'] == digest(args.exe), 'Wrong launcher identity or channel')
    with args.exe.open('rb') as stream:
        for name in app['parts']:
            part = stream.read(channel.BLOCK)
            require(part and hashlib.sha256(part).hexdigest() == name
                    and channel.plain(args.channel / 'parts' / (name + '.bin')).read_bytes() == part,
                    'Part mismatch')
        require(not stream.read(1), 'Missing last part')
    numbers = key.public_numbers()
    return data, app, numbers


def build(args):
    work = args.output
    require(work.is_relative_to(ROOT / 'build') and not work.exists(), 'Use a fresh build directory')
    require(digest(args.host) == CURRENT, 'Unverified HTTP room service')
    lifecycle = ROOT / 'tools/server-update-lifecycle'
    inputs = [HERE / 'Install.cs', HERE / 'Update-Server.ps1', HERE / 'build.py',
              lifecycle / 'package.py', lifecycle / 'Lifecycle.ps1', HERE.parent / 'publish_app.py']
    hashes = {str(p.relative_to(ROOT)): digest(p) for p in inputs}
    data, app, key = validate(args)
    with zipfile.ZipFile(args.r14) as z:
        files = z.read('CS-R14/Files.ps1')
        notice = z.read('CS-R14/LICENSE-OpenSSL.txt')
        require(hashlib.sha256(notice).hexdigest() ==
                '7d5450cb2d142651b8afa315b5f238efc805dad827d91ba367d8516bc9d49e7a', 'Unexpected notice')
    require(hashlib.sha256(files).hexdigest() == FILES, 'Wrong R14 filesystem helper')
    work.mkdir(parents=True)
    package = work / 'payload'
    package.mkdir()
    (package / 'Files.ps1').write_bytes(files)
    (package / 'app.json').write_bytes(data)
    script = (HERE / 'Update-Server.ps1').read_text('utf-8-sig')
    for token, value in [('OLD_HOST', ORIGINAL), ('NEW_HOST', CURRENT), ('START_HASH', START),
                         ('APP_HASH', hashlib.sha256(data).hexdigest())]:
        tag = '@' + token + '@'
        require(script.count(tag) == 1, 'Invalid lifecycle template')
        script = script.replace(tag, value)
    (package / 'Update-Server.ps1').write_text(script, 'utf-8-sig')
    runpy.run_path(str(lifecycle / 'package.py'))['enable'](package)
    resources = {f.name: f for f in package.iterdir()}
    require(set(resources) == {'Files.ps1', 'Update-Server.ps1', 'Lifecycle.ps1', 'app.json'},
            'Unexpected installer data')
    license_file = work / 'LICENSE-OpenSSL.txt'
    license_file.write_bytes(notice)
    resources.update({'RoomHost.exe': args.host, 'launcher': args.exe, license_file.name: license_file})
    sha = {k: digest(v) for k, v in resources.items()}
    require(sha['launcher'] == app['sha256'] and sha['RoomHost.exe'] == CURRENT, 'Input drift')
    def b64(value):
        return base64.b64encode(value.to_bytes((value.bit_length()+7)//8, 'big')).decode('ascii')
    meta = dict(product=channel.PRODUCT, bundle=app['bundleId'], version=app['version'],
                oldHost=ORIGINAL, start=START, hashes=sha, modulus=b64(key.n), exponent=b64(key.e))
    record = work / 'release.json'
    record.write_text(json.dumps(meta, sort_keys=True), 'utf-8')
    resources['release'] = record
    exe = work / OUTPUT
    compiler = Path(os.environ['SystemRoot']) / 'Microsoft.NET/Framework64/v4.0.30319/csc.exe'
    flags = ['/nologo', '/codepage:65001', '/target:winexe', '/platform:x64', '/optimize+',
             '/checked+', '/warnaserror+', '/reference:System.Web.Extensions.dll',
             '/reference:System.Windows.Forms.dll', '/reference:System.Drawing.dll']
    with (work / 'compile.log').open('xb') as log:
        subprocess.run([compiler, *flags, *('/resource:' + str(v) + ',' + k for k, v in resources.items()),
                        '/out:' + str(exe), HERE / 'Install.cs'], cwd=work, check=True, timeout=150,
                       env=dict(os.environ, TEMP=str(work), TMP=str(work)), stdout=log,
                       stderr=subprocess.STDOUT, creationflags=subprocess.CREATE_NO_WINDOW)
    require(all(digest(resources[k]) == h for k, h in sha.items()) and
            all(digest(ROOT / k) == h for k, h in hashes.items()), 'Build input changed')
    receipt = dict(inputs=hashes, version=app['version'], files=sha, appParts=len(app['parts']),
                   sha256=digest(exe), bytes=exe.stat().st_size)
    (work / 'receipt.json').write_text(json.dumps(receipt, indent=2), 'utf-8')
    print(app['version'], receipt['sha256'], exe)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    for field in ('bundle', 'channel', 'exe', 'host', 'r14', 'output'):
        p.add_argument('--' + field, required=True, type=lambda v: channel.plain(Path(v)))
    build(p.parse_args())
