#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the actual AMXX provider and bounded administration regression tests.

Production code stays in place. Only exact bounded test adapters, objects,
DLLs and verification receipts are generated below the selected build output.
"""
import argparse
import ctypes
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tests/csol-rebuy'))
from run_sdk import windows_arguments


DEFAULT_TOOLCHAIN_BUILD = ROOT / 'build/csol-radar-snow-20261129'


def compiler_environment(baseline):
    """Read the toolchain selected by the project's configured x86 client build."""
    environment = dict(os.environ)
    configured = json.loads((baseline / 'compiler-env.json').read_text('utf-8-sig'))
    for name, value in configured.items():
        for existing in tuple(environment):
            if existing.casefold() == name.casefold():
                del environment[existing]
        environment[name] = value
    commands = json.loads((baseline / 'obj/compile_commands.json').read_text('utf-8-sig'))
    compiler = Path(windows_arguments(commands[0]['command'])[0]).resolve(strict=True)
    if compiler.name.lower() != 'clang-cl.exe':
        raise ValueError('The configured client build must use clang-cl')
    return environment, compiler.parent


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--toolchain-build', type=Path, default=DEFAULT_TOOLCHAIN_BUILD)
    args = parser.parse_args()
    env, clang = compiler_environment(args.toolchain_build)
    out = args.output.resolve()
    if not out.is_relative_to(ROOT / 'build') or out.exists():
        raise ValueError('Require fresh workspace build output')
    out.mkdir(parents=True)
    ctypes.windll.kernel32.SetPriorityClass(ctypes.windll.kernel32.GetCurrentProcess(), 0x4000)
    inputs, steps = {}, []

    def source(relative):
        path = ROOT / relative
        data = path.read_bytes()
        inputs[str(path)] = hashlib.sha256(data).hexdigest()
        return data.decode('utf-8-sig')

    def extract(relative, signature, semicolon=False):
        text = source(relative)
        start = text.index(signature)
        at, depth = text.index('{', start) + 1, 1
        while depth:
            depth += (text[at] == '{') - (text[at] == '}')
            at += 1
        if semicolon:
            assert text[at] == ';'
            at += 1
        return '#line %d "%s"\n%s\n' % (text[:start].count('\n') + 1, (ROOT / relative).as_posix(), text[start:at])

    service = 'native/csol/server/weapons/weapon_service.cpp'
    adapter = '\n'.join(extract(service, signature, semi) for signature, semi in (
        ('void CSOL_ResetWeaponService()', False), ('bool AdminCatalogItem(', False),
        ('class WeaponAdminService final', True)))
    (out / 'admin_service.inc').write_text(adapter, encoding='utf-8')

    def run(command, name):
        with (out / (name + '.log')).open('wb') as log:
            result = subprocess.run(list(map(str, command)), cwd=out, env=env, stdout=log, stderr=subprocess.STDOUT)
        steps.append(dict(name=name, exit=result.returncode))
        print(name, result.returncode, flush=True)
        if result.returncode:
            raise RuntimeError((out / (name + '.log')).read_text('utf-8', errors='replace')[-3500:])

    flags = ['--target=i686-pc-windows-msvc', '/nologo', '/std:c++20', '/EHsc', '/MT', '/utf-8',
             '/O2', '/clang:-O3', '/clang:-flto=thin', '/arch:AVX2', '/fp:precise',
             '/DWIN32_LEAN_AND_MEAN', '/DNOMINMAX', '/DHAVE_STDINT_H', '/D_CRT_SECURE_NO_WARNINGS']
    includes = [ROOT / p for p in ('native/amxx', 'native/include', 'external/amxmodx/public/sdk',
                'external/amxmodx/public', 'external/ReGameDLL_CS/regamedll/public',
                'external/MetaHookSv/MetaHook/thirdparty/rapidjson/include')]
    include_flags = ['/I' + str(p) for p in (*includes, out)]

    def compile(relative, name):
        source(relative)
        obj = out / (name + '.obj')
        run([clang / 'clang-cl.exe', *flags, *include_flags, '/c', ROOT / relative, '/Fo' + str(obj)], name + '-compile')
        return obj

    def link(objects, name, dll=False):
        target = out / (name + ('.dll' if dll else '.exe'))
        command = [clang / 'lld-link.exe', '/nologo', '/machine:x86', '/threads:1', '/debug',
                   '/pdb:' + str(out / (name + '.pdb')), '/out:' + str(target), *objects,
                   'kernel32.lib', 'user32.lib', 'advapi32.lib', 'shell32.lib']
        command.append('/dll' if dll else '/subsystem:console')
        run(command, name + '-link')
        return target

    for relative in ('native/include/goldcraft/csol_weapon_admin_api.hpp', 'native/csol/buy_menu.hpp',
                     'native/csol/weapons/weapon_slots.hpp'):
        source(relative)
    module = link([compile(p, n) for p, n in (
        ('native/amxx/module.cpp', 'amxx-module'), ('native/amxx/effect_adapter.cpp', 'effect-adapter'),
        ('external/amxmodx/public/sdk/amxxmodule.cpp', 'amxx-sdk'))], 'goldcraft_amxx', True)
    service_exe = link([compile('tests/csol-weapon-admin/service.cpp', 'service-test'),
                        compile('native/csol/buy_menu.cpp', 'catalog')], 'service-test')
    run([service_exe], 'service-test')
    provider = link([compile('tests/csol-weapon-admin/module_provider.cpp', 'module-provider')], 'mp', True)
    module_exe = link([compile('tests/csol-weapon-admin/module.cpp', 'module-test')], 'module-test')
    run([module_exe, module, provider], 'module-test')
    if any(digest(Path(path)) != value for path, value in inputs.items()):
        raise ValueError('Source changed during compilation')
    receipt = dict(success=True, sourceHashes=inputs, steps=steps, moduleSha256=digest(module),
                   serviceBoundary='Exact administration bodies; controlled map/engine/delivery boundary',
                   moduleBoundary='Actual full AMXX DLL; controlled AMXX API and MP provider',
                   fullGameDll=False, liveGameplay=False)
    (out / 'receipt.json').write_text(json.dumps(receipt, indent=2) + '\n', encoding='utf-8')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
