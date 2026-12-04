#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Execute the original x86 SFSNIPER state branches; no game process or DLL patch."""
import argparse,hashlib,json,struct,sys
from pathlib import Path
sys.dont_write_bytecode=True
from unicorn import Uc,UC_ARCH_X86,UC_MODE_32,UC_HOOK_CODE
from unicorn.x86_const import UC_X86_REG_ESP,UC_X86_REG_ECX,UC_X86_REG_EAX,UC_X86_REG_EIP,UC_X86_REG_EBP
ROOT=Path(__file__).resolve().parents[2]
SHA='39f962f34816411e615f01e5279d914204f7fd07c5a5112b0b303acafe0308b2'
def bits(v):return struct.unpack('<I',struct.pack('<f',v))[0]
def main():
 ap=argparse.ArgumentParser(description=__doc__)
 ap.add_argument('--evidence',required=True,type=Path);ap.add_argument('--output',required=True,type=Path)
 ap.add_argument('--mp',type=Path,default=ROOT/'analysis/csol-model-20261017/samples/mp.dll')
 a=ap.parse_args();ev=a.evidence.resolve();out=a.output.resolve()
 assert out.is_relative_to(ROOT/'build');out.mkdir(parents=True,exist_ok=True)
 raw=a.mp.read_bytes();assert hashlib.sha256(raw).hexdigest()==SHA
 pe=struct.unpack_from('<I',raw,0x3c)[0];opt=pe+24
 assert raw[pe:pe+4]==b'PE\0\0' and struct.unpack_from('<H',raw,pe+4)[0]==0x14c
 assert struct.unpack_from('<H',raw,opt)[0]==0x10b
 base=struct.unpack_from('<I',raw,opt+28)[0];size=struct.unpack_from('<I',raw,opt+56)[0]
 u=Uc(UC_ARCH_X86,UC_MODE_32);u.mem_map(base,(size+4095)&~4095)
 tab=opt+struct.unpack_from('<H',raw,pe+20)[0]
 for i in range(struct.unpack_from('<H',raw,pe+6)[0]):
  row=tab+i*40;_,va,n,off=struct.unpack_from('<4I',raw,row+8);u.mem_write(base+va,raw[off:off+n])
 u.mem_map(0,4096);u.mem_map(0x500000,0x200000)
 obj,owner,pev,props,wvt,pvt=0x600000,0x601000,0x604000,0x608000,0x60a000,0x60b000
 fbuf,stack,stop=0x60c000,0x680000,0x500000
 u.mem_write(0x500100,b'\xd9\x05'+struct.pack('<I',fbuf)+b'\xc3')
 u.mem_write(0x500110,b'\xd9\x05'+struct.pack('<I',fbuf)+b'\xc2\x04\x00')
 baseline=u.context_save();scalar=json.loads((ev/'sfsniper-properties-original-replay.json').read_text('utf8'))
 assert scalar['success'] and scalar['moduleSHA256']==SHA
 default={r['fieldOffset']:r['defaultBits'] for r in scalar['rows']};assert len(default)==16
 evidence=['sfsniper-precache-primary-current.json','sfsniper-secondary-current.json','sfsniper-fire-current.json']
 allowed=set()
 for name in evidence:
  j=json.loads((ev/name).read_text('utf8'));allowed.update(int(r['addr'],16) for r in j['asm']['lines'])
 executed=set();case={};lines=[];primary=zoom=shot=0
 def d(addr):return struct.unpack('<I',u.mem_read(addr,4))[0]
 def put(addr,value):u.mem_write(addr,struct.pack('<I',value&0xffffffff))
 def ret(value=0,clean=0):
  sp=u.reg_read(UC_X86_REG_ESP);dest=d(sp);u.reg_write(UC_X86_REG_EAX,value)
  u.reg_write(UC_X86_REG_ESP,sp+4+clean);u.reg_write(UC_X86_REG_EIP,dest)
 def fp(value,clean):
  put(fbuf,value);u.reg_write(UC_X86_REG_EIP,0x500110 if clean else 0x500100)
 def hook(uc,addr,n,unused):
  sp=u.reg_read(UC_X86_REG_ESP)
  if addr==0x10612430:fp(case['now'],0);return
  if addr==0x105feb30:
   off=u.reg_read(UC_X86_REG_ECX)-props;assert d(sp+4)==0 and off in case['properties']
   fp(case['properties'][off],4);return
  if addr==0x50f000:case['enhanceCalls']+=1;ret();return
  if addr==0x50f010:case['speedCalls']+=1;ret();return
  if addr==0x11516c40:
   case['sound']=list(struct.unpack('<7I',u.mem_read(sp+4,28)));ret();return
  if case['kind']=='P' and addr in (0x1119ac30,0x11199b83):
   if addr==0x1119ac30:case['fire']=list(struct.unpack('<3I',u.mem_read(sp+4,12)))
   u.emu_stop();return
  if case['kind']=='Z' and addr==0x1119a230:u.emu_stop();return
  if case['kind']=='S' and addr==0x1119acbb:
   case['spread']=d(u.reg_read(UC_X86_REG_EBP)+8);u.emu_stop();return
  if addr in (0x500100,0x500106,0x500110,0x500116):return
  assert addr in allowed,(case['kind'],hex(addr),n)
  executed.add(addr)
 u.hook_add(UC_HOOK_CODE,hook)
 def setup(kind,config=0,now=100.):
  u.context_restore(baseline);u.mem_write(0x600000,bytes(0x10000));u.mem_write(0,bytes(4096))
  put(obj,wvt);put(owner,pvt);put(obj+0xd0,owner);put(obj+0x204,props);put(owner+8,pev)
  put(wvt+0x2f4,0x50f000);put(pvt+0x1ac,0x50f010);put(0x12227b68,0)
  put(stack,stop);u.reg_write(UC_X86_REG_ESP,stack);u.reg_write(UC_X86_REG_ECX,obj)
  values=dict(default)
  if config:
   for off,value in [(0x188,1.625),(0x268,.75),(0x2a0,.125),(0x2d8,.0625),(0x310,.03125),(0x348,.015625)]:values[off]=bits(value)
  case.clear();case.update(kind=kind,now=bits(now),properties=values,enhanceCalls=0,speedCalls=0)
 def run(entry):
  u.emu_start(entry,stop,count=10000)
  assert u.reg_read(UC_X86_REG_EIP)!=stop,'unexpected complete function instead of evidence boundary'
 for row in scalar['rows']:lines.append('D '+str(row['fieldOffset'])+' '+str(row['defaultBits']))
 speeds=[0.,1.,9.999,10.,10.001,119.999,120.,120.001,300.]
 vectors=[(s,0.) for s in speeds]+[(0.,s) for s in speeds]+[(6.,8.),(8.,6.),(72.,96.),(-72.,-96.),(100.,100.),(-300.,1.)]
 for config in (0,1):
  for flags in (0,0x200,0x4000,0x4200):
   for x,y in vectors:
    for next_attack in (99.,100.,100.125):
     setup('P',config);put(obj+0x134,bits(next_attack));put(pev+0x1c8,flags)
     put(pev+0x20,bits(x));put(pev+0x24,bits(y));run(0x11199980)
     fired='fire' in case
     if fired:
      spread,cycle,last=case['fire'];assert last==0 and case['enhanceCalls']==1
     else:spread=cycle=0;assert case['enhanceCalls']==0
     lines.append('P '+' '.join(map(str,[config,flags,bits(x),bits(y),bits(next_attack),bits(100.),int(fired),spread,cycle])))
     primary+=1
 for fov in (-5,0,15,16,34,35,36,89,90,91):
  setup('Z');put(owner+0xfc4,fov);put(pev+0x244,bits(float(fov)));run(0x1119a070)
  result=d(owner+0xfc4);view=d(pev+0x244);deadline=d(obj+0x13c)
  snd=case['sound'];assert case['speedCalls']==1 and case['enhanceCalls']==1
  assert snd[1:2]==[3] and snd[3:]==[bits(.2),bits(2.4),0,100]
  assert deadline==bits(100.+.3) and view==bits(float(result))
  assert bytes(u.mem_read(snd[2],26)).startswith(b'weapons/sfsniper_zoom.wav\0')
  lines.append('Z '+' '.join(map(str,[fov,result,view])));zoom+=1
 for spread in (0.,.04,.5,1.23):
  for fov in (90,35,15):
   setup('S');put(pev+0x244,bits(float(fov)));put(owner+0xfc4,fov)
   put(stack+4,bits(spread));put(stack+8,bits(2.6));put(stack+12,0);run(0x1119ac30)
   if fov!=90:assert d(owner+0xc90)==fov and d(owner+0xc94)&255==1 and d(owner+0xfc4)==90
   lines.append('S '+' '.join(map(str,[bits(spread),int(fov!=90),case['spread']])));shot+=1
 fixture=out/'original.txt';fixture.write_text('\n'.join(lines)+'\n',encoding='ascii')
 receipt=dict(success=True,moduleSHA256=SHA,primaryCases=primary,zoomCases=zoom,shotSpreadCases=shot,
  originalInstructions=len(executed),fixtureSHA256=hashlib.sha256(fixture.read_bytes()).hexdigest(),
  instructionRecords={n:hashlib.sha256((ev/n).read_bytes()).hexdigest() for n in evidence},
  boundary='Original instruction execution up to Fire dispatch, post-secondary clock write, and pre-ammo shot spread. Property/time/engine ABIs are explicit injected inputs. Does not validate ballistics, reload, enhancement mutation, complete DLL or gameplay.')
 (out/'original.json').write_text(json.dumps(receipt,ensure_ascii=False,indent=2)+'\n',encoding='utf8')
 print(json.dumps(receipt,ensure_ascii=False))
if __name__=='__main__':main()
