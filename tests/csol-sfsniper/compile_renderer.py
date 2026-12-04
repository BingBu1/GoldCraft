#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compile the actual renderer TU with the current pinned client SDK command."""
import argparse,hashlib,json,os,re,subprocess,sys
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'tests/csol-rebuy'))
from run_sdk import windows_arguments
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def main():
 ap=argparse.ArgumentParser(description=__doc__);ap.add_argument('--baseline',type=Path,default=ROOT/'build/csol-radar-snow-20261129');ap.add_argument('--output',type=Path,required=True);a=ap.parse_args()
 out=a.output.resolve();assert out.is_relative_to(ROOT/'build');out.mkdir(parents=True,exist_ok=True);env=os.environ.copy()
 for key,value in json.loads((a.baseline/'compiler-env.json').read_text('utf-8-sig')).items():
  for old in list(env):
   if old.upper()==key.upper():del env[old]
  env[key]=value
 template=next(x for x in json.loads((a.baseline/'obj/compile_commands.json').read_text('utf-8-sig'))if Path(x['file']).resolve()==ROOT/'native/csol/client/weapons/skull3.cpp')
 invocation=windows_arguments(template['command']);compiler=invocation[0]
 flags=[x for x in invocation[1:]if x not in ('--','-c','/c')and not x.lower().endswith(('.cpp','.pch'))and not x.lower().startswith(('/fo','/fd','/yu','/yc','/fph:'))]
 source=ROOT/'native/csol/client/weapons/sfsniper_scope.cpp';dep=out/'renderer.d';obj=out/'renderer.obj'
 scan=[compiler,*flags,'/clang:-M','/clang:-MTfixture','/clang:-MF'+str(dep),str(source)]
 read=subprocess.run(scan,cwd=ROOT,env=env,capture_output=True);(out/'dependencies.log').write_bytes(read.stdout+read.stderr);assert read.returncode==0
 text=dep.read_text('utf8').replace('\\\n',' ').split(': ',1)[1]
 paths=[Path(p.replace('\\ ', ' ')).resolve()for p in re.findall(r'(?:\\ |[^\s])+',text)];before={str(p):sha(p)for p in paths}
 command=[compiler,*flags,'/c',str(source),'/Fo'+str(obj),'/Fd'+str(out/'renderer.pdb')]
 build=subprocess.run(command,cwd=ROOT,env=env,capture_output=True);(out/'build.log').write_bytes(build.stdout+build.stderr)
 unchanged=all(sha(p)==value for p,value in before.items());result=dict(success=build.returncode==0 and unchanged,compileExit=build.returncode,dependenciesUnchanged=unchanged,
  dependencies=before,command=command,source=str(source),objectSHA256=sha(obj)if build.returncode==0 else None,completeDll=False,graphics=False,deployment=False,liveGameplay=False)
 (out/'receipt.json').write_text(json.dumps(result,ensure_ascii=False,indent=2)+'\n',encoding='utf8');print(json.dumps({k:v for k,v in result.items()if k not in ('dependencies','command')}))
 return not result['success']
if __name__=='__main__':raise SystemExit(main())
