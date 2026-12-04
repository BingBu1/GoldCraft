#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Losslessly prepare the hash-pinned original rail scope; no runtime movie decoder."""
import argparse,hashlib,io,json,os,struct,subprocess,tempfile
from pathlib import Path
from PIL import Image
ROOT=Path(__file__).resolve().parents[2]
SOURCE_SHA='d2981240a9f47429c631de6e3babb3f08370de4d7f3ff43438fe5c43b212b803'
def digest(b):return hashlib.sha256(b).hexdigest()
def emit(target,payload,root):
 target.parent.mkdir(parents=True,exist_ok=True)
 if not target.resolve().is_relative_to(root) or target.is_symlink():raise ValueError('scope output escaped its owned directory')
 if target.exists() and digest(target.read_bytes())==digest(payload):return
 temporary=None
 try:
  with tempfile.NamedTemporaryFile(dir=target.parent,prefix='.sfscope-',delete=False) as stream:
   temporary=Path(stream.name);stream.write(payload);stream.flush();os.fsync(stream.fileno())
  temporary.replace(target) # Replaces one directory entry; never truncates a shared immutable inode.
 finally:
  if temporary is not None and temporary.exists():temporary.unlink()
def main():
 ap=argparse.ArgumentParser(description=__doc__);ap.add_argument('--common',type=Path,required=True)
 ap.add_argument('--ffmpeg',type=Path,required=True);ap.add_argument('--output',type=Path,required=True);a=ap.parse_args()
 out=a.output.resolve();assert out.is_relative_to(ROOT/'build');out.mkdir(parents=True,exist_ok=True)
 source=a.common/'sprites/sfscope.bik';raw=source.read_bytes()
 assert digest(raw)==SOURCE_SHA and raw[:4]==b'BIKi'
 metadata=tuple(struct.unpack_from('<I',raw,i)[0] for i in (8,20,24,28,32));assert metadata==(61,512,512,30,1),metadata
 command=[str(a.ffmpeg),'-v','error','-threads','1','-i',str(source),'-threads','1','-f','rawvideo','-pix_fmt','rgba','-']
 decoded=subprocess.run(command,check=True,capture_output=True).stdout;assert len(decoded)==61*512*512*4
 # Eight-by-eight power-of-two atlas. The consumer clamps per-cell sample
 # coordinates before atlas mapping, matching each original texture's clamp.
 atlas=Image.new('RGBA',(4096,4096));frames=[]
 for i in range(61):
  block=decoded[i*512*512*4:(i+1)*512*512*4];frame=Image.frombytes('RGBA',(512,512),block)
  atlas.paste(frame,((i%8)*512,(i//8)*512));frames.append(digest(block))
 target=out/'sprites/csol/sfsniper_scope.tga';target.parent.mkdir(parents=True,exist_ok=True)
 encoded=io.BytesIO();atlas.save(encoded,format='TGA',compression='tga_rle');payload=encoded.getvalue()
 with Image.open(io.BytesIO(payload)) as restored:
  restored.load();assert restored.mode=='RGBA' and restored.size==(4096,4096)
  for i,expected in enumerate(frames):
   x,y=(i%8)*512,(i//8)*512;assert digest(restored.crop((x,y,x+512,y+512)).tobytes())==expected
 emit(target,payload,out)
 originals=[]
 for name,identity in [('sprites/scope_square.tga','6ab650bcce5bfdc060e28fbf50c06314e0b6723ef8c7eed40ba5f886978d5b35'),
  ('sprites/sfscopetarget.tga','12a4653f2268db49b4adf0e0de458a235e839e9c91414cdef106301d60cbba89')]:
  data=(a.common/name).read_bytes();assert digest(data)==identity
  emit(out/name,data,out);originals.append(dict(path=name,sha256=identity,bytes=len(data)))
 result=dict(source=str(source),sourceSHA256=SOURCE_SHA,sourceMetadata=metadata,frames=61,rate=30,
  path='sprites/csol/sfsniper_scope.tga',sha256=digest(target.read_bytes()),bytes=target.stat().st_size,
  decodedSHA256=digest(decoded),alphaRange=[min(decoded[3::4]),max(decoded[3::4])],verifiedFrameSHA256=frames,
  command=command,ffmpegSHA256=digest(a.ffmpeg.read_bytes()),originalResources=originals,runtimeDecode=False,liveGameplay=False)
 emit(out/'manifest.json',(json.dumps(result,ensure_ascii=False,indent=2)+'\n').encode('utf8'),out)
 print(json.dumps({k:result[k]for k in ['frames','rate','path','sha256','bytes','alphaRange','runtimeDecode','liveGameplay']}))
if __name__=='__main__':main()
