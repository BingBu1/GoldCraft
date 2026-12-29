"""Check the delivered server-only patch against the issued R14f installer."""
import argparse
import hashlib
import json
from pathlib import Path
import tempfile

from feedback_package import MANIFEST, MP, ROOT, check, digest, embedded, managed, system
from horde_update import BASE, BASE_MANIFEST, BASE_SETUP, RELEASE, SERVER

ISSUED = 'a33fda8fe98bd8cc8620ef04a4a9510b3152faf2cca566693401490755fc99b2'
OPERATOR = '冰桑一键更新开服.exe'


def inventory(doc, previous):
    before = {r['path']: r for r in previous['files'] + previous['requiredBaseline']}
    after = {r['path']: r for r in doc['requiredBaseline']}
    old = before.pop(MP)
    check(len(before) == len(after) == len(doc['requiredBaseline']) == 1554 and
          before.keys() == after.keys() and len({k.casefold() for k in before}) == len(before),
          'Unexpected or duplicate prerequisites')
    for name, row in before.items():
        check(after[name] == dict(row, baselineRelease=row.get('baselineRelease', BASE.name)),
              'Changed prerequisite ' + name)
    check(len(doc['files']) == 1, 'Expected just the server module')
    new, = doc['files']
    check(old['sha256'] == BASE.accepted[MP] and new['path'] == MP and
          new['priorSha256'] == [old['sha256']] and new['sha256'] == SERVER,
          'Unverified server transition')
    check(doc['release'] == RELEASE.name and doc['deltaBase'] == previous['release'] == BASE.name and
          doc['launcherPolicy'] == 'preserve' and doc['managedSequence'] == BASE.sequence and
          'launcherSha256' not in doc, 'Wrong base or channel')
    return after, new


def extract(archive, root, mask):
    root.mkdir()
    cab = root / 'data.cab'
    cab.write_bytes(archive.read(cab.name))
    target = root / 'expanded'
    target.mkdir()
    system('expand.exe', [cab, '-R', '-F:' + mask, target], root)
    return target


def verify(folder, build, prior):
    exe = folder / OPERATOR
    for path in (exe, build, prior):
        check(path.resolve() == path and path.is_relative_to(ROOT), 'Use plain workspace paths')
    receipt = json.loads((build / 'verified.json').read_bytes())
    seal = json.loads((build / 'sealed.json').read_bytes())
    check(receipt['verified'] and seal['verified'] and receipt['release'] == seal['release'] == RELEASE.name and
          digest(exe) == receipt['sha256'] and exe.stat().st_size == receipt['bytes'], 'Wrong executable')
    check(seal['changes'] == [MP] and seal['server'] == SERVER and seal['baseline'] == 1554 and
          seal['files'] == seal['unique'] == 1 and seal['parts'] == seal['fastdl'] == 0 and
          seal['roomProtocol'] == 2 and seal['previousManifest'] == BASE_MANIFEST,
          'Unexpected release scope')
    with embedded(exe, receipt['package']) as patch, embedded(prior, ISSUED) as base:
        names = patch.namelist()
        check(len(names) == len(set(names)) and set(names) == set(base.namelist()) and
              all(Path(n).name == n for n in names), 'Unexpected installer members')
        sums = patch.read('SHA256SUMS.txt').decode().splitlines()
        table = {name: sha for sha, name in (row.split('  ', 1) for row in sums)}
        check(len(table) == len(sums) == len(names) - 1 and
              set(table) == set(names) - {'SHA256SUMS.txt'}, 'Corrupt checksum table')
        for name, expected in table.items():
            with patch.open(name) as stream:
                check(hashlib.file_digest(stream, 'sha256').hexdigest() == expected, 'Corrupt ' + name)
        check(table['data.cab'] == receipt['payload'] and table['update-manifest.json'] == receipt['manifest']
              and table['CoinSetup.exe'] == receipt['setup'] == BASE_SETUP, 'Incorrect installer pins')
        for name in ('CoinSetup.exe', 'release-public-key.xml', 'Lifecycle.ps1', 'OpenLobby.ps1'):
            check(patch.read(name) == base.read(name), 'Unexpected change to ' + name)
        check(patch.read('Lifecycle.ps1').decode('utf-8-sig').replace('\r\n', '\n') ==
              (ROOT / 'tools/server-update-lifecycle/Lifecycle.ps1').read_text('utf-8-sig'),
              'Lifecycle integration missing')
        original = base.read('update-manifest.json')
        check(managed.sha(original) == BASE_MANIFEST, 'Incorrect R14f package')
        doc = json.loads(patch.read('update-manifest.json'))
        check(doc['sourceRevision'] == seal['source'], 'Wrong source reference')
        kept, server = inventory(doc, json.loads(original))
        with tempfile.TemporaryDirectory(dir=ROOT / 'build') as temp:
            here = Path(temp)
            files = extract(patch, here / 'patch', '*')
            check([f.name for f in files.iterdir()] == [SERVER + '.bin'], 'Unexpected server payload')
            managed.checked(files / (SERVER + '.bin'), server)
            name = kept[MANIFEST]['sha256'] + '.bin'
            signed = extract(base, here / 'base', name) / name
            managed.checked(signed, kept[MANIFEST])
            game = managed.verify(signed.read_bytes(), managed.public_key(patch.read('release-public-key.xml')))
    check(game['sequence'] == BASE.sequence and game['version'] == BASE.version and
          game['bundleId'] == doc['bundleId'] and len(game['files']) == 21, 'Wrong signed game manifest')
    for item in game['files']:
        row = kept['cs/launcher-public/' + managed.blob(item)]
        check(row['sha256'] == item['sha256'] and row['bytes'] == item['bytes'], 'Changed game file')
    return dict(verified=True, release=doc['release'], sha256=receipt['sha256'], payload=server['path'],
                server=SERVER, baseline=len(kept), signedSequence=game['sequence'], keptFiles=len(game['files']))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ('folder', 'build', 'prior'):
        parser.add_argument('--' + option, type=lambda p: Path(p).absolute(), required=True)
    args = parser.parse_args()
    print(json.dumps(verify(args.folder, args.build, args.prior), indent=2))
