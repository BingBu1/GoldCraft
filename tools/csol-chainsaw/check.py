#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compile and compare chainsaw state against a sealed original-instruction TSV.

Run the replay separately. Reusing its unchanged output avoids rerunning
original instruction collection when only compilation or comparison failed.
Compiler/MSVC/SDK locations are explicit inputs, never imported from build.
"""
import argparse
import ctypes
import hashlib
import json
import os
from pathlib import Path
import subprocess

ROOT=Path(__file__).resolve().parents[2]


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream,'sha256').hexdigest()


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--compiler',type=Path,required=True)
    ap.add_argument('--msvc',type=Path,required=True)
    ap.add_argument('--sdk',type=Path,required=True)
    ap.add_argument('--sdk-version',required=True)
    ap.add_argument('--replay',type=Path,required=True)
    ap.add_argument('--evidence',type=Path,required=True)
    ap.add_argument('--output',type=Path,required=True)
    args=ap.parse_args()
    replay=args.replay.resolve(strict=True)
    proof=json.loads(replay.with_suffix('.json').read_text('utf8'))
    assert digest(replay)==proof['outputSHA256'],'Replay output changed'
    assert digest(args.evidence)==proof['evidenceSHA256'],'IDA capture changed'
    out=args.output.resolve()
    if not out.is_relative_to(ROOT/'build') or out.exists():
        raise ValueError('Require a fresh workspace build directory')
    for p in (args.compiler,args.msvc,args.sdk):
        if not p.exists():raise ValueError('Missing toolchain input: '+str(p))
    includes=[args.msvc/'include',*[args.sdk/'Include'/args.sdk_version/x
                                  for x in ('ucrt','shared','um','winrt','cppwinrt')]]
    libraries=[args.msvc/'lib/x86',args.sdk/'Lib'/args.sdk_version/'ucrt/x86',
               args.sdk/'Lib'/args.sdk_version/'um/x86']
    assert all(x.is_dir() for x in [*includes,*libraries]),'Incomplete x86 SDK'
    env=dict(os.environ,INCLUDE=';'.join(map(str,includes)),LIB=';'.join(map(str,libraries)))
    sources=[ROOT/x for x in ('native/csol/weapons/chainsaw_state.hpp',
        'tests/csol-chainsaw/state.cpp','tests/csol-chainsaw/replay.py',
        'tests/csol-balrog-family/replay_b3.py','tools/csol-chainsaw/check.py')]
    hashes={str(p.relative_to(ROOT)):digest(p) for p in sources}
    out.mkdir(parents=True)
    ctypes.windll.kernel32.SetPriorityClass(ctypes.windll.kernel32.GetCurrentProcess(),0x4000)
    command=[str(args.compiler),'--target=i686-pc-windows-msvc','/nologo','/std:c++20',
        '/EHsc','/MT','/utf-8','/O2','/clang:-O3','/clang:-flto=thin','/arch:AVX2',
        '/fp:precise','/clang:-fuse-ld=lld',str(ROOT/'tests/csol-chainsaw/state.cpp'),
        '/Fo'+str(out/'state.obj'),'/Fe'+str(out/'state.exe'),'/link','/machine:x86',
        '/threads:1','/debug','/pdb:'+str(out/'state.pdb')]
    steps=[]
    for name,cmd in [('compile',command),('state',[str(out/'state.exe'),str(replay)])]:
        result=subprocess.run(cmd,cwd=out,env=env,stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,creationflags=subprocess.CREATE_NO_WINDOW)
        (out/(name+'.log')).write_bytes(result.stdout)
        steps.append({'name':name,'exit':result.returncode})
        print(name,result.returncode,result.stdout.decode('utf8',errors='replace')[-2500:])
        if result.returncode:break
    unchanged=all(digest(p)==hashes[str(p.relative_to(ROOT))] for p in sources)
    receipt={'success':all(x['exit']==0 for x in steps) and unchanged,
        'sourceHashes':hashes,'sourcesUnchanged':unchanged,'steps':steps,'command':command,
        'replaySHA256':digest(replay),'originalReplay':proof,
        'boundary':'Compiled x86 shared state only; no production DLL, deployment, live combat or performance acceptance.'}
    (out/'receipt.json').write_text(json.dumps(receipt,indent=2)+'\n',encoding='utf8')
    return 0 if receipt['success'] else 1


if __name__=='__main__':
    raise SystemExit(main())
