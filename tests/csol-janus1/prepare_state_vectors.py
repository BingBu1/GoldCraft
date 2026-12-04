#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Convert the sealed original x86 replay to fixed-width comparison inputs."""
import argparse, hashlib, json, struct
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
ORIGINAL_SHA256='b646bc8676b48413f7026c3afb3a81244f9f2932d44460332e7eb17287709f57'
ENTRIES=['0x11092780','0x1108fbd0','0x1108fa70','0x1108f9e0','0x1108fd20','0x1108fb50']
def bits(value):return struct.unpack('<I',struct.pack('<f',value))[0]
def main():
 ap=argparse.ArgumentParser(description=__doc__)
 ap.add_argument('--original',type=Path,default=ROOT/'analysis/teddy-reward-janus1-20261112/child-review/state-original-replay.json')
 ap.add_argument('--output',type=Path,required=True);a=ap.parse_args();out=a.output.resolve()
 if not out.is_relative_to(ROOT/'build'):raise ValueError('Workspace output required')
 raw=a.original.read_bytes()
 if hashlib.sha256(raw).hexdigest()!=ORIGINAL_SHA256:raise ValueError('Original replay identity changed')
 data=json.loads(raw)
 if not data['success'] or data['cases']!=432:raise ValueError('Incomplete original replay')
 body=bytearray()
 for row in data['rows']:
  i,o=row['input'],row['output'];effects={x['op']:x for x in row['calls']}
  values=[ENTRIES.index(row['entry']),i['mode'],i['clip'],bits(i['counter']),bits(i['now']),bits(i['deadline']),i['coin'],
    o['mode'],o['clip'],bits(o['counter']),bits(o['deadline']),bits(o['primary']),bits(o['secondary']),bits(o['idle']),o['specialByte'],
    effects.get('animation',{}).get('args',[-1])[0],effects.get('player-animation',{}).get('arg',-1),
    effects.get('playback',{}).get('args',[0]*8+[-1])[8],int('empty' in effects),int('base-holster' in effects),row['returnLowByte']]
  body+=struct.pack('<21I',*(x&0xffffffff for x in values))
 out.mkdir(parents=True,exist_ok=True);(out/'original.bin').write_bytes(body)
 receipt=dict(success=True,cases=432,originalSHA256=ORIGINAL_SHA256,vectorSHA256=hashlib.sha256(body).hexdigest(),
   sourceSHA256=hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),boundaries=data['boundaries'])
 (out/'original.json').write_text(json.dumps(receipt,indent=2)+'\n','utf8');print(json.dumps(dict(success=True,cases=432,vectorSHA256=receipt['vectorSHA256'])))
if __name__=='__main__':main()
