"""Seal the app-update HTTP host into a new installer based on verified R14a.

The signed app channel is issued independently. Never roll back the signed
game channel or reuse an earlier game release's transaction directory.
"""
import argparse
import json
from pathlib import Path
import re

import managed
import oneclick
from package import MP, ROOT, MANIFEST, DIRECTORY, cabinet, digest, folder, once, put, system, utf
from soul_update import check, read

BASE = '42b99801ee5f1a144fcebcced988b3e39f9a1fcac2efe03c4c4baf8c9db76aaa'
RELEASE = '20261226-R14a-Launcher'


def seal(args, files, build):
    base = args.baseline
    verified, previous = read(base/'verified.json'), read(base/'sealed.json')
    original = json.loads(files['update-manifest.json'])
    path = base/DIRECTORY/'update-manifest.json'
    check(digest(path) == verified['manifest'] == previous['sealed']['update-manifest.json'] == BASE,
          'Expected verified R14a with the freeze-time correction')
    check(verified['verified'] and previous['verified'] and verified['sourceServer'] == oneclick.SERVER
          and verified['payload'] == digest(base/DIRECTORY/'data.cab')
          and verified['sha256'] == digest(base/oneclick.APP), 'Invalid previous seal')
    doc = read(path)
    check(doc['release'] == '20261225-R14a' and doc['managedSequence'] == 2026122503
          and doc['bundleId'] == original['bundleId'] and doc['requiredBaseline'] == original['requiredBaseline']
          and len(doc['files']) == 678 and len(doc['requiredBaseline']) == 810, 'Wrong channel or baseline')
    check(re.fullmatch('[0-9a-f]{40}', args.source), 'Expected reviewed source revision')
    host = args.host
    receipt = read(host.parent/'receipt.json')
    check(host.name == 'RoomHost.exe' and receipt['products'][host.name] == digest(host)
          and all(digest(Path(f)) == sha for f,sha in receipt['inputs'].items()),
          'The host build changed')
    managed.image(host)
    rows = {r['path']:r for r in doc['files']}
    sources = {}
    for name,row in rows.items():
        item = managed.checked(base/'payload'/'verify'/(row['sha256']+'.bin'), row)
        if name != host.name:
            sources[row['sha256']] = item
    game = managed.verify(sources[rows[MANIFEST]['sha256']].read_bytes(),
                          managed.public_key(files['release-public-key.xml']))
    check(game['sequence'] == doc['managedSequence'] and game['bundleId'] == doc['bundleId']
          and rows[MP]['sha256'] == previous['server'], 'Unexpected game release')
    prior = rows[host.name]
    new = digest(host)
    check(prior['sha256'] != new, 'The host was already installed')
    rows[host.name] = dict(path=host.name, bytes=host.stat().st_size, sha256=new,
                           priorSha256=sorted(set(prior['priorSha256'] + [prior['sha256']])))
    sources[new] = host
    check(len(rows) == 678 and len(sources) == 646, 'Unexpected path or content collision')
    doc.update(files=[rows[k] for k in sorted(rows)], release=RELEASE,
               serverBaseRevision=doc['sourceRevision'], sourceRevision=args.source)
    data = (json.dumps(doc, ensure_ascii=False, indent=2)+'\n').encode()
    work = folder(build/'payload')
    print('Packing verified R14a and replacement room host', flush=True)
    cab = cabinet(work,rows,sources)
    out = folder(work/'verify')
    system('expand.exe',[work/'cab/data.cab','-F:*',out],work)
    check({p.name for p in out.iterdir()} == {h+'.bin' for h in sources}
          and all(digest(out/(h+'.bin')) == h == digest(p) for h,p in sources.items()),
          'Cabinet round trip failed')
    old_mp, = [r['sha256'] for r in original['files'] if r['path'] == MP]
    script = files['Update-Server.ps1'].decode('utf-8-sig').replace('\r\n','\n')
    script = once(script, original['release'], RELEASE, 2)
    script = once(script, managed.sha(files['update-manifest.json']), managed.sha(data))
    script = once(script, managed.sha(files['data.cab']), managed.sha(cab))
    script = once(script, old_mp, rows[MP]['sha256'])
    payload = {'data.cab':cab, 'update-manifest.json':data, 'Update-Server.ps1':utf(script)}
    files.update(payload)
    inputs = [Path(__file__), Path(managed.__file__), ROOT/'tools/rooms/soul_update.py']
    result = dict(verified=True, release=RELEASE, previous=oneclick.SERVER, source=args.source,
                  sequence=game['sequence'], files=len(rows), unique=len(sources), baseline=810,
                  ui=previous['ui'], link=previous['link'], server=rows[MP]['sha256'], host=new,
                  changes=[host.name], priorManifest=BASE,
                  sealed={k:managed.sha(v) for k,v in payload.items()},
                  tools={str(p.relative_to(ROOT)):digest(p) for p in inputs})
    put(build/'sealed.json',(json.dumps(result,indent=2)+'\n').encode())
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('baseline', 'server', 'host', 'setup', 'output'):
        parser.add_argument('--'+name, type=lambda p: Path(p).absolute(), required=True)
    parser.add_argument('--source',required=True)
    args = parser.parse_args()
    for path in (args.baseline, args.host, args.setup, args.output):
        check(path.resolve() == path and path.is_relative_to(ROOT/'build'), 'Expected workspace build path')
    oneclick.create(args.server,args.setup,args.output,upgrade=lambda a,b: seal(args,a,b))
