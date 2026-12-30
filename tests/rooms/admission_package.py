#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Verify the R15a operator EXE, CAB, game signature, rollback identities and upgrade order."""
import argparse
import hashlib
import json
from pathlib import Path
import tempfile
import zipfile

from feedback_package import ROOT, embedded
import admission_update as release
import managed
from package import DIRECTORY, MANIFEST, MP, digest, system, utf
from soul_update import check, read


def check_script(archive, receipt, sealed, target):
    # The sealed script is the input to the one-click wrapper. Reconstruct
    # that exact stage and then verify the actual post-integration bytes.
    base = ROOT/'server-packages/r14-20261225/BingSang-CS-R14-20261225.zip'
    check(base.resolve() == base and digest(base) == release.oneclick.SERVER, 'Unknown installer template')
    with zipfile.ZipFile(base) as original:
        files = {key: original.read(DIRECTORY+'/'+key)
                 for key in ('Update-Server.ps1', 'update-manifest.json', 'data.cab')}
    template = release.package.installer(files, archive.read('update-manifest.json'), archive.read('data.cab'),
                                         sealed['server'], target, map_coins=True)
    check(managed.sha(template) == sealed['sealed']['Update-Server.ps1'], 'Unexpected updater template')
    integrated = release.oneclick.integrate(template.decode('utf-8-sig').replace('\r\n', '\n'), receipt['setup'])
    expected = utf(release.oneclick.payment_upgrade(integrated, receipt['setup']))
    check(archive.read('Update-Server.ps1') == expected, 'Unexpected one-click updater')


def check_admission(rows, required, original, sealed, delta):
    combined = rows | required
    blob = 'cs/launcher-public/blobs/'+sealed['resourceClient']+'/GoldCraft.dll'
    retired = 'cs/launcher-public/blobs/'+release.OLD_CLIENT+'/GoldCraft.dll'
    check(set(combined) == (set(original) | {blob}) - (set() if delta else {retired}) and
          set(sealed['changes']) == {MP, MANIFEST, blob} <= rows.keys() and
          all(combined[k]['sha256'] == original[k]['sha256'] and combined[k]['bytes'] == original[k]['bytes']
              for k in combined.keys() - {MP, MANIFEST, blob}), 'Unexpected deployment change')
    for k in (MP, MANIFEST):
        accepted = {original[k]['sha256']}
        if not delta:
            accepted.update(original[k]['priorSha256'])
        check(set(rows[k]['priorSha256']) == accepted, 'Wrong predecessor hashes')
    check(not rows[blob]['priorSha256'] and rows[MP]['sha256'] == sealed['server'] and
          rows[blob]['sha256'] == sealed['resourceClient'], 'Native artifact mismatch')


def verify(app, build, previous, scratch, *, base=release.BASE, target=release.RELEASE,
           check_content=check_admission, delta_count=3):
    for path in (app, build, previous, scratch):
        check(path.resolve() == path and path.is_relative_to(ROOT), 'Expected plain workspace paths')
    check(scratch.is_relative_to(ROOT/'build') and scratch.is_dir(), 'Use an existing build scratch folder')
    receipt, sealed = read(build/'verified.json'), read(build/'sealed.json')
    check(receipt['verified'] and sealed['verified'] and receipt['sha256'] == digest(app) and
          receipt['bytes'] == app.stat().st_size and sealed['previousManifest'] == digest(previous) == target.previous,
          'Unrecognized release inputs')
    old = read(previous)
    original = {r['path']: r for r in old['files'] + old['requiredBaseline']}
    check(len(original) == base.game_files + 809 and sealed['parts'] == 0 and sealed['coinUpgrade'] and
          all(digest(ROOT/p) == sha for p, sha in receipt['inputs'].items()), 'Issuer input mismatch')
    with embedded(app, receipt['package']) as archive:
        names = archive.namelist()
        sizes = archive.infolist()
        check(len(names) == len(set(names)) and all(f.filename == Path(f.filename).name and
              0 < f.file_size < 134217728 for f in sizes), 'Unexpected installer layout')
        checksums = archive.read('SHA256SUMS.txt').decode().splitlines()
        sums = {name: sha for sha, name in (line.split('  ', 1) for line in checksums)}
        check(len(sums) == len(checksums) == len(names)-1 and set(sums) == set(names)-{'SHA256SUMS.txt'},
              'Incomplete internal checksum table')
        for name, sha in sums.items():
            with archive.open(name) as stream:
                check(hashlib.file_digest(stream, 'sha256').hexdigest() == sha, 'Damaged '+name)
        check([k for k in names if k.endswith('.exe')] == ['CoinSetup.exe'] and
              not any(k.endswith('.bin') or k == 'launcher.json' for k in names) and
              set(sealed['sealed']) == {'data.cab', 'update-manifest.json', 'LauncherChannel.ps1', 'Update-Server.ps1'} and
              all(sums[k] == v for k, v in sealed['sealed'].items() if k != 'Update-Server.ps1') and
              sums['CoinSetup.exe'] == receipt['setup'] and sums['data.cab'] == receipt['payload'] and
              sums['update-manifest.json'] == receipt['manifest'], 'Unexpected player or altered package')
        check(archive.read('CoinUpgrade.ps1') == utf((ROOT/'tools/rooms/CoinUpgrade.ps1').read_text('utf-8-sig')) and
              archive.read('Lifecycle.ps1') == (ROOT/'tools/server-update-lifecycle/Lifecycle.ps1').read_bytes() and
              b'one_coin_refund_per_debit' in archive.read('CoinSetup.exe'), 'Missing payment or lifecycle support')
        check_script(archive, receipt, sealed, target)
        script = archive.read('Update-Server.ps1').decode('utf-8-sig')
        helper = archive.read('CoinUpgrade.ps1').decode('utf-8-sig')
        check(script.count('Invoke-CoinSetup -Options $coinArgs') == 1 and '& $coinSetup' not in script and
              helper.count('Invoke-CoinSetup -Options $options') == 1 and
              helper.index('$env:PGPASSFILE=$null') < helper.index('$env:PGPASSFILE=$script:coinAdminFile') <
              helper.index('& $coinSetup @Options') < helper.rindex('$env:PGPASSFILE=$null') <
              helper.index('function Test-CoinUpgrade'), 'Administrator login must remain scoped to setup')
        stop = script.index('$lifecycle=Begin-ServerUpdate', script.index('$coinUpgrade=Test-CoinUpgrade'))
        check(script.index('Check-Publication $package') < script.index('$coinUpgrade=Test-CoinUpgrade') <
              script.index('coinUpgradeRequired=$coinUpgrade') < stop < script.index('Assert-UpdateStopped', stop) <
              script.index('if(!$rows.Count){Invoke-CoinUpgrade') < script.index('Installed content verification failed') <
              script.rindex('Invoke-CoinUpgrade') < script.index("$journal.status='installed'") and
              script.count('Invoke-CoinUpgrade') == 2 and 'if(!$coinUpgrade -and !$coinNew' in script and
              all(pin in script for pin in [receipt['manifest'], receipt['setup'], receipt['payload'], sealed['server']]),
              'Unsafe payment upgrade order')
        doc = json.loads(archive.read('update-manifest.json'))
        delta = 'deltaBase' in doc
        check(doc['managedSequence'] == target.sequence == sealed['sequence'] and
              doc['release'] == target.name == sealed['release'] == receipt['release'] and
              doc['sourceRevision'] == sealed['source'] and doc['serverBaseRevision'] == old['sourceRevision'] and
              doc['launcherPolicy'] == 'preserve' and 'launcherSha256' not in doc and
              doc.get('deltaBase') == sealed.get('deltaBase') == (base.name if delta else None),
              'Wrong game lineage')
        rows = {r['path']: r for r in doc['files']}
        required = {r['path']: r for r in doc['requiredBaseline']}
        combined = rows | required
        expected = delta_count if delta else target.game_files
        inventory_size = target.game_files + 809 + int(delta)
        check(len(rows) == len(doc['files']) == sealed['files'] == expected and
              len(required) == len(doc['requiredBaseline']) == sealed['baseline'] == inventory_size - expected and
              len({name.casefold() for name in combined}) == len(rows)+len(required), 'Inventory mismatch')
        check_content(rows, required, original, sealed, delta)
        public = managed.public_key(archive.read('release-public-key.xml'))
        with tempfile.TemporaryDirectory(dir=scratch) as folder:
            temp = Path(folder)
            check(temp == temp.resolve(), 'Unsafe temporary folder')
            cabinet = temp/'data.cab'
            cabinet.write_bytes(archive.read('data.cab'))
            payload = temp/'payload'
            payload.mkdir()
            system('expand.exe', [cabinet, '-R', '-F:*', payload], temp)
            check({f.name for f in payload.iterdir()} == {row['sha256']+'.bin' for row in rows.values()} and
                  len(list(payload.iterdir())) == sealed['unique'], 'CAB inventory mismatch')
            for row in rows.values():
                managed.checked(payload/(row['sha256']+'.bin'), row)
            signed = payload/(rows[MANIFEST]['sha256']+'.bin')
            game = managed.verify(signed.read_bytes(), public)
            check(game['sequence'] == doc['managedSequence'] and game['version'] == target.version and
                  game['bundleId'] == doc['bundleId'] == old['bundleId'] and
                  (len(game['files']), len(game['resources']), len(game['plugins'])) == (21, 266, 12),
                  'Invalid managed client publication')
            for core in game['files']:
                match = combined['cs/launcher-public/'+managed.blob(core)]
                check((match['sha256'], match['bytes']) == (core['sha256'], core['bytes']), 'Missing signed core')
    return dict(verified=True, release=doc['release'], files=len(rows), required=len(required),
                delta=delta, bytes=receipt['bytes'], sha256=receipt['sha256'], parts=0,
                game=doc['managedSequence'], paymentUpgrade=True, source=doc['sourceRevision'])


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('app', 'build', 'previous', 'scratch'):
        parser.add_argument('--'+name, type=lambda x: Path(x).absolute(), required=True)
    print(json.dumps(verify(**vars(parser.parse_args()))))
