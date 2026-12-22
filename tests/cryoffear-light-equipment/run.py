#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build and run the client lighting regression on an x86 MSVC SDK environment.

Use python -B tests/cryoffear-light-equipment/run.py --clang <clang-cl.exe>
--output build/<new-directory>. The SDK checkout comes from sources.lock.json.
"""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / 'native/csol/client/weapons/guest_cof_light_equipment.cpp'
TEST = Path(__file__).with_name('main.cpp').resolve()


def digest(path):
    return sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--clang', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    out = args.output.absolute()
    if out.resolve() != out or not out.is_relative_to(ROOT / 'build') or out.exists():
        parser.error('select a new unlinked output inside build')
    lock = json.loads((ROOT / 'sources.lock.json').read_text(encoding='utf-8-sig'))
    sdk = ROOT / lock['sources']['MetaHookSv']['path']
    inc = sdk / 'MetaHook/include'
    includes = [
        inc / 'VGUI', inc / 'Interface/VGUI', sdk / 'Plugins/VGUI2Extension/include/Interface',
        inc, inc / 'Interface', *(inc / 'HLSDK' / f for f in
                                  ('cl_dll', 'common', 'engine', 'pm_shared', 'public')),
        inc / 'SourceSDK', inc / 'SourceSDK/tier0', inc / 'SourceSDK/tier1',
        sdk / 'MetaHook/thirdparty/capstone_fork/include', sdk / 'MetaHook/thirdparty/rapidjson/include',
        sdk / 'thirdparty/glew_fork/include', sdk / 'Plugins/Renderer/include/Interface',
        ROOT / 'native/csol', ROOT / 'native/csol/client', ROOT]
    compiler = args.clang.resolve(strict=True)
    linker = compiler.with_name('lld-link.exe')
    watched = [TEST, SOURCE, Path(__file__), compiler, linker]
    before = {p.name: digest(p) for p in watched}
    out.mkdir(parents=True)
    argv = [compiler, '/nologo', '--target=i686-pc-windows-msvc', '/std:c++20', '/MT',
            '/EHsc', '/O2', '/clang:-O3', '/clang:-flto=thin', '/arch:AVX2', '/Gy', '/Gw',
            '/fp:precise', '/clang:-ffp-contract=off', '/utf-8', '/W3', '/DNDEBUG',
            '/DNOMINMAX', '/DWIN32', '/D_WINDOWS', '/D_CRT_SECURE_NO_WARNINGS',
            '/DNO_MALLOC_OVERRIDE', '/DGLEW_STATIC', '/DGLEW_NO_GLU',
            *('/I' + str(p) for p in includes)]
    for path in (TEST, SOURCE):
        subprocess.run([*argv, '/c', path, '/Fo' + path.stem + '.obj'], cwd=out, check=True)
    subprocess.run([linker, '/nologo', '/machine:x86', '/subsystem:console',
                    '/opt:ref', '/opt:lldltojobs=1', '/out:lights.exe', 'main.obj',
                    SOURCE.stem + '.obj', 'kernel32.lib', 'user32.lib', 'gdi32.lib'],
                   cwd=out, check=True)
    result = subprocess.run([out / 'lights.exe'], cwd=out, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, timeout=30)
    (out / 'run.log').write_bytes(result.stdout)
    print(result.stdout.decode(errors='replace').strip())
    if before != {p.name: digest(p) for p in watched}:
        raise RuntimeError('source or compiler changed during the run')
    (out / 'receipt.json').write_text(json.dumps({'sha256': before,
        'binary': digest(out / 'lights.exe'), 'exit': result.returncode}, indent=2), encoding='utf-8')
    result.check_returncode()


if __name__ == '__main__':
    main()
