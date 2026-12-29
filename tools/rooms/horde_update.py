"""Build the R14f server-only horde update without republishing the client."""
import argparse
import json
from pathlib import Path
import re

import feedback_update as package
import managed
import oneclick
from package import MANIFEST, MP, ROOT, cabinet, digest, folder, put, system, utf
from soul_update import check, product, read

BASE = package.R14F
BASE_SETUP = '8714ad01e9c39db2ea6f601642aa4e62bd66fd5ca21191546e217d321454ec05'
BASE_MANIFEST = '261729d6c25a201076917fed7ce87e582aa1efd4902622a1a2d6374205ff582f'
SERVER = '5b642dc2c8a7d1749c010b8522e9d64edba4299ff00410f5603b91b09de5a6b7'
RELEASE = package.Release('20261229-R14f-H15', BASE.sequence, BASE.version,
                          BASE_MANIFEST, BASE.sequence, 1, {**BASE.accepted, MP: SERVER})


def inventory(path, server, revision):
    check(path.resolve() == path and digest(path) == BASE_MANIFEST, 'Expected the R14f cumulative manifest')
    check(re.fullmatch('[0-9a-f]{40}', revision), 'Expected a source revision')
    check(digest(server) == SERVER, 'Expected the verified H15 server')
    doc = read(path)
    rows = {row['path']: row for row in doc['files']}
    check(doc['release'] == BASE.name and doc['managedSequence'] == BASE.sequence and
          doc['launcherPolicy'] == 'preserve' and rows[MP]['sha256'] == BASE.accepted[MP] and
          len(rows) == BASE.game_files and MANIFEST in rows, 'Invalid R14f baseline')
    # Keep the exact signed manifest, all game files and room services as preconditions.
    # Only the old server is eligible for replacement, regardless of earlier upgrade paths.
    old = rows.pop(MP)
    doc['requiredBaseline'].extend(dict(row, baselineRelease=BASE.name) for row in rows.values())
    doc.update(release=RELEASE.name, sourceRevision=revision, deltaBase=BASE.name,
               files=[dict(path=MP, bytes=server.stat().st_size, sha256=SERVER, priorSha256=[old['sha256']])])
    return doc


def seal(args, files, build):
    server = product(args.server_receipt, 'mp.dll')
    doc = inventory(args.manifest, server, args.source)
    manifest = (json.dumps(doc, ensure_ascii=False, indent=2) + '\n').encode()
    work = folder(build / 'payload')
    cab = cabinet(work, {MP: doc['files'][0]}, {SERVER: server})
    verify = folder(work / 'verify')
    system('expand.exe', [work / 'cab/data.cab', '-R', '-F:*', verify], work)
    check([p.name for p in verify.iterdir()] == [SERVER + '.bin'] and
          digest(verify / (SERVER + '.bin')) == SERVER, 'Unexpected cabinet contents')
    helper = Path(__file__).with_name('LauncherChannel.ps1')
    # Windows expand otherwise names a single extracted file after the cabinet.
    compact = package.once(files['CompactPayload.ps1'].decode('utf-8-sig').replace('\r', ''),
                           "& $expand $cab '-F:*' $dir", "& $expand $cab '-R' '-F:*' $dir")
    # No new player files. Verify the existing signature and compare the
    # installed manifest with the issued R14f digest before stopping rooms.
    publication = files['Publication.ps1'].decode('utf-8-sig').replace('\r', '')
    publication = package.once(publication, "Read-NightfallPublication (Payload-Source '" + MANIFEST + "')",
                               "Read-NightfallPublication (Under $Target '" + MANIFEST + "')")
    publication = package.once(publication, "(Hash (Payload-Source '" + MANIFEST + "'))",
                               "$Files['" + MANIFEST + "'].sha256")
    payload = {'data.cab': cab, 'update-manifest.json': manifest, 'CompactPayload.ps1': utf(compact),
               'Publication.ps1': utf(publication),
               'LauncherChannel.ps1': utf(helper.read_text('utf-8-sig')),
               'Update-Server.ps1': package.installer(files, manifest, cab, SERVER, RELEASE)}
    files.update(payload)
    tools = [Path(__file__), helper, Path(package.__file__), Path(managed.__file__),
             helper.with_name('soul_update.py')]
    receipt = dict(verified=True, release=RELEASE.name, previous=oneclick.SERVER, previousManifest=BASE_MANIFEST,
                   source=args.source, sequence=BASE.sequence, files=1, unique=1, changes=[MP], deltaBase=BASE.name,
                   baseline=len(doc['requiredBaseline']), server=SERVER, host=BASE.accepted['RoomHost.exe'],
                   ui=BASE.accepted[managed.UI], link=BASE.accepted[managed.LINK], roomProtocol=2,
                   parts=0, fastdl=0, sealed={name: managed.sha(data) for name, data in payload.items()},
                   tools={str(p.relative_to(ROOT)): digest(p) for p in tools})
    put(build / 'sealed.json', (json.dumps(receipt, indent=2) + '\n').encode())
    return receipt


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ('server', 'setup', 'manifest', 'server-receipt', 'output'):
        parser.add_argument('--' + option, type=lambda p: Path(p).absolute(), required=True)
    parser.add_argument('--source', required=True)
    options = parser.parse_args()
    oneclick.assemble(options.server, options.setup, options.output, BASE_SETUP,
                      upgrade=lambda files, build: seal(options, files, build))
