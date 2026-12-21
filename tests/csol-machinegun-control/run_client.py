# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the shared control tests and the HLSDK client fixture using a client build."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import subprocess

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def production_flags(database):
    unit = ROOT / 'native/csol/client/weapons/machineguns.cpp'
    entry = next(r for r in json.loads(database.read_text('utf-8-sig'))
                 if (Path(r['directory']) / r['file']).resolve() == unit)
    args = entry.get('arguments') or [x.strip('"') for x in shlex.split(entry['command'], posix=False)]
    compiler = Path(args[0]).resolve(strict=True)
    if compiler.name.lower() != 'clang-cl.exe' or '--target=i686-pc-windows-msvc' not in args:
        raise ValueError('Expected the x86 clang-cl client compile command')
    flags = [x for x in args[1:] if x not in ('-c', '/c', '--', '-TP', '/TP', '/Zi')
             and not x.startswith(('/Fo', '/Fd')) and not x.lower().endswith('.cpp')]
    return compiler, [*flags, '/I' + str(ROOT)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--compile-database', type=Path, required=True)
    parser.add_argument('--environment', type=Path, required=True, help='Client compiler environment JSON')
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    out = args.output.resolve()
    if out.exists() or not out.is_relative_to(ROOT / 'build'):
        parser.error('Choose a new directory under build')
    db = args.compile_database.resolve(strict=True)
    environment = args.environment.resolve(strict=True)
    compiler, flags = production_flags(db)
    env = os.environ | json.loads(environment.read_text('utf-8-sig'))
    out.mkdir(parents=True)
    steps = []
    inputs = {db, environment, compiler, Path(__file__).resolve()}

    def run(name, command):
        proc = subprocess.run(command, cwd=out, env=env, capture_output=True, timeout=180)
        log = proc.stdout + proc.stderr
        (out / (name + '.log')).write_bytes(log)
        steps.append(dict(name=name, exit=proc.returncode, command=command))
        if proc.returncode or name.startswith('test-'):
            print(log.decode('utf-8', 'replace')[-3500:], flush=True)
        proc.check_returncode()

    def identity():
        rev = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True).strip()
        return dict(revision=rev, files={str(p): digest(p) for p in sorted(inputs)})

    units = [HERE / 'main.cpp', HERE / 'client.cpp']
    for src in units:
        dep = out / (src.stem + '.d')
        run('deps-' + src.stem, [str(compiler), *flags, '/clang:-M', '/clang:-MTfixture',
                                 '/clang:-MF' + str(dep), str(src)])
        paths = dep.read_text('utf-8').replace('\\\n', ' ').split(': ', 1)[1]
        for token in re.findall(r'(?:\\ |[^\s])+', paths):
            path = Path(token.replace('\\ ', ' ')).resolve(strict=True)
            if path.is_relative_to(ROOT):
                inputs.add(path)
    if not set(units).issubset(inputs) or ROOT / 'native/csol/client/weapons/machineguns.cpp' not in inputs:
        raise RuntimeError('Missing source dependencies')
    before = identity()
    passed = False
    try:
        for src in units:
            exe = out / (src.stem + '.exe')
            run('build-' + src.stem, [str(compiler), *flags, '-fuse-ld=lld', str(src),
                                      '/Fo' + str(exe.with_suffix('.obj')), '/Fe' + str(exe),
                                      '/link', '/machine:x86', '/opt:ref', '/opt:icf'])
            run('test-' + src.stem, [str(exe)])
        passed = True
    finally:
        after = identity()
        result = dict(success=passed and before == after, steps=steps, before=before, after=after,
                      scope='Production client code with controlled HLSDK callbacks and shared control tests')
        (out / 'receipt.json').write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')
    if before != after:
        raise RuntimeError('Inputs changed during the tests')


if __name__ == '__main__':
    main()
