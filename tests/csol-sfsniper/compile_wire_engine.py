#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build current ReHLDS clientdata/delta code against the verified engine object set."""
import argparse, hashlib, json, os, re, subprocess, sys
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'tests/csol-rebuy'))
from run_sdk import windows_arguments

def sha(path):
    with Path(path).open('rb') as stream:return hashlib.file_digest(stream,'sha256').hexdigest()

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--output',type=Path,required=True)
    ap.add_argument('--baseline',type=Path,default=ROOT/'build/balrog-family-20261130/family-wire-b1-20261202')
    ap.add_argument('--tlog',type=Path,default=ROOT/'build/scenario-body-stains-20261120/permanent-engine-cache/obj/ReHLDS/Release/ReHLDS.tlog/clang-cl.command.1.tlog')
    args=ap.parse_args();out=args.output.resolve();base=args.baseline.resolve()
    if not out.is_relative_to(ROOT/'build'):raise ValueError('Workspace build output required')
    out.mkdir(parents=True,exist_ok=True)
    env=os.environ.copy()
    for key,value in json.loads((ROOT/'build/csol-radar-snow-20261129/compiler-env.json').read_text('utf-8-sig')).items():
        for old in list(env):
            if old.upper()==key.upper():del env[old]
        env[key]=value
    env['PATH']=str(ROOT/'sandbox/cs-server/Half-Life')+os.pathsep+env.get('PATH','')
    compiler=Path(json.loads((ROOT/'.tools/clang-toolchain.json').read_text('utf-8-sig'))['root'])/'bin/clang-cl.exe'
    linker=compiler.with_name('lld-link.exe')
    entries=args.tlog.read_text('utf16').splitlines();cwd=ROOT/'external/ReHLDS/rehlds/msvc'
    def flags(name):
        index=next(i for i,line in enumerate(entries) if line.lower().endswith(name.lower()))
        raw=windows_arguments('unused '+entries[index+1])[1:]
        return [x for x in raw if not x.lower().endswith(('.cpp','.c','.pch')) and not x.lower().startswith(('/fo','/fd','/yu','/yc'))]+['/Y-']
    inputs={str(Path(__file__).resolve()):sha(__file__)};objects={};steps=[]
    def run(name,command,directory=cwd):
        result=subprocess.run(list(map(str,command)),cwd=directory,env=env,capture_output=True)
        (out/(name+'.log')).write_bytes(result.stdout+result.stderr)
        if result.returncode:raise RuntimeError(name+': '+(result.stdout+result.stderr).decode('utf8','replace')[-6000:])
        return result
    for source,name,template in [(ROOT/'tests/csol-sfsniper/wire_engine.cpp','wire_engine','sv_main.cpp'),
                                 (ROOT/'external/ReHLDS/rehlds/engine/sv_main.cpp','sv_main','sv_main.cpp'),
                                 (ROOT/'external/ReHLDS/rehlds/engine/delta.cpp','delta','delta.cpp')]:
        arguments=flags(template);dep=out/(name+'.d')
        run(name+'-deps',[compiler,*arguments,'/clang:-M','/clang:-MTfixture','/clang:-MF'+str(dep),source])
        body=dep.read_text('utf8').replace('\\\n',' ').split(': ',1)[1]
        for p in re.findall(r'(?:\\ |[^\s])+',body):
            path=(cwd/p.replace('\\ ',' ')).resolve();value=sha(path)
            if str(path) in inputs and inputs[str(path)]!=value:raise RuntimeError('Concurrent source change')
            inputs[str(path)]=value
        obj=out/(name+'.obj');command=[compiler,*arguments,'/Fo'+str(obj),'/Fd'+str(out/'engine.pdb'),source]
        run(name,command);objects[name]=obj;steps.append(dict(source=str(source),command=list(map(str,command))))
    baseline=json.loads((base/'swds-link.json').read_bytes())['inputs']
    if any(sha(path)!=value for path,value in baseline.items()):raise RuntimeError('Engine baseline object changed')
    raw=windows_arguments('unused '+' '.join((base/'swds.rsp').read_text('utf8').splitlines()))[1:]
    omit=('/out:','/pdb:','/implib:','/def:','/manifest','/lldltocache:','/subsystem:','/debug','/threads:','/opt:lldltojobs=')
    inherited=[];found=set()
    for item in raw:
        if item.lower()=='/dll' or item.lower().startswith(omit) or item.lower().startswith('/export:wire'):continue
        stem=Path(item).stem.lower()
        if item.lower().endswith('.obj') and stem=='engine_wire':continue
        if item.lower().endswith('.obj') and stem in objects:
            inherited.append(str(objects[stem]));found.add(stem)
        else:inherited.append(item)
    if found!={'sv_main','delta'}:raise RuntimeError('Require exactly the original network objects: '+str(found))
    exe=out/'engine-wire.exe';response=out/'engine.rsp'
    inherited += [str(objects['wire_engine']),'/OUT:'+str(exe),'/SUBSYSTEM:CONSOLE','/MACHINE:X86','/OPT:REF','/OPT:ICF','/threads:1','/opt:lldltojobs=1','/lldltocache:'+str(out/'lto-cache')]
    response.write_text(subprocess.list2cmdline(inherited),'utf8')
    linked={p:sha(p) for p in inherited if Path(p).is_absolute() and Path(p).suffix.lower() in ('.obj','.lib','.res')}
    run('link',[linker,'@'+str(response)],ROOT)
    if any(sha(p)!=h for p,h in (inputs|linked).items()):raise RuntimeError('Build inputs changed')
    schema=ROOT/'sandbox/cs-server/Half-Life/cstrike/delta.lst';packed=out.parent/'packed.bin';decoded=out.parent/'decoded.bin'
    result=run('run',[exe,schema,packed,decoded],out)
    receipt=dict(success=True,inputs=inputs,linkedInputs=linked,steps=steps,executableSHA256=sha(exe),
        schemaSHA256=sha(schema),packedSHA256=sha(packed),decodedSHA256=sha(decoded),result=json.loads(result.stdout),
        currentNetworkSources=True,deployment=False,liveGameplay=False)
    (out/'receipt.json').write_text(json.dumps(receipt,indent=2)+'\n','utf8')
    print(json.dumps({k:v for k,v in receipt.items() if k not in ('inputs','linkedInputs','steps')}))
if __name__=='__main__':main()
