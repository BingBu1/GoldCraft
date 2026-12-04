#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the existing production resource-list target in an owned output directory."""
import argparse, hashlib, json, os, re, subprocess, sys
from pathlib import Path
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tests/csol-rebuy'))
from run_sdk import windows_arguments

def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()

def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--baseline', type=Path, default=ROOT/'build/csol-radar-snow-20261129')
    ap.add_argument('--output', type=Path, required=True)
    ap.add_argument('--common', type=Path, required=True)
    args = ap.parse_args()
    out = args.output.resolve()
    if not out.is_relative_to(ROOT/'build') or out == ROOT/'build':
        raise ValueError('Require an owned workspace build directory')
    out.mkdir(parents=True, exist_ok=True)
    env = os.environ.copy()
    for key, value in json.loads((args.baseline/'compiler-env.json').read_text('utf-8-sig')).items():
        for old in list(env):
            if old.upper() == key.upper():
                del env[old]
        env[key] = value
    templates = json.loads((args.baseline/'obj/compile_commands.json').read_text('utf-8-sig'))
    template = next(x for x in templates if Path(x['file']).resolve() == ROOT/'native/csol/client/weapons/skull3.cpp')
    invocation = windows_arguments(template['command'])
    compiler = invocation[0]
    flags = [x for x in invocation[1:] if x not in ('--', '-c', '/c') and
             not x.lower().endswith(('.cpp', '.pch')) and not x.lower().startswith(('/fo', '/fd', '/yu', '/yc', '/fph:'))]
    cmake = ROOT/'native/csol/CMakeLists.txt'
    match = re.search(r'add_executable\(csol_resources\s+([^()]+)\)', cmake.read_text('utf-8-sig'))
    if not match:
        raise ValueError('Review the production resource-list target')
    sources = [ROOT/'native/csol'/p for p in match[1].split()]
    if any(not p.is_file() or p.suffix != '.cpp' for p in sources):
        raise ValueError('Unsupported resource-list source')
    inputs = {str(cmake): sha(cmake), str(Path(__file__).resolve()): sha(__file__)}
    commands, objects = [], []
    for source in sources:
        dep = out/(source.stem+'.d')
        scan = [compiler, *flags, '/clang:-M', '/clang:-MTfixture', '/clang:-MF'+str(dep), str(source)]
        result = subprocess.run(scan, cwd=ROOT, env=env, capture_output=True)
        (out/(source.stem+'-dependencies.log')).write_bytes(result.stdout+result.stderr)
        if result.returncode:
            raise RuntimeError('Resource dependency scan failed: '+source.name)
        text = dep.read_text('utf8').replace('\\\n', ' ').split(': ', 1)[1]
        paths = [Path(p.replace('\\ ', ' ')).resolve() for p in re.findall(r'(?:\\ |[^\s])+', text)]
        for path in paths:
            digest = sha(path)
            if str(path) in inputs and inputs[str(path)] != digest:
                raise RuntimeError('Input changed during build: '+str(path))
            inputs[str(path)] = digest
        obj = out/(source.stem+'.obj')
        command = [compiler, *flags, '/c', str(source), '/Fo'+str(obj), '/Fd'+str(out/'resources.pdb')]
        result = subprocess.run(command, cwd=ROOT, env=env, capture_output=True)
        (out/(source.stem+'-build.log')).write_bytes(result.stdout+result.stderr)
        commands.append(dict(source=str(source), command=command, exit=result.returncode))
        if result.returncode:
            raise RuntimeError('Resource compilation failed: '+source.name)
        objects.append(obj)
    exe = out/'csol_resources.exe'
    command = [compiler, *flags, *map(str, objects), '/Fe'+str(exe), '-fuse-ld=lld',
               '/link', '/MACHINE:X86', '/OPT:REF', '/OPT:ICF', '/threads:1']
    result = subprocess.run(command, cwd=out, env=env, capture_output=True)
    (out/'link.log').write_bytes(result.stdout+result.stderr)
    if result.returncode:
        raise RuntimeError('Resource-list link failed')
    unchanged = all(sha(p) == h for p, h in inputs.items())
    if not unchanged:
        raise RuntimeError('Resource-list input changed during build')
    run = subprocess.run([str(exe), str(args.common.resolve()), '--json',
                          'models/v_sfsniper.mdl', 'models/p_sfsniper.mdl', 'models/w_sfsniper.mdl'],
                         cwd=out, env=env, capture_output=True)
    (out/'run.log').write_bytes(run.stdout+run.stderr)
    plan = json.loads(run.stdout) if run.returncode == 0 else None
    if plan is not None:
        (out/'dependencies.json').write_bytes(run.stdout)
    receipt = dict(success=run.returncode == 0, dependenciesUnchanged=unchanged, inputs=inputs,
                   compilerSHA256=sha(compiler), commands=commands, link=command,
                   executableSHA256=sha(exe), runExit=run.returncode,
                   resources=len(plan) if plan else 0, completeDll=False, deployment=False, liveGameplay=False)
    (out/'receipt.json').write_text(json.dumps(receipt, indent=2)+'\n', 'utf8')
    print(json.dumps({k:v for k,v in receipt.items() if k not in ('inputs', 'commands', 'link')}))
    return 0 if receipt['success'] else 1

if __name__ == '__main__':
    raise SystemExit(main())
