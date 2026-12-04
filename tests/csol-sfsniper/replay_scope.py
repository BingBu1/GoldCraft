#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Replay the original x86 rail-scope geometry and real-time Bink clock."""
import argparse,hashlib,json,math,struct
from pathlib import Path
from unicorn import Uc,UC_ARCH_X86,UC_MODE_32,UC_HOOK_CODE
from unicorn.x86_const import UC_X86_REG_EIP,UC_X86_REG_EAX,UC_X86_REG_EBX,UC_X86_REG_ECX,UC_X86_REG_EDI,UC_X86_REG_ESI,UC_X86_REG_EBP,UC_X86_REG_ESP
ROOT=Path(__file__).resolve().parents[2]
SHA='f4145136edbd229c219ea793bb3a6dcacea0b406ccc1e610138abbb8063bcbfd'
def f(v):return struct.unpack('<f',struct.pack('<f',v))[0]
def bits(v):return struct.unpack('<I',struct.pack('<f',v))[0]
def main():
 ap=argparse.ArgumentParser(description=__doc__);ap.add_argument('--evidence',required=True,type=Path);ap.add_argument('--output',required=True,type=Path);a=ap.parse_args()
 out=a.output.resolve();assert out.is_relative_to(ROOT/'build');out.mkdir(parents=True,exist_ok=True)
 raw=(ROOT/'analysis/csol-model-20261017/samples/client.dll').read_bytes();assert hashlib.sha256(raw).hexdigest()==SHA
 pe=struct.unpack_from('<I',raw,60)[0];op=pe+24;base=struct.unpack_from('<I',raw,op+28)[0];size=struct.unpack_from('<I',raw,op+56)[0]
 assert struct.unpack_from('<H',raw,pe+4)[0]==0x14c
 u=Uc(UC_ARCH_X86,UC_MODE_32);u.mem_map(base,(size+4095)&~4095);tab=op+struct.unpack_from('<H',raw,pe+20)[0]
 for i in range(struct.unpack_from('<H',raw,pe+6)[0]):
  vs,va,n,p=struct.unpack_from('<4I',raw,tab+i*40+8);u.mem_write(base+va,raw[p:p+n])
 ram=0x6000000;u.mem_map(ram,0x20000);obj=ram+0x1000;weapon=ram+0x2000;sys=ram+0x3000;vt=ram+0x4000;pixel=ram+0x5000;fp=ram+0x6000;stack=ram+0x18000;stop=ram+0x100
 def put(p,v):u.mem_write(p,struct.pack('<I',v&0xffffffff))
 def d(p):return struct.unpack('<I',u.mem_read(p,4))[0]
 def fl(p):return struct.unpack('<f',u.mem_read(p,4))[0]
 def ret(value=0):
  sp=u.reg_read(UC_X86_REG_ESP);dest=d(sp);u.reg_write(UC_X86_REG_EAX,value);u.reg_write(UC_X86_REG_ESP,sp+4);u.reg_write(UC_X86_REG_EIP,dest)
 def skip(n,end):u.reg_write(UC_X86_REG_ESP,u.reg_read(UC_X86_REG_ESP)+n);u.reg_write(UC_X86_REG_EIP,end)
 u.mem_write(ram+0x200,b'\xd9\x05'+struct.pack('<I',fp)+b'\xc3')
 u.mem_write(ram+0x220,b'\xdd\xd8\xdd\xd8\xd9\x05'+struct.pack('<I',fp)+b'\xc3')
 allowed=set(int(r['addr'],16)for r in json.loads((a.evidence/'sfsniper-scope-renderer-instructions-complete.json').read_text('utf8'))['rows'])
 allowed.update(int(r['addr'],16)for r in json.loads((a.evidence/'sfsniper-bink-advance-current.json').read_text('utf8'))['asm']['lines'])
 executed=set();now=0;clockRows=0;geometryRows=0;gotos=0;mode=''
 def hook(uc,addr,n,unused):
  nonlocal gotos
  if addr==0x2c7c660:ret(sys);return
  if addr==ram+0x300:put(fp,bits(now));u.reg_write(UC_X86_REG_EIP,ram+0x200);return
  if addr==0x2da8987:
   duration=fl(obj+0x10);value=math.fmod(float(f(fl(obj+0x2c)-duration)),float(duration));put(fp,bits(value));u.reg_write(UC_X86_REG_EIP,ram+0x220);return
  if addr==0x2d18681:gotos+=1;skip(12,0x2d18687);return
  if addr==0x2d18689:skip(4,0x2d1868f);return
  if addr==0x2d186a4:u.mem_write(pixel,b'\x01\x02\x03\x4d');skip(28,0x2d186aa);return
  if addr>=ram:return
  assert addr in allowed,hex(addr);executed.add(addr)
 u.hook_add(UC_HOOK_CODE,hook);saved=u.context_save();rows=[]
 def run(start,end):u.emu_start(start,end,count=500000)
 for width,height in [(640,480),(800,600),(1024,768),(1280,720),(1280,960),(1365,767),(1920,1080),(2560,1440),(3440,1440),(5120,2160),(720,1280)]:
  for expanded in (0,1):
   u.context_restore(saved);u.mem_write(ram+0x1000,bytes(0x5000));u.reg_write(UC_X86_REG_EBP,stack);u.reg_write(UC_X86_REG_ESP,stack-0x200);u.reg_write(UC_X86_REG_EBX,obj)
   put(0x3c491ac,width);put(0x3c491b0,height);put(0x3c2cbc0,0);put(stack+8,bits(10))
   run(0x2ab8641,0x2ab86f4);put(stack-0x6c,256);run(0x2ab881d,0x2ab885a)
   geometry=[struct.unpack('<i',u.mem_read(stack-p,4))[0]for p in (0x50,0x58,0x60,0x5c,0x4c,0x48)]
   scales=[d(stack-0x54),d(stack-0x64)];put(0x3c2cbc0,weapon);put(weapon+0x2dc,obj);put(weapon+0x9c,181)
   run(0x2ab8e2a,0x2ab8ebe);sp=u.reg_read(UC_X86_REG_ESP);movie=list(struct.unpack('<4i',u.mem_read(sp,16)))
   put(stack-0x4c,85);put(stack-0x48,85);u.reg_write(UC_X86_REG_EDI,height//16);u.reg_write(UC_X86_REG_ECX,weapon)
   run(0x2ab9048 if expanded else 0x2ab908a,0x2ab9147)
   target=[u.reg_read(UC_X86_REG_ESI),u.reg_read(UC_X86_REG_EDI),u.reg_read(UC_X86_REG_ECX),u.reg_read(UC_X86_REG_EAX)]
   rows.append('G '+' '.join(map(str,[width,height,expanded,*geometry,*movie,*target,*scales])));geometryRows+=1
 for startTime in (0.,1000.,65536.):
  u.context_restore(saved);u.mem_write(obj,bytes(0x100));put(obj,ram+0x7000);put(obj+4,1);put(obj+8,1);put(obj+0x10,bits(f(61/30)))
  put(obj+0x14,61);put(obj+0x18,0);put(obj+0x20,bits(30));put(obj+0x24,1);put(obj+0x28,0xffffffff);put(obj+0x30,bits(startTime));put(obj+0x34,bits(1));put(obj+0x38,pixel);put(obj+0x40,1)
  put(sys,vt);put(vt+0x18,ram+0x300);rows.append('S '+str(bits(startTime)));now=startTime
  for i in range(600):
   now=f(now+(0.001 if i%17==0 else 0.5 if i%37==0 else 0.016666667));u.reg_write(UC_X86_REG_ESP,stack);put(stack,stop);put(stack+4,obj)
   run(0x2d185a0,stop);rows.append('C '+' '.join(map(str,[bits(now),d(obj+0x28),d(obj+0x2c)])));clockRows+=1
 (out/'vectors.txt').write_text('\n'.join(rows)+'\n',encoding='utf8')
 result=dict(success=True,moduleSHA256=SHA,geometryCases=geometryRows,clockCases=clockRows,binkGotoCalls=gotos,executedInstructions=len(executed),
  addresses=[hex(x)for x in sorted(executed)],boundary='Original geometry slices and clock instructions; controlled VGUI time and Bink imports; scalar fmod callback; not graphics or gameplay')
 (out/'original.json').write_text(json.dumps(result,ensure_ascii=False,indent=2)+'\n',encoding='utf8');print(json.dumps({k:v for k,v in result.items()if k!='addresses'}))
if __name__=='__main__':main()
