#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Link the verified cumulative GameDLL with only the new weapon service object."""
import argparse
import ctypes
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tests/csol-rebuy'))
from run_sdk import windows_arguments, SDK_CWD
from check import DEFAULT_TOOLCHAIN_BUILD, compiler_environment


def sha(path):
    with Path(path).open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--toolchain-build', type=Path, default=DEFAULT_TOOLCHAIN_BUILD)
    args = parser.parse_args()
    env, clang = compiler_environment(args.toolchain_build)
    ctypes.windll.kernel32.SetPriorityClass(ctypes.windll.kernel32.GetCurrentProcess(), 0x4000)
    area = ROOT / 'build/csol-weapon-admin-20261203'
    out = area / 'server'
    if out.exists():
        raise ValueError('Require fresh server output; preserve earlier receipts')
    out.mkdir()
    base = ROOT / 'build/balrog-family-20261130/final'
    receipt = json.loads((base / 'receipt.json').read_bytes())['server']
    response = base / 'server/server.rsp'
    objects_path = base / 'server/objects.json'
    if sha(response) != receipt['rsp'] or sha(objects_path) != receipt['manifest'] or sha(base / 'server/mp.dll') != receipt['dll']:
        raise ValueError('Cumulative baseline identity changed')
    objects = {ROOT / name: digest for name, digest in json.loads(objects_path.read_bytes()).items()}
    source = ROOT / 'native/csol/server/weapons/weapon_service.cpp'
    compiled = json.loads((area / 'service-tu-02/compile.json').read_bytes())
    row, = compiled['rows']
    if not compiled['success'] or row['before'] != row['after'] or row['after'] != sha(source):
        raise ValueError('Need the successful exact current SDK service object')
    replacement = ROOT / row['object']
    if sha(replacement) != row['sha256']:
        raise ValueError('Replacement object changed')
    arguments = windows_arguments('link ' + ' '.join(response.read_text('utf-8').splitlines()))[1:]
    old, = [path for path in objects if path.name.lower() == 'weapon_service.obj']
    if arguments.count(str(old)) != 1:
        raise ValueError('Need one exact weapon service object in cumulative link')
    arguments[arguments.index(str(old))] = str(replacement)
    for index, argument in enumerate(arguments):
        for prefix, name in (('/out:', 'mp.dll'), ('/pdb:', 'mp.pdb'), ('/implib:', 'mp.lib'),
                             ('/ltcgout:', 'mp.iobj'), ('/lldltocache:', 'lto')):
            if argument.lower().startswith(prefix):
                arguments[index] = prefix + str(out / name)
    arguments = [a for a in arguments if not a.lower().startswith(('/threads:', '/opt:lldltojobs='))]
    arguments.extend(['/threads:1', '/opt:lldltojobs=1'])
    before = {path: sha(path) for path in objects}
    if before != objects:
        raise ValueError('Frozen cumulative object was modified')
    before[replacement] = sha(replacement)
    before[source] = sha(source)
    rsp = out / 'server.rsp'
    rsp.write_text('\n'.join(subprocess.list2cmdline([a]) for a in arguments) + '\n', encoding='utf-8')

    def run(command, name):
        with (out / name).open('wb') as log:
            result = subprocess.run(list(map(str, command)), cwd=SDK_CWD, env=env, stdout=log, stderr=subprocess.STDOUT)
        if result.returncode:
            raise RuntimeError((out / name).read_text('utf-8', errors='replace')[-3500:])

    run([clang / 'lld-link.exe', '@' + str(rsp)], 'link.log')
    run([clang / 'llvm-readobj.exe', '--coff-debug-directory', out / 'mp.dll'], 'pe.log')
    run([clang / 'llvm-pdbutil.exe', 'dump', '-summary', out / 'mp.pdb'], 'pdb.log')
    pe, pdb = ((out / name).read_text('utf-8') for name in ('pe.log', 'pdb.log'))
    guid = re.search(r'PDBGUID: [{]([^}]+)', pe)[1]
    assert 'COFF-i386' in pe and '{' + guid + '}' in pdb and 'Age: 1' in pdb and 'PDBAge: 1' in pe
    if any(sha(path) != digest for path, digest in before.items()):
        raise ValueError('Link input changed during build')
    new_objects = dict(objects)
    del new_objects[old]
    new_objects[replacement] = sha(replacement)
    (out / 'objects.json').write_text(json.dumps({str(p): h for p, h in new_objects.items()}, indent=2) + '\n', encoding='utf-8')
    result = dict(success=True, baseline=receipt['dll'], dll=sha(out / 'mp.dll'), pdb=sha(out / 'mp.pdb'),
                  guid=guid, reusedObjects=len(objects) - 1, replacedObject=str(old.relative_to(ROOT)),
                  replacementSha256=sha(replacement), sourceSha256=sha(source), rsp=sha(rsp),
                  baselineManifest=sha(objects_path), liveGameplay=False)
    (out / 'receipt.json').write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')
    print(json.dumps(result), flush=True)


if __name__ == '__main__':
    main()
