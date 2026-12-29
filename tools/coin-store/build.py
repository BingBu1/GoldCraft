#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the x86 first-install tool. Does not connect to a database."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess

from schema import BASE, DEBIT, FIELDS, generate

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
STORE = ROOT / 'native/csol/server/persistence'


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--compiler-dir', required=True, type=Path)
    parser.add_argument('--environment', type=Path, required=True, help='Existing MSVC x86 environment JSON')
    parser.add_argument('--postgres-root', type=Path, default=ROOT / '.tools/csol-persistence/installed/x86-goldcraft-pg')
    parser.add_argument('--output', required=True, type=Path)
    args = parser.parse_args()
    out = args.output.absolute()
    prefix = args.postgres_root.resolve(strict=True)
    if out != out.resolve() or not out.is_relative_to(ROOT / 'build') or not prefix.is_relative_to(ROOT):
        raise ValueError('Use a new workspace build directory and a local static x86 client prefix')
    cc = args.compiler_dir.resolve(strict=True) / 'clang-cl.exe'
    ld = cc.with_name('lld-link.exe')
    rapid = ROOT / 'external/MetaHookSv-20261007/MetaHook/thirdparty/rapidjson/include'
    sources = [HERE / 'setup.cpp'] + [STORE / (n + '.cpp') for n in ('types', 'config', 'runtime_config', 'postgres')]
    libraries = [prefix / 'lib' / (n + '.lib') for n in ('libpq', 'pgcommon', 'pgport', 'libssl', 'libcrypto')]
    inputs = [cc, ld, HERE / 'files.hpp', HERE / 'local_admin.hpp', HERE / 'schema.py', Path(__file__), *sources, *libraries,
              *sorted(STORE.glob('*.hpp')), *(STORE / 'sql' / name for name in (*BASE, FIELDS, DEBIT)),
              prefix / 'include/libpq-fe.h', prefix / 'include/postgres_ext.h', rapid / 'rapidjson/document.h']
    identities = {str(p): digest(p) for p in inputs}
    out.mkdir()
    env = {key.upper(): value for key, value in os.environ.items() if not key.upper().startswith('PG')}
    env.update({key.upper(): value for key, value in json.loads(args.environment.read_text('utf-8-sig')).items()})
    env.update(TEMP=str(out), TMP=str(out), VSLANG='1033')
    (out / 'coin_schema.inc').write_bytes(generate())

    def run(step, command):
        with (out / (step + '.log')).open('xb') as log:
            subprocess.run(command, cwd=out, env=env, stdout=log, stderr=subprocess.STDOUT,
                           creationflags=subprocess.CREATE_NO_WINDOW, check=True)

    objects = []
    for src in sources:
        obj = out / (src.stem + '.obj')
        run(src.stem, [cc, '/nologo', '/c', '/std:c++20', '/EHsc', '/MT', '/GS', '/Gy', '/fp:precise',
                       '/arch:AVX2', '/clang:-ffp-contract=off', '/clang:-O3', '/clang:-flto=thin',
                       '--target=i686-pc-windows-msvc', '/D_CRT_SECURE_NO_WARNINGS', '/DNDEBUG', '/utf-8',
                       '/I' + str(prefix / 'include'), '/I' + str(rapid), '/I' + str(out),
                       '/Fo' + str(obj), src])
        objects.append(obj)
    exe = out / 'CoinSetup.exe'
    run('link', [ld, '/subsystem:console', '/machine:x86', '/threads:2', '/opt:lldltojobs=2',
                 '/opt:lldlto=3', '/opt:ref', '/opt:icf', '/dynamicbase', '/nxcompat', '/manifest:embed',
                 "/manifestuac:level='asInvoker' uiAccess='false'", '/out:' + str(exe), *objects, *libraries,
                 'bcrypt.lib', 'ws2_32.lib', 'secur32.lib', 'shell32.lib', 'crypt32.lib', 'user32.lib', 'advapi32.lib'])
    image = exe.read_bytes()
    if (any(digest(Path(p)) != value for p, value in identities.items()) or
            any(part not in image for part in (b'CREATE SCHEMA IF NOT EXISTS goldcraft_inventory',
                                               b'goldcraft_inventory.scenario_apply', b'goldcraft_inventory.scenario_ledger',
                                               b'goldcraft_inventory.scenario_fields', b'one_coin_refund_per_debit', b'asInvoker')) or
            any(part in image.lower() for part in (b'libpq.dll', b'libcrypto-3.dll', b'libssl-3.dll'))):
        raise ValueError('Inputs changed or the embedded schema, application manifest or static linkage is incorrect')
    report = dict(success=True, inputs=identities, sha256=digest(exe), bytes=len(image),
                  schema=digest(out / 'coin_schema.inc'))
    (out / 'receipt.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf8')
    print('Verified CoinSetup.exe', report['sha256'])


if __name__ == '__main__':
    main()
