#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build a reversible, resource-only R17e character installer. No game data is bundled."""
import argparse
from pathlib import Path
import hashlib
import importlib.util
import json
import shutil
import zipfile
from character_catalog import inventory, generate

ROOT = Path(__file__).resolve().parents[2]
RELEASE = 'R17e-Characters-1'
HOST = ('RoomHost.exe', 'Start-Rooms.cmd', 'cs/swds.dll', 'cs/cstrike/dlls/mp.dll')


def digest(path):
    with path.open('rb') as file:
        return hashlib.file_digest(file, 'sha256').hexdigest()


def bundle(args):
    destination = args.output.absolute()
    if (not destination.is_relative_to(ROOT / 'build') or destination.resolve() != destination
            or destination.with_suffix('.zip').exists()):
        raise ValueError('Choose a new workspace build folder')
    spec = importlib.util.spec_from_file_location('lifecycle', ROOT / 'tools/server-update-lifecycle/package.py')
    lifecycle = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(lifecycle)
    lifecycle.plain(destination)
    doc = json.loads(args.manifest.read_bytes())
    if doc['release'] != '20270101-R17e' or digest(args.manifest) != '2706a31c516e38f2ab7750171df32835315ed91df62d09353ef97d0aa1b8e958':
        raise ValueError('Expected the issued R17e cumulative manifest')
    hosts = {r['path']: r['sha256'] for r in doc['files'] + doc['requiredBaseline']}
    old = inventory(args.original)
    new = inventory(args.compact)
    catalog = ''.join(generate(old, new))
    if len(old) != 150 or hashlib.sha256(catalog.encode()).hexdigest() != '6414070e71c549772e7a24ead291eb53e642cc22dc9cd4db36d72bd8aabc49f6':
        raise ValueError('Expected the verified R17e model set')
    files = [dict(path=f'cs/cstrike/models/player/csol{n}/csol{n}.mdl',
                  before=old[n][1], after=new[n][1]) for n in sorted(old)]
    if any(row['path'] in hosts for row in files):
        raise ValueError('Model overlaps the base update channel')
    destination.mkdir()
    tool = destination / 'CharacterPack.exe'
    shutil.copyfile(args.packer, tool)
    spec = dict(release=RELEASE, tool=digest(tool), files=files,
                host=[dict(path=name, sha256=hosts[name]) for name in HOST])
    manifest = destination / 'characters.json'
    manifest.write_text(json.dumps(spec, indent=2) + '\n', encoding='utf-8', newline='\n')
    template = Path(__file__).with_name('Update-Characters.ps1').read_text('utf-8-sig')
    if template.count('@MANIFEST@') != 1:
        raise ValueError('Missing manifest pin')
    (destination / 'Update-Server.ps1').write_text(template.replace('@MANIFEST@', digest(manifest)),
                                                    encoding='utf-8-sig', newline='\r\n')
    shutil.copyfile(ROOT / 'tools/scenario-update/Files.ps1', destination / 'Files.ps1')
    for name, option in [('Check', '-Plan'), ('Install', ''), ('Restore', '-Restore'),
                         ('Install-Stopped', '-NoRestart'), ('Restore-Stopped', '-Restore -NoRestart')]:
        cmd = ('@echo off\nsetlocal DisableDelayedExpansion\n'
               '"%SystemRoot%\\System32\\WindowsPowerShell\\v1.0\\powershell.exe" -NoProfile -ExecutionPolicy Bypass '
               '-File "%~dp0Update-Server.ps1" ' + option + '\nset "rc=%errorlevel%"\npause\nexit /b %rc%\n')
        (destination / (name + '.cmd')).write_text(cmd, encoding='ascii', newline='\r\n')
    lifecycle.enable(destination, refresh_sums=True)
    with zipfile.ZipFile(destination.with_suffix('.zip'), 'x', zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for path in sorted(destination.iterdir()):
            archive.write(path, RELEASE + '/' + path.name)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('manifest', 'original', 'compact', 'packer', 'output'):
        parser.add_argument('--' + key, type=Path, required=True)
    bundle(parser.parse_args())
