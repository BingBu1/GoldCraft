#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Replay SHA-pinned original chainsaw state instructions against explicit hosts.

The reused source replay engine rejects instructions outside the IDA capture.
Engine callbacks are stand-ins: this does not execute traces, damage, rendering,
networking, sound, inventory transfer or the original base weapon implementation.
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
from replay_b3 import Image,Replay,WEAPON,OWNER,VTABLE,SERVICE,STUB,ENT,RETURN
from unicorn.x86_const import UC_X86_REG_ECX,UC_X86_REG_EIP,UC_X86_REG_ESP

OWNER_VT,PROPS,ARRAY,NOTICE,NOTICE_VT=0x670000,0x680000,0x690000,0x6a0000,0x6b0000
ADAPTER=STUB+0x1000
FLOAT_CELL=STUB+0x1100


def bits(value):
    return struct.unpack('<I',struct.pack('<f',value))[0]


CONFIG={
 'mp':dict(time=0x10612430,prop=0x105feb30,array=0x105fec50,
    mode_global=0x12278834,event_global=0x122787a4,random=0x11532980,
    reload=0x1153d830,deploy=0x1153d530,holster=0x11541b30,
    recoil=0x10c8dbd0,reserve=0x1054),
 'client':dict(time=0x2a2fc70,prop=0x1e059f0,array=0x1e05b10,
    mode_global=0x3ae8ffc,event_global=0x38ff000,random=0x2a2fc10,
    reload=0x25d5cb0,deploy=0x25d5c20,holster=0x25d2130,
    recoil=0x2634230,reserve=0x5f8)
}


class Host:
    def __init__(self,name,image,evidence):
        self.name,self.cfg=name,CONFIG[name]
        self.r=Replay(image)
        for method in evidence.values():
            self.r.admit(method['lines'],int(method['start'],16),int(method['end'],16))
        r=self.r;cpu=r.cpu
        # Explicit synthetic FLD/return adapters provide only host time and
        # proven constructor values; all weapon arithmetic remains original.
        cpu.mem_write(ADAPTER,b'\xd9\x05'+struct.pack('<I',FLOAT_CELL))
        r.adapters[ADAPTER]=lambda:None
        r.adapters[ADAPTER+6]=lambda:r.ret(0,self.float_pop)
        r.adapters[self.cfg['time']]=lambda:self.floating(self.now,0)
        r.adapters[self.cfg['prop']]=self.property
        r.adapters[self.cfg['array']]=lambda:r.ret(ARRAY)
        r.adapters[self.cfg['random']]=lambda:r.ret(self.random)
        r.adapters[self.cfg['recoil']]=lambda:r.ret(0,4)
        r.adapters[self.cfg['reload']]=self.reload
        r.adapters[self.cfg['deploy']]=self.deploy
        r.adapters[self.cfg['holster']]=lambda:self.effect(64,4)
        r.put(WEAPON,VTABLE);r.put(WEAPON+0xd0,OWNER);r.put(WEAPON+0x204,PROPS)
        r.put(OWNER,OWNER_VT);r.put(OWNER+8,ENT);r.put(ENT+0x238,ENT)
        r.put(self.cfg['mode_global'],STUB)
        r.adapters[STUB]=lambda:r.ret(SERVICE)
        r.put(SERVICE,NOTICE_VT);r.put(NOTICE_VT+0x190,STUB+16)
        r.adapters[STUB+16]=lambda:r.ret(self.mode)
        r.put(self.cfg['event_global'],STUB+32)
        r.adapters[STUB+32]=self.event
        r.put(VTABLE+0x2c0,STUB+48);r.adapters[STUB+48]=lambda:r.ret(0)
        r.put(VTABLE+0x290,STUB+64);r.adapters[STUB+64]=self.animation
        r.put(OWNER_VT+0x22c,STUB+80);r.adapters[STUB+80]=self.player_animation
        r.put(VTABLE+0x340,STUB+96);r.adapters[STUB+96]=lambda:self.effect(2)
        r.put(VTABLE+0x344,STUB+112);r.adapters[STUB+112]=lambda:self.effect(4)
        r.put(VTABLE+0x2ac,STUB+128);r.adapters[STUB+128]=lambda:self.effect(1)
        r.put(VTABLE+0x2ec,STUB+144);r.adapters[STUB+144]=lambda:r.ret(0,28)
        r.put(VTABLE+0x28c,STUB+160);r.adapters[STUB+160]=lambda:r.ret(0)
        r.put(OWNER_VT+0x244,STUB+176);r.adapters[STUB+176]=lambda:r.ret(0,8)
        r.put(VTABLE+0x2e0,STUB+192);r.adapters[STUB+192]=lambda:r.ret(100)
        if name=='mp':
            r.put(0x12227b68,NOTICE);r.put(NOTICE,NOTICE_VT)
            r.put(NOTICE_VT+0x2c,STUB+208)
            r.adapters[STUB+208]=lambda:self.effect(8,12)
        self.methods=evidence

    def stack(self,index):
        return self.r.get(self.r.cpu.reg_read(UC_X86_REG_ESP)+4*index)

    def floating(self,value,pop):
        self.float_pop=pop
        self.r.cpu.mem_write(FLOAT_CELL,struct.pack('<f',value))
        self.r.cpu.reg_write(UC_X86_REG_EIP,ADAPTER)

    def property(self):
        offset=self.r.cpu.reg_read(UC_X86_REG_ECX)-PROPS
        assert self.stack(1)==0 and offset in self.properties,(self.name,hex(offset))
        self.floating(self.properties[offset],4)

    def effect(self,flag,pop=0):
        self.flags|=flag
        self.r.ret(0,pop)

    def animation(self):
        self.anim=self.stack(1);self.r.ret(0,8)

    def player_animation(self):
        self.player_anim=self.stack(1);self.r.ret(0,4)

    def event(self):
        assert self.stack(1)==1
        self.event1,self.event2=self.stack(11),self.stack(12)
        self.r.ret(0)

    def reload(self):
        assert self.stack(1)==100 and self.stack(2)==6 and self.stack(3)==bits(3.)
        self.flags|=16
        self.r.ret(self.accepted,24)

    def deploy(self):
        self.flags|=32;self.anim=self.stack(3);self.r.ret(1,28)

    def run(self,action,row):
        clip,phase,shots,delay,p,q,i,now,mode,random,reserve,accepted=row
        self.mode,self.random,self.accepted=mode,random,accepted
        self.now=struct.unpack('<f',struct.pack('<I',now))[0]
        self.anim=self.player_anim=self.event1=self.event2=-1;self.flags=0
        r=self.r
        for offset,value in ((0x160,clip),(0x1c0,phase),(0x1a0,shots),
                             (0x134,p),(0x13c,q),(0x144,i),(0x158,2)):
            r.put(WEAPON+offset,value)
        r.cpu.mem_write(WEAPON+0x18c,bytes([delay]))
        r.put(OWNER+self.cfg['reserve']+8,reserve)
        r.cpu.reg_write(UC_X86_REG_ECX,WEAPON)
        method=self.methods[{'P':'primary','S':'secondary','I':'idle','R':'reload',
                             'D':'deploy','H':'holster'}[action]]
        r.run(int(method['start'],16),[RETURN])
        signed=lambda value:struct.unpack('<i',struct.pack('<I',value))[0]
        return [signed(r.get(WEAPON+0x160)),signed(r.get(WEAPON+0x1c0)),
                signed(r.get(WEAPON+0x1a0)),r.cpu.mem_read(WEAPON+0x18c,1)[0],
                r.get(WEAPON+0x134),r.get(WEAPON+0x13c),r.get(WEAPON+0x144),
                self.anim,self.player_anim,self.event1,self.event2,self.flags]


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--samples',type=Path,required=True)
    ap.add_argument('--evidence',type=Path,required=True)
    ap.add_argument('--output',type=Path,required=True)
    args=ap.parse_args()
    capture=json.loads(args.evidence.read_text('utf8'))
    rows=[]
    for prop in capture['parameters']:
        rows.append(f"V {int(prop['offset'],16)} {int(prop['defaultBits'],16)}")
    counts={};coverage={}
    for module,name in enumerate(('mp','client')):
        image=Image(args.samples/(name+'.dll'),name)
        host=Host(name,image,capture['functions'][name])
        host.properties={int(x['offset'],16):x['default'] for x in capture['parameters']}
        count=0
        for action in ('P','S','I','R','D','H'):
            for phase,clip,shots,delay,now in itertools.product(
                    (0,1,2,3),(-1,0,1,100),(0,2147483647),(0,1),(0.,100.125)):
                extras=((0,0,0,0),)
                if action=='P':extras=itertools.product((0,15,53),(0,),(0,),(0,))
                elif action=='S':extras=itertools.product((0,),(0,1),(0,),(0,))
                elif action=='R':extras=itertools.product((0,),(0,),(-1,0,50),(0,1))
                for mode,random,reserve,accepted in extras:
                    deadlines=(now-.125,now+.125) if action=='I' else (now+2.75,)
                    for deadline in deadlines:
                        row=[clip,phase,shots,delay,bits(1.25),bits(2.5),bits(deadline),
                             bits(now),mode,random,reserve,accepted]
                        result=host.run(action,row)
                        rows.append(' '.join(map(str,[action,module,*row,*result])))
                        count+=1
        counts[name]=count;coverage[name]=len(host.r.seen)
    out=args.output.resolve()
    if not out.is_relative_to(ROOT/'build') or out.exists():
        raise ValueError('Output must be a fresh workspace build file')
    out.parent.mkdir(parents=True,exist_ok=True)
    out.write_text('\n'.join(rows)+'\n',encoding='ascii')
    receipt={'cases':counts,'properties':len(capture['parameters']),
        'originalInstructions':coverage,'evidenceSHA256':hashlib.sha256(args.evidence.read_bytes()).hexdigest(),
        'modules':capture['modules'],'outputSHA256':hashlib.sha256(out.read_bytes()).hexdigest(),
        'boundary':'State instruction replay with explicit host adapters; no damage, rendering, audio, inventory, networking or live gameplay.'}
    out.with_suffix('.json').write_text(json.dumps(receipt,indent=2)+'\n',encoding='utf8')
    print(json.dumps(receipt))


if __name__=='__main__':
    main()
