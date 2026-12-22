# SPDX-License-Identifier: GPL-3.0-or-later
"""Compile the current narrow Map SDK closure directly; no snapshots or DLL.

Requires a prepared original-resource directory. Each attempt retains logs and
pre/post source hashes. Generated adapters, objects and receipts stay in build.
"""
from pathlib import Path
import argparse
import hashlib
import json
import os
import re
import subprocess
import time

ROOT = Path(__file__).resolve().parents[2]
SDK = ROOT / 'external/ReGameDLL_CS/regamedll'
UNITS = ['tests/csol-scenario-chaos-session/map.cpp',
         'tests/csol-scenario-chaos-session/unrelated_stubs.cpp',
         'tests/csol-scenario-point-manager/engine_fixture.cpp',
         'tests/csol-scenario-entities/engine_stubs.cpp',
         'tests/csol-scenario-player-scan/player_stubs.cpp']
UNITS += ['native/csol/server/scenario/core/' + name + '.cpp' for name in
          ('scenario_map', 'scenario_spawn_points', 'scenario_point_manager',
           'scenario_trigger', 'scenario_trigger_manager', 'scenario_player_scan')]
UNITS += ['native/csol/scenario/core/' + name + '.cpp' for name in
          ('config', 'spawn_points', 'waves', 'controller', 'schedule', 'resources',
           'trigger_rules', 'trigger_program', 'trigger_wave_actions', 'trigger_round',
           'map_catalog', 'map_resources', 'chaos_routes',
           'death_rules', 'difficulty', 'upgrade_tables')]
UNITS += ['native/csol/scenario/monsters/' + name + '.cpp' for name in ('monster_types', 'difficulty_monsters')]
UNITS += ['native/csol/scenario/bosses/boss_skills.cpp']


def identity(path):
    path = Path(path).resolve(strict=True)
    return dict(path=str(path), bytes=path.stat().st_size,
                sha256=hashlib.sha256(path.read_bytes()).hexdigest())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--prepared', required=True, type=Path)
    parser.add_argument('--environment', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    parser.add_argument('--reuse', type=Path)
    args = parser.parse_args()
    out = args.output.resolve()
    assert out.is_relative_to(ROOT / 'build') and not out.exists()
    for parent in (out, *out.parents):
        assert not parent.is_symlink() and not parent.is_junction()
    out.mkdir(); (out / 'objects').mkdir(); (out / 'temp').mkdir()
    env = os.environ | json.loads(args.environment.read_text('utf8'))
    env['TEMP'] = env['TMP'] = str(out / 'temp')
    compiler = Path(env['PATH'].split(';')[0]) / 'clang-cl.exe'
    linker = compiler.with_name('lld-link.exe')
    inputs = {str(ROOT / name): identity(ROOT / name) for name in UNITS}
    # Hash all workspace headers before compilation, then only verify consumed
    # ones afterwards. This detects edits during compiler reads without copies.
    for folder in (ROOT / 'native', ROOT / 'tests', SDK):
        for path in folder.rglob('*'):
            if path.suffix.lower() in ('.h', '.hpp', '.inc'):
                inputs[str(path)] = identity(path)
    for path in (args.prepared / 'actual_entities.inc', args.prepared / 'expected_routes.inc',
                 ROOT / 'tests/csol-scenario-map-session/main.cpp', Path(__file__), compiler, linker, args.environment):
        inputs[str(path.resolve())] = identity(path)
    receipt = dict(success=False, fullDLL=False, liveGameplay=False, sourceCopied=False,
                   revision=subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True).strip(),
                   units=UNITS, steps=[], inputs=inputs)
    previous = json.loads((args.reuse / 'result.json').read_text('utf8')) if args.reuse else None
    def save():
        (out / 'result.json').write_text(json.dumps(receipt, indent=2), encoding='utf8')
    save()
    definitions = 'REGAMEDLL_ADD REGAMEDLL_API REGAMEDLL_FIXES REGAMEDLL_SSE REGAMEDLL_SELF REGAMEDLL_CHECKS UNICODE_FIXES BUILD_LATEST BUILD_LATEST_FIXES CLIENT_WEAPONS USE_QSTRING _CRT_SECURE_NO_WARNINGS NDEBUG NOMINMAX'.split()
    includes = [SDK / name for name in ('', 'hookers', 'common', 'dlls', 'engine', 'public', 'public/regamedll', 'pm_shared', 'regamedll', 'testsuite')]
    flags = ['/nologo', '/c', '--target=i686-pc-windows-msvc', '/std:c++20', '/EHsc', '/MT', '/utf-8',
             '/showIncludes', '/clang:-O3', '/clang:-flto=thin', '/arch:AVX2', '/fp:precise', '/W3', '/Gy', '/Gw',
             '/Zc:strictStrings-', *['/D' + n for n in definitions], *['/I' + str(p) for p in includes], '/I' + str(args.prepared.resolve())]
    objects = []
    consumed = set(str((ROOT / p).resolve()) for p in UNITS)
    for number, relative in enumerate(UNITS):
        source = ROOT / relative
        obj = out / 'objects' / (str(number) + '-' + source.stem + '.obj')
        reused = None
        if previous:
            for step in previous['steps']:
                if step.get('source') == relative and step['exit'] == 0 and 'object' in step:
                    dependencies = [str(source.resolve()), *step['includes']]
                    if all(p in previous['inputs'] and identity(p) == previous['inputs'][p] for p in dependencies):
                        if identity(step['object']['path']) == step['object']:
                            reused = step; break
        if reused:
            objects.append(reused['object']['path']); consumed.update(reused['includes'])
            for path in reused['includes']:
                inputs.setdefault(path, previous['inputs'][path])
            receipt['steps'].append(reused | {'reused': True}); save(); continue
        argv = [str(compiler), *flags, '/Fo' + str(obj), str(source)]
        started = time.monotonic()
        done = subprocess.run(argv, cwd=ROOT, env=env, capture_output=True)
        log = out / (str(number) + '-' + source.stem + '.log'); log.write_bytes(done.stdout + done.stderr)
        included = sorted(set(str(Path(p.strip()).resolve()) for p in re.findall(r'Note: including file:\s*([^\r\n]+)', log.read_text('utf8', errors='replace'))))
        consumed.update(included)
        for path in included:
            inputs.setdefault(path, identity(path))
        step = dict(source=relative, command=argv, exit=done.returncode, seconds=time.monotonic()-started, log=str(log), includes=included)
        if obj.exists(): step['object'] = identity(obj)
        receipt['steps'].append(step); save()
        print(relative, done.returncode, flush=True)
        if done.returncode:
            print(log.read_text('utf8', errors='replace')[-8000:]); return 1
        objects.append(str(obj))
    argv = [str(linker), '/machine:x86', '/subsystem:console', '/threads:2', '/opt:lldltojobs=2', '/out:' + str(out / 'test.exe'), *objects]
    done = subprocess.run(argv, cwd=ROOT, env=env, capture_output=True)
    (out / 'link.log').write_bytes(done.stdout + done.stderr)
    receipt['steps'].append(dict(kind='link', command=argv, exit=done.returncode)); save()
    if done.returncode:
        print((out / 'link.log').read_text('utf8', errors='replace')); return 1
    done = subprocess.run([str(out / 'test.exe'), str(args.prepared.resolve() / 'resources.tsv')], cwd=ROOT, env=env, capture_output=True)
    (out / 'test.log').write_bytes(done.stdout + done.stderr)
    receipt['steps'].append(dict(kind='test', exit=done.returncode));
    receipt['inputsUnchanged'] = all(identity(p) == inputs[p] for p in consumed)
    receipt['success'] = done.returncode == 0 and receipt['inputsUnchanged']
    receipt['executable'] = identity(out / 'test.exe'); save()
    print((out / 'test.log').read_text('utf8', errors='replace'))
    return 0 if receipt['success'] else 1


if __name__ == '__main__':
    raise SystemExit(main())
