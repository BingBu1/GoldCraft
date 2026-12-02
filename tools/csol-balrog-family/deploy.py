#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Plan or apply the verified local Balrog DLL pairs and resource closure.

Only the managed test server and B are writable targets. Running processes
must first exit normally. An apply backs up old files and rolls back the whole
group on failure; it neither operates the protected Steam install nor starts
game processes.
"""
import argparse
from datetime import datetime, timezone
import hashlib
import importlib.util
import json
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools'))
from win32_processes import processes
import csol_hud_resources
import csol_resource_capabilities

SERVER = ROOT / 'sandbox/cs-server'
CLIENT = ROOT / 'sandbox/cs-client-b'
GAME = SERVER / 'Half-Life/cstrike'
PLUGINS = CLIENT / 'Half-Life/cstrike/metahook/plugins'


def module(name, relative):
    spec = importlib.util.spec_from_file_location(name, ROOT / relative)
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


guard = module('balrog_deploy_guard', 'tools/Build-CSOLCandidate.py')
pair_guard = module('balrog_pair_guard', 'tools/Verify-CSOLPresentationPair.py')
atomic_copy = module('balrog_atomic_copy', 'tools/Deploy-SandboxEngine.py').atomic_copy


def digest(path):
    with Path(path).open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def read(path):
    return json.loads(Path(path).read_text('utf-8-sig'))


def save(path, data):
    path.write_text(json.dumps(data, ensure_ascii=False, indent=2) + '\n', 'utf8')


def checked_target(path):
    path = guard.safe(path, ROOT / 'sandbox')
    if not any(path.is_relative_to(root) for root in (SERVER, CLIENT)):
        raise ValueError('Not a managed Balrog test destination: ' + str(path))
    return path


def stopped():
    rows = processes(('hlds.exe', 'MetaHook.exe', 'hl.exe'))
    owned = [row['pid'] for row in rows if row.get('image') and
             any(Path(row['image']).resolve().is_relative_to(root.resolve()) for root in (SERVER, CLIENT))]
    if owned:
        raise RuntimeError('Managed test processes must exit normally before deployment: ' + str(owned))


def protected_files():
    base = Path(read(ROOT / 'settings.local.json')['originalGame']).resolve(strict=True)
    names = ('hl.exe', 'MetaHook.exe', 'hw.dll', 'cstrike/cl_dlls/client.dll',
             'cstrike/config.cfg', 'cstrike/metahook/configs/plugins.lst')
    return {str(base / name): digest(base / name) for name in names if (base / name).is_file()}


def owner_files():
    names = [GAME / 'server.cfg', GAME / 'addons/goldcraft/config/gameplay.json',
             GAME / 'addons/amxmodx/configs/plugins.ini', GAME / 'addons/amxmodx/configs/scenario_admin.cfg',
             CLIENT / 'Half-Life/cstrike/config.cfg', CLIENT / 'Half-Life/cstrike/userconfig.cfg',
             CLIENT / 'Half-Life/cstrike/metahook/configs/plugins.lst']
    return {str(path): digest(path) for path in names if path.is_file()}


def plan(full, output):
    if (output / 'plan.json').exists():
        raise FileExistsError('Use a new deployment receipt directory')
    output.mkdir(parents=True, exist_ok=True)
    receipt = read(full / 'receipt.json')
    if receipt.get('success') is not True:
        raise ValueError('The full paired build is not accepted')
    stopped()
    rows = []

    def add(source, target, category, expected=None):
        source = guard.safe(source)
        target = checked_target(target)
        value = digest(source)
        if expected is not None and value != expected:
            raise ValueError('Verified source differs: ' + str(source))
        rows.append(dict(source=str(source), target=str(target), category=category,
                         sha256=value, bytes=source.stat().st_size,
                         beforeSha256=digest(target) if target.is_file() else None))

    for role, name, target in [('server', 'mp', GAME / 'dlls/mp.dll'),
                               ('client', 'CSOLSupport', PLUGINS / 'CSOLSupport.dll')]:
        component = receipt[role]
        for extension, key in [('.dll', 'dll'), ('.pdb', 'pdb')]:
            source = full / role / (name + extension)
            add(source, target.with_suffix(extension), 'binary' if extension == '.dll' else 'symbols', component[key])
        guard.pe_x86(full / role / (name + '.dll'))

    manifest = full.parent / 'resources/presentation-manifest.json'
    resources = read(manifest)
    for row in resources['files']:
        relative = guard.relative_resource(row['path'])
        source = full.parent / 'resources/cstrike' / relative
        if source.stat().st_size != row['bytes']:
            raise ValueError('Resource size changed: ' + row['path'])
        add(source, GAME / relative, 'resource', row['sha256'])
    if len({row['target'].casefold() for row in rows}) != len(rows):
        raise ValueError('Duplicate destination')

    caps = csol_resource_capabilities.verify(PLUGINS / 'GoldCraft.dll', full / 'client/CSOLSupport.dll')
    renderer = csol_resource_capabilities.verify_renderer(full / 'client/CSOLSupport.dll', PLUGINS / 'Renderer_AVX2.dll')
    menus = pair_guard.installed_resources(full / 'client/CSOLSupport.dll', GAME)
    pair = pair_guard.verify_pair(full / 'server/mp.dll', full / 'client/CSOLSupport.dll', menus)
    hud = csol_hud_resources.verify(GAME)
    if not hud['success']:
        raise ValueError('Authoritative HUD closure is incomplete')

    now = datetime.now(timezone.utc).isoformat()
    for root, filename, role in [(SERVER, 'rehlds-deployment.json', 'server'),
                                 (CLIENT, 'csol-support-deployment.json', 'client')]:
        target = root / filename
        data = read(target)
        if role == 'server':
            found = [row for row in data['files'] if row['name'].replace('\\', '/').casefold() == 'cstrike/dlls/mp.dll']
            if len(found) != 1:
                raise ValueError('Managed server receipt lacks one exact GameDLL entry')
            found[0].update(bytes=(full / 'server/mp.dll').stat().st_size, sha256=receipt['server']['dll'].upper())
        else:
            data.update(sha256=receipt['client']['dll'], deployedUtc=now)
        data['balrogFamily'] = dict(build=str(full / 'receipt.json'), dll=receipt[role]['dll'],
                                    pdb=receipt[role]['pdb'], installedUtc=now)
        source = output / filename
        save(source, data)
        add(source, target, 'launcher-receipt')
    result = dict(schemaVersion=1, plannedUtc=now, fullBuild=str(full / 'receipt.json'),
                  fullBuildSha256=digest(full / 'receipt.json'), manifest=str(manifest), manifestSha256=digest(manifest),
                  files=rows, hud=hud, pair=pair, capabilities=caps, renderer=renderer,
                  ownerFiles=owner_files(), protected=protected_files(),
                  head=subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True).strip(),
                  preserve='Client root resource-repair fixtures and all owner configuration remain untouched')
    save(output / 'plan.json', result)
    print(json.dumps(dict(planned=len(rows), resources=len(resources['files']), hud=hud['resources'], installed=False)))


def apply(output):
    record = read(output / 'plan.json')
    if (output / 'deployment.json').exists():
        raise FileExistsError('This plan has already been attempted')
    stopped()
    if digest(record['fullBuild']) != record['fullBuildSha256'] or digest(record['manifest']) != record['manifestSha256']:
        raise ValueError('Build receipt or resource manifest changed after planning')
    if owner_files() != record['ownerFiles'] or protected_files() != record['protected']:
        raise ValueError('Owner or protected baseline changed after planning')
    for row in record['files']:
        source, target = guard.safe(row['source']), checked_target(row['target'])
        if digest(source) != row['sha256'] or (digest(target) if target.is_file() else None) != row['beforeSha256']:
            raise ValueError('Deployment input changed: ' + str(target))
    changed, result = [], dict(success=False, files=[], rollbackComplete=None, startedProcesses=False)
    try:
        for index, row in enumerate(record['files']):
            if row['beforeSha256'] == row['sha256']:
                continue
            target = checked_target(row['target'])
            backup = output / 'rollback' / str(index)
            if target.exists():
                backup.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(target, backup)
                if digest(backup) != row['beforeSha256'] or backup.stat().st_nlink != 1:
                    raise RuntimeError('Independent backup failed: ' + str(target))
            changed.append((row, backup))
            atomic_copy(Path(row['source']), target)
            if digest(target) != row['sha256'] or target.stat().st_nlink != 1:
                raise RuntimeError('Installed identity differs: ' + str(target))
        result['hud'] = csol_hud_resources.verify(GAME)
        if not result['hud']['success'] or owner_files() != record['ownerFiles'] or protected_files() != record['protected']:
            raise RuntimeError('Post-install resource or configuration check failed')
        result.update(success=True, installedUtc=datetime.now(timezone.utc).isoformat(),
                      files=[dict(target=row['target'], sha256=digest(Path(row['target']))) for row in record['files']],
                      changed=len(changed), ownerFilesUnchanged=True, protectedUnchanged=True)
    except BaseException as error:
        result['error'] = type(error).__name__ + ': ' + str(error)
        failures = []
        for row, backup in reversed(changed):
            target = checked_target(row['target'])
            try:
                if backup.exists():
                    atomic_copy(backup, target)
                    if digest(target) != row['beforeSha256']:
                        raise RuntimeError('Rollback identity differs')
                elif target.exists():
                    if digest(target) != row['sha256']:
                        raise RuntimeError('Foreign replacement appeared during rollback')
                    target.unlink()
            except BaseException as rollback_error:
                failures.append(str(target) + ': ' + str(rollback_error))
        result.update(rollbackComplete=not failures, rollbackErrors=failures)
        raise
    finally:
        save(output / 'deployment.json', result)
    print(json.dumps({k: v for k, v in result.items() if k not in ('files', 'hud')}))


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('action', choices=('plan', 'apply'))
    ap.add_argument('--full', type=Path, default=ROOT / 'build/balrog-family-20261130/full')
    ap.add_argument('--output', required=True, type=Path)
    args = ap.parse_args()
    output = guard.safe(args.output, ROOT / 'build')
    if args.action == 'plan':
        plan(guard.safe(args.full, ROOT / 'build'), output)
    else:
        apply(output)
