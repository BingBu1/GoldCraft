#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise Windows atomic install/rollback against disposable local files."""
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import tempfile
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('balrog_deploy', ROOT / 'tools/csol-balrog-family/deploy.py')
deploy = importlib.util.module_from_spec(spec)
spec.loader.exec_module(deploy)
checks = 0


def check(value):
    global checks
    checks += 1
    if not value:
        raise AssertionError(checks)


def run():
    parent = ROOT / 'build/balrog-family-20261130'
    assert parent.resolve().is_relative_to(ROOT / 'build')
    with tempfile.TemporaryDirectory(prefix='deployment-fixture-', dir=parent) as temporary:
        folder = Path(temporary).resolve()
        assert folder.is_relative_to(parent.resolve())

        def case(name):
            area = folder / name
            area.mkdir()
            output = area / 'receipt'
            output.mkdir()
            full, manifest = area / 'full.json', area / 'manifest.json'
            full.write_text('{}', 'utf8')
            manifest.write_text('{}', 'utf8')
            rows = []
            for index in range(3):
                source, target = area / f'new{index}', area / f'old{index}'
                source.write_bytes(('new-' + str(index)).encode())
                target.write_bytes(('old-' + str(index)).encode())
                rows.append(dict(source=str(source), target=str(target), sha256=deploy.digest(source),
                                 beforeSha256=deploy.digest(target), category='binary', bytes=source.stat().st_size))
            payload = dict(fullBuild=str(full), fullBuildSha256=deploy.digest(full),
                           manifest=str(manifest), manifestSha256=deploy.digest(manifest), files=rows,
                           ownerFiles={'config': 'unchanged'}, protected={'steam': 'unchanged'})
            deploy.save(output / 'plan.json', payload)
            return area, output, rows

        def target(path):
            path = Path(path).resolve()
            if not path.is_relative_to(folder):
                raise ValueError('Test path escaped')
            return path

        # Only the app/process, resource catalog and known fixture root are
        # controlled boundaries. The production Windows atomic_copy executes.
        with patch.object(deploy, 'stopped', lambda: None), \
             patch.object(deploy, 'checked_target', target), \
             patch.object(deploy, 'owner_files', lambda: {'config': 'unchanged'}), \
             patch.object(deploy, 'protected_files', lambda: {'steam': 'unchanged'}), \
             patch.object(deploy.csol_hud_resources, 'verify', lambda _: {'success': True, 'resources': 342}):
            area, output, rows = case('success')
            alias = area / 'immutable-peer'
            os.link(rows[0]['target'], alias)
            deploy.apply(output)
            result = deploy.read(output / 'deployment.json')
            check(result['success'] and result['changed'] == 3)
            check(all(deploy.digest(row['target']) == row['sha256'] for row in rows))
            check(alias.read_bytes() == b'old-0')
            check(Path(rows[0]['target']).stat().st_nlink == 1)
            check(result['protectedUnchanged'] and result['ownerFilesUnchanged'])

            area, output, rows = case('rollback')
            old = {row['target']: Path(row['target']).read_bytes() for row in rows}
            actual_copy = deploy.atomic_copy

            def fail_second(source, destination, *args, **kwargs):
                if Path(source).name == 'new1':
                    raise OSError('controlled second-pair install failure')
                return actual_copy(source, destination, *args, **kwargs)

            with patch.object(deploy, 'atomic_copy', fail_second):
                try:
                    deploy.apply(output)
                except OSError:
                    pass
                else:
                    raise AssertionError('Expected install failure')
            result = deploy.read(output / 'deployment.json')
            check(not result['success'] and result['rollbackComplete'])
            check(all(Path(path).read_bytes() == value for path, value in old.items()))

            for drift in ('source', 'target', 'manifest'):
                area, output, rows = case(drift)
                path = area / 'manifest.json' if drift == 'manifest' else Path(rows[-1][drift])
                path.write_bytes(b'changed-before-commit')
                try:
                    deploy.apply(output)
                except ValueError:
                    pass
                else:
                    raise AssertionError('Expected drift rejection')
                check(Path(rows[0]['target']).read_bytes() == b'old-0')
                check(not (output / 'deployment.json').exists())

        for path in (Path(deploy.read(ROOT / 'settings.local.json')['originalGame']) / 'hw.dll', ROOT / 'native/csol/client/plugin.cpp'):
            try:
                deploy.checked_target(path)
            except ValueError:
                check(True)
            else:
                raise AssertionError('Protected/source destination accepted')
    check(not folder.exists())
    print(json.dumps(dict(checks=checks, failures=0, realWindowsAtomicCopy=True, runtimeChanged=False)))


if __name__ == '__main__':
    run()
