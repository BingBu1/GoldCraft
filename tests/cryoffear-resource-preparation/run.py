# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the production cold resource helper against the actual ReGameDLL SDK."""
import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
SDK = ROOT / 'external/ReGameDLL_CS/regamedll'
SAMPLE_SHA = '0036b91c01e92ed205513f52563053a55a66a32d257efb5f476b8f1f3dde0e63'


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def verify_original(sample, proof_path, regions=None, expected_sha=SAMPLE_SHA):
    data = sample.read_bytes()
    proof = json.loads(proof_path.read_text('utf-8'))
    proof_sha=proof.get('sampleSha256',proof.get('clientSha256'))
    if expected_sha!=SAMPLE_SHA:proof_sha=proof.get('clientSha256',proof_sha)
    if sha(sample) != expected_sha or proof_sha != expected_sha:
        raise ValueError('Original module identity differs')
    nt = struct.unpack_from('<I', data, 60)[0]
    if data[nt:nt+4] != b'PE\0\0' or struct.unpack_from('<H', data, nt+4)[0] != 0x14c:
        raise ValueError('Original is not PE32 x86')
    opt, count = nt + 24, struct.unpack_from('<H', data, nt+6)[0]
    if struct.unpack_from('<I', data, opt+28)[0] != 0x10000000:
        raise ValueError('Original base differs')
    sections = opt + struct.unpack_from('<H', data, nt+20)[0]
    rows = []
    for row in (regions if regions is not None else proof.get('regions', proof.get('glockRawChunks', []))):
        row = dict(row)
        if 'rva' not in row:
            row['rva'] = int(row['va'], 16) - 0x10000000
        found = None
        for i in range(count):
            rva, size, raw = struct.unpack_from('<III', data, sections+40*i+12)
            if rva <= row['rva'] and row['rva']+row['size'] <= rva+size:
                found = data[raw+row['rva']-rva:raw+row['rva']-rva+row['size']]
                break
        if found is None or hashlib.sha256(found).hexdigest() != row['sha256'] or not row['idaEqualsPE']:
            raise ValueError('Stored original IDA window differs')
        rows.append(row)
    if not rows:
        raise ValueError('Empty original gate')
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('sample', 'original', 'clip', 'clip-texture', 'environment', 'output'):
        parser.add_argument('--'+name, type=Path, required=True)
    parser.add_argument("--presentation",type=Path,help="Actual generated client HUD resources for both live pistols")
    parser.add_argument("--mp5-player",type=Path,help="Explicit authored MP5 P candidate; never a copied W or TMP P")
    parser.add_argument("--include-m16",action="store_true",help="Exercise original M16 cold closure; does not admit the gun")
    parser.add_argument("--include-g43",action="store_true",help="Exercise original G43 closure without production admission")
    parser.add_argument("--include-shotgun-core",action="store_true",help="Exercise only the original 870 server core closure")
    parser.add_argument("--include-shotgun",action="store_true",help="Exercise verified 870 effects/audio cold resources without admission")
    args = parser.parse_args()
    output = args.output.absolute()
    for part in (output, *output.parents):
        if part.is_symlink() or os.path.isjunction(part):
            raise ValueError('Output traverses a link')
    if output.exists() or not output.resolve().is_relative_to(ROOT/'build'):
        raise ValueError('Use a fresh workspace build directory')
    proof = ROOT/'analysis/cof-weapons-20261111/server-evidence/p345-byte-verification.json'
    rows = verify_original(args.sample, proof)
    revolver_proof = ROOT/'analysis/cof-weapons-20261111/revolver-integration-20261113/resource-byte-proof.json'
    revolver_rows = verify_original(args.sample, revolver_proof)
    vp70_raw = ROOT/'analysis/cof-weapons-20261111/server-evidence/vp70-byte-raw.json'
    vp70_chunks = json.loads(vp70_raw.read_text('utf8'))['chunks']
    vp70_rows = verify_original(args.sample, revolver_proof, [dict(
        va=row['addr'], size=len(row['data'].split()),
        sha256=hashlib.sha256(bytes(int(b, 16) for b in row['data'].split())).hexdigest(),
        idaEqualsPE=True) for row in vp70_chunks])
    if len(vp70_rows) != 75 or sum(row['size'] for row in vp70_rows) != 8419:
        raise ValueError('Incomplete VP70 original gate')
    tmp_proof = ROOT/'analysis/cof-weapons-20261111/tmp-integration-20261115/resource-inputs-before.json'
    tmp_rows = verify_original(args.sample, tmp_proof)
    tmp_inputs = json.loads(tmp_proof.read_text('utf8'))
    if len(tmp_rows) != 3 or sum(row['size'] for row in tmp_rows) != 681:
        raise ValueError('Incomplete TMP original resource gate')
    for row in tmp_inputs['resources']:
        path = args.original/row['original']
        if not row['exists'] or sha(path) != row['sha256'] or path.stat().st_size != row['bytes']:
            raise ValueError('Original TMP resource identity differs: '+row['original'])
    mp5_proof = ROOT/'analysis/cof-weapons-20261111/mp5-integration-20261115/PREEDIT-resources.json'
    mp5_rows = []
    mp5_client_rows = []
    mp5_client_inputs = set()
    if args.mp5_player:
        mp5_rows = verify_original(args.sample, mp5_proof)
        mp5_inputs = json.loads(mp5_proof.read_text('utf8'))
        if len(mp5_rows) != 3 or sum(row['size'] for row in mp5_rows) != 701:
            raise ValueError('Incomplete MP5 original resource gate')
        for row in mp5_inputs['resources']:
            path = args.original/row['original']
            if sha(path) != row['sha256'] or path.stat().st_size != row['bytes']:
                raise ValueError('Original MP5 resource identity differs: '+row['original'])
        resource_tool = ROOT/'tools/Prepare-CryOfFearResourcePack.py'
        spec = importlib.util.spec_from_file_location('cof_resource_pack', resource_tool)
        resource_pack = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(resource_pack)
        resource_pack.current_manifest('MP5')
        player = resource_pack.MP5_PLAYER_MODEL
        if sha(args.mp5_player) != player['sha256'] or args.mp5_player.stat().st_size != player['bytes']:
            raise ValueError('Authored MP5 P candidate differs from its explicit review identity')
        local_proof = mp5_proof.with_name('PREEDIT-local-route.json')
        local = json.loads(local_proof.read_text('utf8'))
        client_sample = ROOT/'analysis/cof-weapons-20261111/samples/client.dll'
        archive = ROOT/local['idaArchive'].replace('\\', '/')
        if not local['beforeRouteImplementation'] or sha(archive) != local['idaArchiveSha256']:
            raise ValueError('MP5 local Studio consumer evidence differs')
        mp5_client_rows = verify_original(client_sample, local_proof, [dict(
            va=local['va'], size=local['size'], sha256=local['sha256'], idaEqualsPE=True)],
            'd2a04641b301804f6f449aa68265042b13adc360925b80033d417ec9f38c9c00')
        mp5_client_inputs.update((local_proof, client_sample, archive, resource_tool))
        muzzle_proof = mp5_proof.with_name('PREEDIT-client-muzzle.json')
        muzzle = json.loads(muzzle_proof.read_text('utf8'))
        muzzle_rows = verify_original(client_sample, local_proof,
            muzzle['originalFullIdaRegionsRechecked'], muzzle['sample']['sha256'])
        if sum(row['size'] for row in muzzle_rows) != 2375:
            raise ValueError('Incomplete original MP5 local/world muzzle evidence')
        mp5_client_rows.extend(muzzle_rows)
        flash2 = args.original/'models/flash2.mdl'
        if flash2.stat().st_size != 122304 or sha(flash2) != 'f7f098c0db5eb3254458593d14c6b5a2e2e37af2d4afc1a1e56bb166c1df778c':
            raise ValueError('Original local MP5 flash2 identity differs')
        mp5_client_inputs.update((muzzle_proof, flash2))
    m16_proof=ROOT/'analysis/cof-weapons-20261111/m16-integration-20261115/PREEDIT-resources.json'
    m16_rows=[];m16_client_rows=[];m16_input_paths=set()
    if args.include_m16:
        m16=json.loads(m16_proof.read_text('utf8'))
        if not m16['beforeImplementation']:raise ValueError('M16 requires pre-edit evidence')
        m16_rows=verify_original(args.sample,m16_proof)
        m16_client_sample=ROOT/'analysis/cof-weapons-20261111/client-evidence/samples/client.dll'
        m16_client_rows=verify_original(m16_client_sample,m16_proof,m16['clientRegions'],m16['clientSha256'])
        for item in m16['resources']:
            path=args.original/item['original']
            if path.stat().st_size!=item['bytes'] or sha(path)!=item['sha256']:raise ValueError('M16 resource identity differs: '+item['original'])
            m16_input_paths.add(path.resolve())
        view_proof=m16_proof.parent/m16['originalViewEvents']
        if sha(view_proof)!=m16['originalViewEventsSha256']:raise ValueError('M16 view event evidence differs')
        m16_input_paths.update((m16_proof,m16_client_sample,view_proof))
    g43_input_paths=set();g43_rows=[];g43_client_rows=[]
    if args.include_g43:
        g43_proof=ROOT/'analysis/cof-weapons-20261111/g43-20261116/reopened/PREEDIT-resource-host.json'
        g43=json.loads(g43_proof.read_text('utf8'))
        if not g43['beforeImplementation']:raise ValueError('G43 requires pre-edit resource evidence')
        g43_rows=verify_original(args.sample,g43_proof)
        client_sample=ROOT/'analysis/cof-weapons-20261111/samples/client.dll'
        g43_client_rows=verify_original(client_sample,g43_proof,g43['clientRegions'],g43['clientSha256'])
        parent=g43_proof.parent/g43['parentProof']
        if sha(parent)!=g43['parentProofSha256']:raise ValueError('G43 parent evidence changed')
        g43_input_paths.update((g43_proof,client_sample,parent))
        for name,digest in g43['archives'].items():
            archive=g43_proof.parent/name;g43_input_paths.add(archive)
            if sha(archive)!=digest:raise ValueError('G43 IDA archive changed')
        for record in g43['sharedArchives']:
            archive=ROOT/record['path'];g43_input_paths.add(archive)
            if sha(archive)!=record['sha256']:raise ValueError('G43 shared IDA archive changed')
        for record in g43['resources']:
            source=args.original/record['original'];g43_input_paths.add(source)
            if source.stat().st_size!=record['bytes'] or sha(source)!=record['sha256']:
                raise ValueError('G43 original resource changed')
    shotgun_paths = set()
    shotgun_rows = []
    shotgun_full_rows = []
    shotgun_client_rows = []
    if args.include_shotgun:
        full_proof=ROOT/'analysis/cof-weapons-20261111/shotgun-20261116/integration-20261117/PREEDIT-resources-native-audio.json'
        full=json.loads(full_proof.read_text('utf-8'))
        if not full['beforeImplementation']:raise ValueError('Missing shotgun full pre-edit proof')
        shotgun_full_rows=verify_original(args.sample,full_proof)
        client_sample=ROOT/'analysis/cof-weapons-20261111/samples/client.dll'
        shotgun_client_rows=verify_original(client_sample,full_proof,full['clientRegions'],full['clientSha256'])
        shotgun_paths.update((full_proof,client_sample))
        for name,digest in full['archives'].items():
            path=full_proof.parent/name
            if sha(path)!=digest:raise ValueError('Shotgun original audio archive changed')
            shotgun_paths.add(path)
        for row in full['assets']:
            path=args.original/row['original']
            if path.stat().st_size!=row['bytes'] or sha(path)!=row['sha256']:raise ValueError('Shotgun source asset changed')
            shotgun_paths.add(path)
        if (args.original/full['missingOriginalLocalWave']).exists():raise ValueError('Original missing draw request now exists; re-audit its consumer')
    if args.include_shotgun_core:
        shotgun_proof = ROOT/'analysis/cof-weapons-20261111/shotgun-20261116/cold-20261117/PREEDIT-core.json'
        shotgun = json.loads(shotgun_proof.read_text('utf-8'))
        if not shotgun['beforeImplementation']: raise ValueError('Missing original shotgun pre-edit proof')
        shotgun_rows = verify_original(args.sample, shotgun_proof)
        shotgun_paths.add(shotgun_proof)
        for name, digest in shotgun['archives'].items():
            path = shotgun_proof.parent/name
            if sha(path) != digest: raise ValueError('Changed original shotgun IDA archive')
            shotgun_paths.add(path)
        for record in shotgun['assets']:
            path = args.original/record['path']
            if path.stat().st_size != record['bytes'] or sha(path) != record['sha256']:
                raise ValueError('Changed original shotgun resource: '+record['path'])
            shotgun_paths.add(path)
    glock_proof = ROOT/'analysis/cof-weapons-20261111/model-evidence/cold-resources-before-gate.json'
    glock_raw = ROOT/'analysis/cof-weapons-20261111/server-evidence/glock-byte-raw.json'
    glock_rows = verify_original(args.sample, glock_proof)
    raw = json.loads(glock_raw.read_text('utf-8'))
    if len(glock_rows) != 86 or sum(r['size'] for r in glock_rows) != 9987:
        raise ValueError('Incomplete Glock original gate')
    if [hashlib.sha256(bytes.fromhex(c['data'])).hexdigest() for c in raw['chunks']] != [r['sha256'] for r in glock_rows]:
        raise ValueError('Original Glock IDA capture differs')
    gate = json.loads(glock_proof.read_text('utf-8'))
    empty = dict(gate['authorizedNarrowImplementation']['emptyHelper'])
    empty_bytes = ROOT/'analysis/cof-weapons-20261111'/empty['idaByteCapture']
    empty_verification = ROOT/'analysis/cof-weapons-20261111'/empty['storedVerification']
    captured = json.loads(empty_bytes.read_text('utf-8'))
    checked = json.loads(empty_verification.read_text('utf-8'))
    if (int(captured['addr'], 16) != int(empty['va'], 16) or
        len(bytes.fromhex(captured['hex'])) != empty['size'] or
        hashlib.sha256(bytes.fromhex(captured['hex'])).hexdigest() != empty['sha256'] or
        checked['sha256'] != empty['sha256'] or not checked['equal']):
        raise ValueError('Complete original EmptyClick IDA capture differs')
    empty['idaEqualsPE'] = checked['equal']
    empty_rows = verify_original(args.sample, glock_proof, [empty])
    for argument in gate['glockPrecache']['literalArguments']:
        if argument.get('missing'):
            continue
        path = args.original/('sound/' if argument['value'].endswith('.wav') else '')/argument['value']
        if sha(path) != argument['sha256'] or path.stat().st_size != argument['bytes']:
            raise ValueError('Glock original Precache resource identity differs')
    glock_metadata = args.original/'inventoryitems/weapons/weapon_glock.txt'
    if sha(glock_metadata) != '6feaf3751ef40181e87f69912af7b817b9a1b93c2143aa7281276f2007b424d8':
        raise ValueError('Original Glock inventory metadata identity differs')
    metadata = args.original/'inventoryitems/weapons/weapon_p345.txt'
    if sha(metadata) != '376a05dad38387981be4a7f88a1a6444582f5781afd209df9a3d5a7ea18bb2fe':
        raise ValueError('Original inventory metadata identity differs')
    sources = [ROOT/'native/csol/server/weapons/guest_cof_resources.cpp',
               ROOT/'native/guest/cof/magazine_model.cpp', Path(__file__).with_name('main.cpp')]
    header = ROOT/'native/guest/cof/resource_catalog.hpp'
    pairs = re.findall(r'\{"([^"]+)", "([^"]+)"\}', header.read_text('utf-8'))
    resources = []
    for original, host in pairs:
        if original == 'models/w_9mmclip.mdl':
            source = args.clip
        else:
            source = args.original/('sound/' if original.endswith('.wav') else '')/original
        resources.append(dict(original=original, host=host, path=str(source.resolve()), sha256=sha(source)))
    for original in ('inventoryitems/weapons/weapon_p345.txt', 'inventoryitems/weapons/weapon_glock.txt', 'inventoryitems/weapons/weapon_revolver.txt', 'inventoryitems/weapons/weapon_vp70.txt',
                     'inventoryitems/weapons/weapon_tmp.txt', 'inventoryitems/weapons/weapon_mp5.txt', 'inventoryitems/weapons/weapon_m16.txt', 'inventoryitems/weapons/weapon_g43.txt', 'aurora/gunsmoke.aur'):
        path = args.original/original
        resources.append(dict(original=original, path=str(path.resolve()), sha256=sha(path)))
    resources.append(dict(original='models/w_9mmclipT.mdl', host='models/guest/cof/common/w_9mmclipT.mdl',
        path=str(args.clip_texture.resolve()), sha256=sha(args.clip_texture)))
    project = SDK/'msvc/ReGameDLL.vcxproj'
    inputs = set(sources) | {header, Path(__file__).resolve(), Path(__file__).with_name('README.md'),
        args.sample.resolve(), proof, revolver_proof, vp70_raw, tmp_proof, glock_proof, glock_raw, empty_bytes, empty_verification, project, args.environment.resolve(), ROOT/'.tools/clang-toolchain.json',
        ROOT/'external/ReHLDS/rehlds/engine/pr_cmds.cpp', ROOT/'external/ReHLDS/rehlds/engine/sv_main.cpp'}
    inputs.update(Path(r['path']) for r in resources)
    inputs.update(m16_input_paths)
    inputs.update(g43_input_paths)
    inputs.update(shotgun_paths)
    if args.mp5_player:
        inputs.update((mp5_proof, args.mp5_player.resolve()))
        inputs.update(mp5_client_inputs)
    if args.presentation:
        for name in ('weapon_cof_glock.txt','weapon_cof_p345.txt','guest/cof/cglock.spr','guest/cof/cp345.spr','guest/cof/glock_ammo.spr','guest/cof/p345_ammo.spr'):
            inputs.add((args.presentation/'sprites'/name).resolve(strict=True))
    includes = re.search(r'<AdditionalIncludeDirectories>(.*?)</AdditionalIncludeDirectories>',
                         project.read_text('utf-8-sig'))[1].split(';')
    includes = [(project.parent/v[len('$(ProjectDir)'):].replace('\\', '/').lstrip('/')).resolve()
                for v in includes if v.startswith('$(ProjectDir)')]
    config = json.loads((ROOT/'.tools/clang-toolchain.json').read_text('utf-8-sig'))
    compiler = Path(config['root'])/'bin/clang-cl.exe'
    compiler_before = sha(compiler)
    env = os.environ | json.loads(args.environment.read_text('utf-8-sig'))
    output.mkdir(parents=True)
    if args.include_shotgun_core or args.include_shotgun:
        sys.path.insert(0, str(ROOT/'tools'))
        from cryoffear_shotgun_burst import author
        source = args.original/'models/weapons/shotgun/v_shotgun.mdl'
        view = output/'v_shotgun.mdl'
        view.write_bytes(author(source.read_bytes()))
        inputs.update((source.resolve(), view, ROOT/'tools/cryoffear_shotgun_burst.py',
                       ROOT/'tools/cryoffear_studio.py', ROOT/'tools/csol_sequence_rebind.py'))
    temp = output/'temp'
    temp.mkdir()
    env.update(TEMP=str(temp), TMP=str(temp))
    defs = ('REGAMEDLL_ADD REGAMEDLL_API REGAMEDLL_FIXES REGAMEDLL_SSE REGAMEDLL_SELF '
            'REGAMEDLL_CHECKS UNICODE_FIXES BUILD_LATEST BUILD_LATEST_FIXES CLIENT_WEAPONS '
            'USE_QSTRING _CRT_SECURE_NO_WARNINGS NDEBUG').split()
    flags = ['/nologo', '--target=i686-pc-windows-msvc', '/std:c++20', '/EHsc', '/MT', '/utf-8',
             '/O2', '/clang:-O3', '/clang:-flto=thin', '/clang:-fuse-ld=lld', '/arch:AVX2',
             '/fp:precise', '/clang:-ffp-contract=off', '/Gy', '/Gw',
             *('/D'+d for d in defs), *('/I'+str(p) for p in includes), '/I'+str(ROOT)]
    commands = []
    for i, source in enumerate(sources):
        dep = output/f'{i}.d'
        command = [str(compiler), *flags, '/clang:-M', '/clang:-MF', '/clang:'+str(dep), str(source)]
        commands.append(command)
        run = subprocess.run(command, cwd=output, env=env, capture_output=True, text=True, timeout=60)
        (output/f'{i}-headers.log').write_text(run.stdout+run.stderr, 'utf-8')
        run.check_returncode()
        make = dep.read_text().replace(chr(92)+chr(10), ' ')
        inputs.update(Path(v.replace(chr(92)+' ', ' ')).resolve()
                      for v in re.findall(r'(?:\\ |[^\s])+', make.split(':', 1)[1]))
    before = {str(p): sha(p) for p in sorted(inputs)}
    revision = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True).strip()
    exe = output/'resources.exe'
    command = [str(compiler), *flags, *map(str, sources), '/Fe:'+str(exe),
               '/link', '/machine:x86', '/threads:1', '/opt:ref']
    compile_run = subprocess.run(command, cwd=output, env=env, capture_output=True, text=True, timeout=90)
    (output/'compile.log').write_text(compile_run.stdout+compile_run.stderr, 'utf-8')
    test = None
    if not compile_run.returncode:
        extra = [str(args.presentation.resolve()) if args.presentation else ''] if args.mp5_player else \
            [str(args.presentation.resolve())] if args.presentation else []
        if args.mp5_player:
            extra.append(str(args.mp5_player.resolve()))
        if args.include_m16:
            if not extra:extra=['']
            if len(extra)==1:extra.append('')
            extra.append('m16')
        if args.include_g43:
            while len(extra)<3:extra.append('')
            extra.append('g43')
        if args.include_shotgun_core:
            while len(extra)<4:extra.append('')
            extra.append(str(view))
        if args.include_shotgun:
            while len(extra)<5:extra.append('')
            extra.append(str(view))
        test = subprocess.run([str(exe), str(args.original.resolve()), str(args.clip.resolve()),
                               str(args.clip_texture.resolve()), *extra],
                              cwd=output, capture_output=True, text=True, timeout=30)
        (output/'test.log').write_text(test.stdout+test.stderr, 'utf-8')
    after = {str(p): sha(p) for p in sorted(inputs)}
    success = not compile_run.returncode and test is not None and not test.returncode and before == after and compiler_before == sha(compiler)
    receipt = dict(success=success, revision=revision, command=command, dependencyCommands=commands,
        compilerSha256=compiler_before, before=before, after=after, unchanged=before == after,
        original=dict(sha256=SAMPLE_SHA, regions=rows, revolverRegions=revolver_rows, vp70Regions=vp70_rows, tmpRegions=tmp_rows, mp5Regions=mp5_rows, mp5ClientRegions=mp5_client_rows, m16Regions=m16_rows, m16ClientRegions=m16_client_rows, g43Regions=g43_rows, g43ClientRegions=g43_client_rows, shotgunCoreRegions=shotgun_rows, shotgunRegions=shotgun_full_rows, shotgunClientRegions=shotgun_client_rows, glockRegions=glock_rows, glockEmptyRegions=empty_rows, resourceInputs=resources),
        compiled=compile_run.returncode, tested=test.returncode if test is not None else None,
        sourceCopies=0, boundary='Actual SDK helper and complete real resource bytes with controlled VFS/precache callbacks. No actual engine process, weapon registry, client voice/particle/backend admission, P grip, deployment, gameplay or performance acceptance.',
        sharedClip='Explicit existing workspace valve model for the named host common dependency; not proof of original CoF VFS inheritance.')
    (output/'receipt.json').write_text(json.dumps(receipt, indent=2), 'utf-8')
    print(test.stdout+test.stderr if test is not None else compile_run.stdout+compile_run.stderr)
    raise SystemExit(0 if success else 1)


if __name__ == '__main__':
    main()
