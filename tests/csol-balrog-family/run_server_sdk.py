#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Link actual weapon methods to a hash-verified server SDK object set; never create a DLL."""
import argparse,hashlib,json,os,re,subprocess,sys
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'tests/csol-rebuy'))
from run_sdk import windows_arguments

def sha(path):return hashlib.sha256(Path(path).read_bytes()).hexdigest()
def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--output',required=True,type=Path)
    ap.add_argument('--baseline',required=True,type=Path)
    ap.add_argument('--source',type=Path,default=Path('tests/csol-balrog-family/server_sdk.cpp'))
    ap.add_argument('--extra-source',action='append',type=Path,default=[])
    ap.add_argument('--reuse-from',type=Path,help='Reuse matching compiled units from this hash-checked receipt')
    ap.add_argument('--arg', action='append', default=[], help='Argument passed to the fixture executable')
    ap.add_argument('--isolated-runtime',action='store_true',help='Run in the output directory with its own cstrike settings')
    ap.add_argument('--tlog', type=Path, help='MSBuild clang-cl command log from the server build')
    ap.add_argument('--sdk-adapter', type=Path, help='Directory containing generated server SDK test headers')
    a=ap.parse_args();out=a.output.resolve();base=a.baseline.resolve()
    fixture = a.source.resolve()
    balrog_fixture = fixture.is_relative_to(ROOT / 'tests/csol-balrog-family')
    chainsaw_fixture = fixture.is_relative_to(ROOT / 'tests/csol-chainsaw') and fixture.suffix == '.cpp'
    catalog_fixture = fixture.suffix == '.cpp' and any(
        fixture.is_relative_to(ROOT / 'tests' / directory)
        for directory in ('csol-sfsniper', 'csol-janus1')
    )
    if not (balrog_fixture or chainsaw_fixture or catalog_fixture):
        ap.error('--source must be a Balrog fixture or a .cpp fixture under tests/csol-chainsaw, tests/csol-sfsniper or tests/csol-janus1')
    assert out.is_relative_to(ROOT/'build');out.mkdir(parents=True,exist_ok=True)
    previous=json.loads(a.reuse_from.read_text('utf8')) if a.reuse_from else {}
    baseline=json.loads((base/'objects.json').read_text('utf8'))
    changed=[rel for rel,h in baseline.items()if sha(ROOT/rel)!=h]
    assert not changed,changed
    llvm_root = os.environ.get('GOLDCRAFT_LLVM_ROOT')
    if not llvm_root:
        llvm_root = json.loads((ROOT / '.tools/clang-toolchain.json').read_text('utf-8-sig'))['root']
    compiler = Path(llvm_root) / 'bin' / 'clang-cl.exe'
    linker=compiler.parent/'lld-link.exe'
    vs=Path('C:/Program Files/Microsoft Visual Studio/18/Enterprise/VC/Tools/MSVC/14.51.36231')
    sdk=Path('C:/Program Files (x86)/Windows Kits/10')
    env=os.environ|{'INCLUDE':';'.join(map(str,[vs/'include',*[sdk/'Include/10.0.26100.0'/p for p in ('ucrt','shared','um','winrt','cppwinrt')]])), 'LIB':';'.join(map(str,[vs/'lib/x86',sdk/'Lib/10.0.26100.0/ucrt/x86',sdk/'Lib/10.0.26100.0/um/x86']))}
    tlog=ROOT/'build/at-attack-vote-20261127/server/obj/ReGameDLL/Release/ReGameDLL.tlog/clang-cl.command.1.tlog'
    if a.tlog:
        tlog = a.tlog.resolve()
    entries = tlog.read_text('utf16').splitlines()
    adapter = a.sdk_adapter.resolve() if a.sdk_adapter else ROOT / 'build/custom-monster-buffs-20261120/sdk-adapter'
    upstream_weapons = ROOT / 'external/ReGameDLL_CS/regamedll/dlls/weapons.cpp'
    catalog_sources = {
        ROOT / 'native/csol/buy_menu.cpp',
        ROOT / 'external/ReGameDLL_CS/regamedll/dlls/client.cpp',
    }
    extras = [p.resolve() for p in a.extra_source]
    allowed_extras = {ROOT / 'native/csol/server/scenario/core/scenario_messages.cpp',
                      ROOT / 'native/csol/server/scenario/core/scenario_player_runtime.cpp',
                      ROOT / 'native/csol/server/scenario/monsters/scenario_monster_damage.cpp'}
    if chainsaw_fixture:
        allowed_extras.add(upstream_weapons)
    if catalog_fixture:
        allowed_extras.update(catalog_sources)
    for source in extras:
        if source not in allowed_extras and not source.is_relative_to(ROOT / 'native/csol/server/weapons'):
            ap.error(f'Unsupported SDK source: {source}')

    def switches_from(entry_index):
        return windows_arguments('unused ' + entries[entry_index + 1])[1:]

    def sdk_flags(switches):
        return [s for s in switches if not s.lower().endswith(('.cpp', '.pch'))
                and not s.lower().startswith(('/fo', '/fd', '/yu', '/yc', '/fph:'))] + ['/Y-', '/I' + str(adapter)]

    default_index = next(i for i, line in enumerate(entries) if line.lower().endswith('wpn_skull3.cpp'))
    flags = sdk_flags(switches_from(default_index))
    args = windows_arguments('unused ' + ' '.join((base / 'server.rsp').read_text('utf8').splitlines()))[1:]
    sources = [fixture, ROOT / 'native/csol/server/weapons/weapon_call_guard.cpp',
               ROOT / 'native/csol/server/weapons/skull3_ballistics.cpp', *extras]
    object_names = {src: src.with_suffix('.obj').name for src in sources}
    source_flags = {}
    for src in set(extras) & (catalog_sources | {upstream_weapons}):
        entries_for_source = [i for i, line in enumerate(entries) if line.startswith('^') and Path(line[1:]) == src]
        if len(entries_for_source) != 1:
            ap.error(f'Expected one compiler log entry for {src}, found {len(entries_for_source)}')
        switches = switches_from(entries_for_source[0])
        source_flags[src] = sdk_flags(switches)
        if src == upstream_weapons:
            continue

        # The catalog and the server menu are both buy_menu.cpp. MSBuild names
        # the catalog object explicitly with /Fo and leaves the other at its default.
        outputs = [s[3:] for s in switches if s.lower().startswith('/fo')]
        if len(outputs) != 1 or not outputs[0]:
            ap.error(f'Expected one /Fo output in the compiler log for {src}')
        output = outputs[0]
        if output.endswith((os.sep, '/')):
            name = src.with_suffix('.obj').name
        elif Path(output).suffix.lower() == '.obj':
            name = Path(output).name
        else:
            ap.error(f'Unrecognized /Fo object output for {src}: {output}')
        inherited = [ROOT / x for x in args if Path(x).name.lower() == name.lower()]
        sealed = [ROOT / x for x in baseline if Path(x).name.lower() == name.lower()]
        if len(inherited) != 1 or inherited != sealed:
            ap.error(f'Expected one matching {name} in server.rsp and objects.json for {src}')
        object_names[src] = name.lower()
    if len({name.lower() for name in object_names.values()}) != len(sources):
        ap.error('Requested SDK sources produce the same output object')
    deps={};steps=[];objects=[]
    for src in sources:
        obj = out / object_names[src]
        dep = obj.with_suffix('.d')
        unit_flags = source_flags.get(src, flags)
        command=[str(compiler),*unit_flags,'/clang:-M','/clang:-MTfixture','/clang:-MF'+str(dep),str(src)]
        pre=subprocess.run(command,cwd=ROOT,env=env,capture_output=True)
        assert pre.returncode==0,(pre.stdout+pre.stderr).decode('utf8','replace')[-5000:]
        body=dep.read_text('utf8').replace('\\\n',' ').split(': ',1)[1]
        unitDeps={}
        for p in re.findall(r'(?:\\ |[^\s])+',body):
            path=Path(p.replace('\\ ',' ')).resolve();current=sha(path)
            assert str(path)not in deps or deps[str(path)]==current,'dependency changed between SDK compilations: '+str(path)
            deps[str(path)]=current;unitDeps[str(path)]=current
        command=[str(compiler),*unit_flags,'/Fo'+str(obj),'/Fd'+str(out/'sdk.pdb'),str(src)]
        def normalized(args):
            return [str(x) for x in args if not str(x).lower().startswith(('/fo','/fd'))]
        cached=None
        for step in previous.get('steps',[]):
            prior=step.get('command',[])
            if step.get('exit') or normalized(prior)!=normalized(command): continue
            outputs=[Path(x[3:]) for x in prior if x.lower().startswith('/fo')]
            if len(outputs)!=1: continue
            candidate=outputs[0]
            if (candidate.is_file() and previous.get('linkedInputs',{}).get(str(candidate))==sha(candidate)
                and all(previous.get('dependencies',{}).get(path)==value for path,value in unitDeps.items())):
                cached=candidate;break
        if cached:
            objects.append(str(cached));steps.append({'name':src.stem,'command':prior,'exit':0,'reused':True})
            print(src.stem,'reused',flush=True)
            continue
        r=subprocess.run(command,cwd=ROOT,env=env,capture_output=True)
        obj.with_suffix('.log').write_bytes(r.stdout+r.stderr)
        print(src.stem,r.returncode,flush=True)
        assert r.returncode==0,(r.stdout+r.stderr).decode('utf8','replace')[-7000:]
        objects.append(str(obj));steps.append({'name':src.stem,'command':command,'exit':r.returncode})
    remove=('/out:','/pdb:','/implib:','/def:','/natvis:','/ltcgout:','/manifest','/lldltocache:','/subsystem:','/debug')
    rebuilt = {Path(object_names[src]).stem.lower() for src in sources[1:]}
    if balrog_fixture:
        # The Balrog fixtures supply their own weapon implementations.
        rebuilt.update({'wpn_balrog1', 'wpn_balrog3', 'wpn_balrog5', 'wpn_balrog7', 'wpn_balrog9', 'balrog_source_state'})
    else:
        for unit in ('wpn_chainsaw', 'wpn_sfsniper', 'wpn_janus1'):
            if str(ROOT / 'native/csol/server/weapons' / (unit + '.cpp')) in deps:
                rebuilt.add(unit)
    if upstream_weapons in extras:
        inherited = {Path(x) for x in args if Path(x).name.lower() == 'weapons.obj'}
        if len(inherited) > 1:
            ap.error('The baseline has multiple different weapons.obj inputs')
    args = [x for x in args if x.lower() != '/dll' and not x.lower().startswith(remove)
            and not (Path(x).suffix.lower() == '.obj' and Path(x).stem.lower() in rebuilt)]
    cache=Path(previous.get('ltoCache',a.reuse_from.parent/'lto-cache')) if a.reuse_from else out/'lto-cache'
    assert cache.resolve().is_relative_to(ROOT/'build')
    args+=objects+['/OUT:'+str(out/'server.exe'),'/SUBSYSTEM:CONSOLE','/MACHINE:X86','/OPT:REF','/OPT:ICF','/threads:1','/opt:lldltojobs=1','/lldltocache:'+str(cache)]
    linked={str(Path(x)):sha(x)for x in args if Path(x).is_absolute()and Path(x).is_file()and Path(x).suffix.lower()in ('.obj','.lib','.res')}
    rsp=out/'sdk.rsp';rsp.write_text(subprocess.list2cmdline(args),encoding='utf8')
    r=subprocess.run([str(linker),'@'+str(rsp)],cwd=ROOT,env=env,capture_output=True)
    (out/'link.log').write_bytes(r.stdout+r.stderr);print('link',r.returncode,flush=True)
    assert r.returncode==0,(r.stdout+r.stderr).decode('utf8','replace')[-8000:]
    runtime=out if a.isolated_runtime else ROOT
    if a.isolated_runtime: (out/'cstrike').mkdir(exist_ok=True)
    r=subprocess.run([str(out/'server.exe'), *a.arg],cwd=runtime,env=env,capture_output=True)
    (out/'run.log').write_bytes(r.stdout+r.stderr)
    result=json.loads(r.stdout.decode('utf8','replace').strip().splitlines()[-1])if r.stdout.strip()else None
    unchanged=all(sha(p)==h for p,h in (deps|linked).items())
    receipt={'success':r.returncode==0 and unchanged,'baseline':str(base),'baselineObjects':len(baseline),'dependencies':deps,'linkedInputs':linked,'dependenciesUnchanged':unchanged,'steps':steps,'runExit':r.returncode,'result':result,'completeDll':False,'deployment':False,'liveGameplay':False,'fixture':str(fixture.relative_to(ROOT)),'runtimeCwd':str(runtime),'ltoCache':str(cache),'boundary':'Actual fixture weapon methods, ReAPI hooks and lifecycle guard; controlled engine callbacks; hash-pinned inherited server objects are not a new full GameDLL build'}
    if a.arg:
        receipt['runArguments'] = a.arg
    (out/'receipt.json').write_text(json.dumps(receipt,ensure_ascii=False,indent=2)+'\n',encoding='utf8')
    print(json.dumps({k:v for k,v in receipt.items()if k not in ('dependencies','linkedInputs','steps')},ensure_ascii=False))
    if not receipt['success']:print((r.stdout+r.stderr).decode('utf8','replace')[-8000:])
    return not receipt['success']
if __name__=='__main__':raise SystemExit(main())
