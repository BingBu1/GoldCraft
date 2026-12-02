#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compile actual client SDK fixtures directly from the working tree; no source copies."""
import argparse,hashlib,importlib.util,json,os,re,subprocess,sys
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'tests/csol-rebuy'))
from run_sdk import windows_arguments

def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--output',type=Path,required=True)
    ap.add_argument('--baseline', type=Path, default=ROOT/'build/csol-radar-snow-20261129',
                    help='Existing client build containing compiler-env.json and obj/compile_commands.json')
    ap.add_argument('--expect-fail',action='store_true')
    ap.add_argument('--arg',action='append',default=[],help='Argument passed to the fixture executable')
    ap.add_argument('--source',type=Path,default=Path('tests/csol-balrog-family/client_sdk.cpp'))
    ap.add_argument('--extra-source',action='append',type=Path,default=[])
    a=ap.parse_args();out=a.output.resolve()
    assert out.is_relative_to(ROOT/'build')
    out.mkdir(parents=True,exist_ok=True)
    base=a.baseline.resolve()
    env=os.environ.copy()
    for key,value in json.loads((base/'compiler-env.json').read_text('utf-8-sig')).items():
        for old in list(env):
            if old.upper()==key.upper():del env[old]
        env[key]=value
    template=next(r for r in json.loads((base/'obj/compile_commands.json').read_text('utf-8-sig'))if Path(r['file']).resolve()==ROOT/'native/csol/client/weapons/skull3.cpp')
    invocation=windows_arguments(template['command'])
    compiler=Path(invocation[0])
    args=invocation[1:]
    flags=[x for x in args if x not in ('--','-c','/c')and not x.lower().endswith(('.cpp','.pch'))and not x.lower().startswith(('/fo','/fd','/yu','/yc','/fph:'))]
    source=a.source.resolve()
    assert source.is_relative_to(ROOT/'tests') and source.suffix=='.cpp'
    extras=[p.resolve() for p in a.extra_source]
    assert all(p.is_relative_to(ROOT/'native/csol/client') and p.suffix=='.cpp' for p in extras)
    before={};extraObjects=[];extraSteps=[]
    for index,extra in enumerate(extras):
        dep=out/('extra'+str(index)+'.d');obj=out/('extra'+str(index)+'.obj')
        command=[str(compiler),*flags,'/clang:-M','/clang:-MTfixture','/clang:-MF'+str(dep),str(extra)]
        pre=subprocess.run(command,cwd=ROOT,env=env,capture_output=True)
        (out/('extra'+str(index)+'-dependencies.log')).write_bytes(pre.stdout+pre.stderr)
        assert pre.returncode==0,(pre.stdout+pre.stderr).decode('utf8','replace')[-6000:]
        body=dep.read_text('utf8').replace('\\\n',' ').split(': ',1)[1]
        for p in re.findall(r'(?:\\ |[^\s])+',body):
            path=Path(p.replace('\\ ', ' ')).resolve();value=sha(path)
            assert str(path) not in before or before[str(path)]==value
            before[str(path)]=value
        command=[str(compiler),*flags,'/c',str(extra),'/Fo'+str(obj),'/Fd'+str(out/('extra'+str(index)+'.pdb'))]
        result=subprocess.run(command,cwd=ROOT,env=env,capture_output=True)
        (out/('extra'+str(index)+'-build.log')).write_bytes(result.stdout+result.stderr)
        assert result.returncode==0,(result.stdout+result.stderr).decode('utf8','replace')[-7000:]
        extraObjects.append(str(obj));extraSteps.append(dict(source=str(extra),command=command,exit=result.returncode))
    dep=out/'client.d'
    command=[str(compiler),*flags,'/clang:-M','/clang:-MTfixture','/clang:-MF'+str(dep),str(source)]
    pre=subprocess.run(command,cwd=ROOT,env=env,capture_output=True)
    (out/'dependencies.log').write_bytes(pre.stdout+pre.stderr)
    assert pre.returncode==0,(pre.stdout+pre.stderr).decode('utf8','replace')[-6000:]
    body=dep.read_text('utf8').replace('\\\n',' ').split(': ',1)[1]
    dependencies=[Path(p.replace('\\ ', ' ')).resolve()for p in re.findall(r'(?:\\ |[^\s])+',body)]
    for p in dependencies:
        value=sha(p);assert str(p) not in before or before[str(p)]==value;before[str(p)]=value
    linked={p:sha(p) for p in extraObjects}
    obj,exe=out/'client.obj',out/'client.exe'
    command=[str(compiler),*flags,str(source),'/Fo'+str(obj),'/Fd'+str(out/'client.pdb'),'/Fe'+str(exe),'-fuse-ld=lld','/link',*extraObjects,'/MACHINE:X86','/OPT:REF','/OPT:ICF','/threads:1']
    build=subprocess.run(command,cwd=ROOT,env=env,capture_output=True)
    (out/'build.log').write_bytes(build.stdout+build.stderr)
    assert build.returncode==0,(build.stdout+build.stderr).decode('utf8','replace')[-7000:]
    run=subprocess.run([str(exe),*a.arg],cwd=ROOT,capture_output=True)
    (out/'run.log').write_bytes(run.stdout+run.stderr)
    lines=run.stdout.decode('utf8','replace').strip().splitlines()
    result=json.loads(lines[-1])
    after={str(p):sha(p)for p in before}
    unchanged=before==after and all(sha(p)==value for p,value in linked.items())
    accepted=(run.returncode!=0 and result['failures']>0)if a.expect_fail else run.returncode==0 and result['failures']==0
    receipt=dict(success=accepted and unchanged,expectedFailure=a.expect_fail,compiler=sha(compiler),dependenciesUnchanged=unchanged,dependencies=before,command=command,buildExit=build.returncode,runExit=run.returncode,result=result,completeDll=False,deployment=False,liveGameplay=False)
    if extraSteps:receipt.update(extraSteps=extraSteps,linkedInputs=linked)
    (out/'receipt.json').write_text(json.dumps(receipt,ensure_ascii=False,indent=2)+'\n',encoding='utf8')
    print(json.dumps({k:v for k,v in receipt.items()if k not in ('dependencies','command')},ensure_ascii=False))
    if not receipt['success']:print(run.stderr.decode('utf8','replace')[-6000:])
    return not receipt['success']
if __name__=='__main__':raise SystemExit(main())
