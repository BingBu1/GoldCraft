# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the four machine gun exports with an existing sealed ReGameDLL object set."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[2]
SDK = ROOT / 'external/ReGameDLL_CS/regamedll/msvc'
SOURCE = Path(__file__).resolve().with_name('server.cpp')


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--link-inputs', type=Path, required=True,
                        help='link-inputs.json from a verified ReGameDLL build')
    parser.add_argument('--sdk-adapter', type=Path, required=True,
                        help='Generated SDK engine_edge_names.inc directory')
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    out = args.output.resolve()
    if out.exists() or not out.is_relative_to(ROOT / 'build'):
        parser.error('Choose a new directory under build')
    seal = args.link_inputs.resolve(strict=True)
    original = json.loads(seal.read_bytes())
    adapter = args.sdk_adapter.resolve(strict=True)
    obj = out / 'server.obj'
    exe = out / 'server.exe'
    linked = original['linkInputs']
    if not any(Path(r['path']).name.lower() == 'wpn_machineguns.obj' for r in linked):
        parser.error('Missing machine gun production object')
    sealed = [original[k] for k in ('artifact', 'receipt', 'sourceInventory', 'environment',
                                     'compiler', 'linker')] + linked
    tracked = {Path(r['path']): r['sha256'] for r in sealed}
    for path in (seal, SOURCE, Path(__file__).resolve(), adapter / 'engine_edge_names.inc',
                 ROOT / 'tests/csol-scenario-rules-session/sdk_engine.hpp',
                 ROOT / 'tests/csol-scenario-rules-session/resources.hpp'):
        tracked[path] = digest(path)
    for row in json.loads(Path(original['sourceInventory']['path']).read_bytes()):
        path = Path(row['path'])
        if path.is_relative_to(ROOT / 'native') and path.name in {
                'machineguns.hpp', 'machinegun_control.hpp', 'wpn_machineguns.h', 'wpn_machineguns.cpp',
                'machinegun_models.inc', 'machinegun_prediction.hpp', 'recipient_clock.cpp', 'recipient_clock.h',
                'weapon_call_guard.cpp', 'weapon_call_guard.h', 'skull_ballistics.cpp',
                'weapon_registry.cpp', 'inventory_restore.hpp'}:
            tracked[path] = row['sha256']

    def verify():
        bad = [str(p) for p, expected in tracked.items() if not p.is_file() or digest(p) != expected]
        if bad:
            raise RuntimeError('Changed inputs ' + ', '.join(bad))
        return subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True).strip()

    rev = verify()
    meta = json.loads(Path(original['receipt']['path']).read_bytes())
    if not meta['success'] or not meta['inputsUnchanged']:
        parser.error('Production build must have stable inputs')
    cc = [s for s in original['compileCommand'] if not s.lower().endswith(('.cpp', '.c'))
          and not s.lower().startswith(('/yu', '/yc', '/fo', '/fd'))
          and not (s.lower().startswith('/fp') and not s.lower().startswith('/fp:'))]
    cc += ['/Y-', '/I' + str(ROOT), '/I' + str(adapter), '/Fo' + str(obj),
           '/Fd' + str(out / 'compile.pdb'), str(SOURCE)]
    remove = ('/out:', '/pdb:', '/implib:', '/def:', '/ltcgout:', '/manifest', '/natvis:',
              '/subsystem:', '/threads:', '/opt:lldltojobs=', '/lldltocache:', '/debug')
    ld = [x for x in original['linkCommand'] if x.lower() != '/dll' and not x.lower().startswith(remove)]
    ld += ['/subsystem:console', '/out:' + str(exe), '/implib:' + str(out / 'server.lib'),
           '/threads:1', '/opt:lldltojobs=1', str(obj)]
    if not (Path(cc[0]) == Path(original['compiler']['path']) and
            Path(ld[0]) == Path(original['linker']['path'])):
        parser.error('Toolchain does not match the build')
    env = os.environ | json.loads(Path(original['environment']['path']).read_text('utf-8-sig'))
    env.update(TEMP=str(out), TMP=str(out), VSLANG='1033')
    out.mkdir(parents=True)
    result = dict(success=False, revision=rev, files={str(p): h for p, h in tracked.items()},
                  steps=[], linkedInputs=len(linked), artifact=original['artifact']['sha256'],
                  scope='Real server objects, controlled SDK callbacks and in-memory model headers')
    try:
        for name, cmd in [('compile', cc), ('link', ld), ('test', [str(exe)])]:
            print(name, flush=True)
            if name != 'test':
                rsp = out / (name + '.rsp')
                rsp.write_text(subprocess.list2cmdline(cmd[1:]), encoding='utf-8')
                cmd = [cmd[0], '@' + str(rsp)]
            done = subprocess.run(cmd, env=env, cwd=out if name == 'test' else SDK, capture_output=True,
                                  timeout=1200 if name == 'link' else 240, creationflags=subprocess.CREATE_NO_WINDOW)
            log = done.stdout + done.stderr
            (out / (name + '.log')).write_bytes(log)
            result['steps'].append(dict(name=name, exit=done.returncode))
            if done.returncode or name == 'test':
                print(log.decode('utf-8', 'replace')[-3500:], flush=True)
            done.check_returncode()
        result['inputsUnchanged'] = verify() == rev
        result['success'] = result['inputsUnchanged']
    finally:
        (out / 'receipt.json').write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')
    if not result['success']:
        raise RuntimeError('Revision changed during test')


if __name__ == '__main__':
    main()
