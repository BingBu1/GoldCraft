#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Execute the original seeded swing selector and CRT recoil instructions.

Only rand() is a supplied sequence. All recoil field accesses, signed
remainders, float operations and clamps execute original module bytes.
This is not a trace, damage, inventory, sound or gameplay acceptance test.
"""
import argparse
import hashlib
import itertools
import json
from pathlib import Path
import struct
import sys

ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'tests/csol-balrog-family'))
from replay_b3 import Image,Replay,WEAPON,OWNER,ENT,STUB,STACK,RETURN
from unicorn.x86_const import UC_X86_REG_EAX,UC_X86_REG_ECX,UC_X86_REG_ESP


def bits(value):
    return struct.unpack('<I',struct.pack('<f',value))[0]


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--samples',type=Path,required=True)
    ap.add_argument('--evidence',type=Path,required=True)
    ap.add_argument('--output',type=Path,required=True)
    args=ap.parse_args()
    output=args.output.resolve()
    assert output.is_relative_to(ROOT/'build')
    assert output.parent.is_dir()
    evidence=args.evidence
    records=[]
    inputs={}
    image=Image(args.samples/'client.dll','client')
    r=Replay(image)
    capture=evidence/'client-chainsaw-shared-long-verified.json'
    rows=json.loads(capture.read_text('utf8'))['result'][0]['matches']
    r.admit(rows,0x2a2fc10,0x2a2fc63)
    inputs[capture.name]=hashlib.sha256(capture.read_bytes()).hexdigest()
    expected=[]
    for seed in range(256):
        for offset,value in [(4,seed),(8,0),(12,1)]:r.put(STACK+offset,value)
        r.run(0x2a2fc10,[RETURN])
        result=r.cpu.reg_read(UC_X86_REG_EAX)
        assert result in (0,1)
        expected.append(result)
        records.append(f'S {seed} {result}')
    table=image.raw(0x35a3708,1024)
    words=struct.unpack('<256I',table)
    for seed,result in enumerate(expected):
        state=words[(seed+1)&255]*69069&0xffffffff
        state=(state+words[state&255]+1)&0xffffffff
        assert result==(state&0xfffffff)%2
    bitsets=[sum(expected[i*64+j]<<j for j in range(64)) for i in range(4)]
    del r,image

    kicks=[[1,.4,.2,.15,3,2,0],[.3,.075,.05,.02,2.5,1.5,0],
           [.175,.04,.03,.01,1.5,1,0],[.2,.05,.035,.015,2,1.25,0]]
    streams=[[0,0,0,0,0,0],[32767]*6,[1,2,3,4,5,6],[9,8,7,6,5,4]]
    cases=0
    for module,name,start,end in [(0,'mp',0x110268c0,0x11026a62),
                                  (1,'client',0x2633930,0x2633ad2)]:
        image=Image(args.samples/(name+'.dll'),name)
        r=Replay(image)
        capture=evidence/('chainsaw-'+name+'-recoil-complete.json')
        rows=json.loads(capture.read_text('utf8'))['lines']
        r.admit(rows,start,end)
        inputs[capture.name]=hashlib.sha256(capture.read_bytes()).hexdigest()
        # MOV EBX,[original rand IAT] at entry+4, not a guessed import RVA.
        code=image.raw(start+4,6)
        assert code[:2]==b'\x8b\x1d'
        r.put(struct.unpack('<I',code[2:])[0],STUB)
        r.put(WEAPON+0xd0,OWNER);r.put(OWNER+8,ENT)
        for posture,shots,punch,stream in itertools.product(range(4),[0,1,2,16,200],
                                                          [(0,0),(4,-3),(-4,3)],streams):
            used=[]
            def random():
                value=stream[len(used)];used.append(value);r.ret(value)
            r.adapters[STUB]=random
            r.put(WEAPON+0x1a0,shots)
            r.put(ENT+0x68,bits(punch[0]));r.put(ENT+0x6c,bits(punch[1]))
            for i,value in enumerate(kicks[posture],1):r.put(STACK+i*4,bits(value))
            r.cpu.reg_write(UC_X86_REG_ECX,WEAPON)
            r.run(start,[RETURN])
            assert r.cpu.reg_read(UC_X86_REG_ESP)==STACK+32
            result=[r.get(WEAPON+0x1a0),r.get(ENT+0x68),r.get(ENT+0x6c),len(used)]
            values=[module,posture,shots,bits(punch[0]),bits(punch[1]),*stream,*result]
            records.append('K '+' '.join(map(str,values)));cases+=1
        del r,image
    output.write_text('\n'.join(records)+'\n',encoding='ascii')
    receipt=dict(selectorCases=256,recoilCases=cases,cppCompared=False,
        outputSHA256=hashlib.sha256(output.read_bytes()).hexdigest(),inputCaptures=inputs,
        seedTableSHA256=hashlib.sha256(table).hexdigest(),
        selectorBitsets=[f'0x{x:016x}' for x in bitsets],
        boundary='Original instructions and supplied CRT sequences only; host compilation/gameplay not performed.')
    output.with_suffix('.json').write_text(json.dumps(receipt,indent=2)+'\n',encoding='utf8')
    print(json.dumps(receipt,ensure_ascii=False))


if __name__=='__main__':main()
