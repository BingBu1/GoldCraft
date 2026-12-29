# SPDX-License-Identifier: GPL-3.0-or-later
"""Check P345's shared effect dispatch with actual SDK and player models."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import runpy
import subprocess

ROOT = Path(__file__).resolve().parents[2]
SDK = ROOT / 'external/ReGameDLL_CS/regamedll'


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def body(path, signature, only=False):
    text = path.read_text('utf-8-sig'); start = text.index(signature)
    at = text.index('{', start); end = at + 1; depth = 1
    while depth:
        depth += (text[end] == '{') - (text[end] == '}'); end += 1
    return text[at + 1:end - 1] if only else text[start:end]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('compiler', 'environment', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    parser.add_argument('--shotgun-proof',type=Path)
    parser.add_argument('--shotgun-spread-proof',type=Path)
    parser.add_argument('--g43-proof',type=Path)
    parser.add_argument('--g43-aurora-proof',type=Path)
    parser.add_argument('--sample',type=Path)
    parser.add_argument('--client-sample',type=Path)
    args = parser.parse_args(); output = args.output.resolve()
    if output.exists() or not output.is_relative_to(ROOT / 'build'):
        raise ValueError('Use a fresh workspace build directory')
    for path in (args.output.absolute(), *args.output.absolute().parents):
        if path.is_symlink() or os.path.isjunction(path):
            raise ValueError('Linked output directory rejected')
    output.mkdir(parents=True)
    canonical_fixture=ROOT/'tests/cryoffear-owner-runtime/main.cpp'
    prefix=canonical_fixture.read_text('utf-8-sig').split('int main(int argc, char** argv)',1)[0]
    prefix=prefix.replace('../cryoffear-glock-weapon/main.cpp','tests/cryoffear-glock-weapon/main.cpp')
    (output/'shared-owner-runtime-sdk.inc').write_text(prefix,'utf-8')
    model_runner = ROOT / 'tests/cryoffear-player-animation/run.py'
    model_specs = runpy.run_path(str(model_runner))['MODELS']
    model_root = ROOT / 'sandbox/cs-server/Half-Life/cstrike/models/player'
    models = [model_root / name / (name + '.mdl') for name, _ in model_specs]
    for model, (_, expected) in zip(models, model_specs):
        if sha(model) != expected:
            raise ValueError('Actual model identity changed: ' + str(model))
    sources = [ROOT / 'tests/cryoffear-p345-effect-dispatch/main.cpp',
        ROOT / 'native/csol/server/weapons/ammo_registry.cpp',
        ROOT / 'native/csol/server/weapons/guest_cof_owner_runtime.cpp',
        ROOT / 'native/csol/server/weapons/guest_cof_p345_owner.cpp',
        ROOT / 'native/csol/server/weapons/guest_cof_effects.cpp',
        ROOT / 'native/guest/cof/server/p345_weapon.cpp',
        ROOT / 'native/guest/cof/server/revolver_weapon.cpp',
        ROOT / 'native/guest/cof/server/vp70_weapon.cpp',
        ROOT / 'native/guest/cof/server/tmp_weapon.cpp',
        ROOT / 'native/guest/cof/server/mp5_weapon.cpp',
        ROOT / 'native/guest/cof/server/m16_weapon.cpp',
        ROOT / 'native/guest/cof/m16_control.cpp',
        ROOT / 'native/guest/cof/m16_shot.cpp',
        ROOT / 'native/guest/cof/server/shotgun_weapon.cpp',
        *[ROOT/('native/guest/cof/'+name+'.cpp') for name in ('shotgun_control','shotgun_aim','shotgun_frame','shotgun_shot')],
        ROOT / 'native/guest/cof/server/g43_weapon.cpp',
        ROOT / 'native/guest/cof/g43_control.cpp',ROOT / 'native/guest/cof/g43_aim.cpp',
        ROOT / 'native/guest/cof/g43_frame.cpp',ROOT / 'native/guest/cof/g43_shot.cpp',
        ROOT / 'native/guest/cof/server/famas_weapon.cpp',
        *[ROOT/('native/guest/cof/'+name+'.cpp') for name in ('famas_control','famas_aim','famas_frame','famas_reload','famas_shot')],
        ROOT / 'native/guest/cof/mp5_primary.cpp',
        ROOT / 'native/guest/cof/automatic_sound.cpp',
        *[ROOT/('native/guest/cof/server/'+name+'.cpp') for name in ('control_dispatch','crosshair_dispatch','effects_dispatch','screen_shake','sound_dispatch')],
        *[ROOT/('native/guest/cof/'+name+'.cpp') for name in ('control_protocol','crosshair_protocol','particle_protocol','presentation_protocol','sound_protocol')],
        ROOT / 'native/csol/server/weapons/guest_cof_owner.cpp',
        ROOT / 'native/guest/cof/server/owner_state.cpp',
        ROOT / 'native/guest/cof/server/glock_weapon.cpp',
        ROOT / 'native/guest/cof/magazine_actions.cpp',
        ROOT / 'native/guest/cof/magazine_reload.cpp', ROOT / 'native/guest/cof/spread.cpp',
        ROOT / 'native/guest/cof/server/player_animation.cpp', ROOT / 'native/guest/cof/player_actions.cpp']
    inputs = set(sources) | set(models) | {Path(__file__).resolve(), model_runner,
        args.environment.resolve(), SDK / 'msvc/ReGameDLL.vcxproj',canonical_fixture}
    original={}
    if args.g43_proof is not None:
        if args.sample is None or args.client_sample is None or args.g43_aurora_proof is None:
            parser.error('G43 requires both matched samples and both pre-edit proofs')
        proof=json.loads(args.g43_proof.read_text('utf-8-sig'))
        addon=json.loads(args.g43_aurora_proof.read_text('utf-8-sig'))
        if not proof['beforeImplementation'] or not addon['beforeImplementation'] or sha(args.sample)!=proof['sampleSha256'] or sha(args.client_sample)!=proof['clientSha256'] or addon['clientSha256']!=proof['clientSha256'] or addon['parentProofSha256']!=sha(args.g43_proof):
            raise ValueError('G43 original identity/pre-edit proof mismatch')
        inputs.update((args.g43_proof.resolve(),args.g43_aurora_proof.resolve(),args.sample.resolve(),args.client_sample.resolve()))
        for row in proof['proofs']:
            path=ROOT/row['path'];inputs.add(path)
            if sha(path)!=row['sha256']:raise ValueError('Original G43 archive changed')
        def region_sha(image,row):
            nt=int.from_bytes(image[60:64],'little');opt=nt+24;base=int.from_bytes(image[opt+28:opt+32],'little')
            sections=opt+int.from_bytes(image[nt+20:nt+22],'little');rva=int(row.get('va',row.get('addr')),16)-base
            for i in range(int.from_bytes(image[nt+6:nt+8],'little')):
                at=sections+i*40;va=int.from_bytes(image[at+12:at+16],'little');size=int.from_bytes(image[at+16:at+20],'little')
                if va<=rva and rva+row['size']<=va+size:
                    raw=int.from_bytes(image[at+20:at+24],'little')+rva-va
                    return hashlib.sha256(image[raw:raw+row['size']]).hexdigest()
            raise ValueError('Original G43 region not file-backed')
        for sample,regions in ((args.sample,proof['mpRegions']),(args.client_sample,proof['clientRegions']+[addon['consumer']])):
            image=sample.read_bytes()
            for row in regions:
                if region_sha(image,row)!=row['sha256']:raise ValueError('Original G43 region mismatch')
        original=dict(sampleSha256=sha(args.sample),clientSha256=sha(args.client_sample),g43ProofSha256=sha(args.g43_proof),
            auroraProofSha256=sha(args.g43_aurora_proof),mpRegions=len(proof['mpRegions']),clientRegions=len(proof['clientRegions'])+1)
    if args.shotgun_proof is not None:
        if args.g43_proof is None or args.shotgun_spread_proof is None:
            parser.error('870 requires G43 evidence, both matched samples and its player-frame spread proof')
        proof=json.loads(args.shotgun_proof.read_text('utf-8-sig'))
        if not proof['beforeImplementation'] or sha(args.sample)!=proof['sampleSha256'] or sha(args.client_sample)!=proof['clientSha256']:
            raise ValueError('870 original identity/pre-edit proof mismatch')
        inputs.add(args.shotgun_proof.resolve())
        for row in proof['proofs']:
            path=ROOT/row['path'];inputs.add(path)
            if sha(path)!=row['sha256']:raise ValueError('Original 870 archive changed')
        for sample,regions in ((args.sample,proof['mpRegions']),(args.client_sample,proof['clientRegions'])):
            image=sample.read_bytes()
            for row in regions:
                if region_sha(image,row)!=row['sha256']:raise ValueError('Original 870 region mismatch')
        original.update(shotgunProofSha256=sha(args.shotgun_proof),shotgunMpRegions=len(proof['mpRegions']),shotgunClientRegions=len(proof['clientRegions']))
        spread=json.loads(args.shotgun_spread_proof.read_text('utf8'));inputs.add(args.shotgun_spread_proof.resolve())
        if not spread['beforeImplementation'] or spread['sampleSha256']!=sha(args.sample):raise ValueError('870 player-frame evidence mismatch')
        for row in spread['regions']:
            if region_sha(args.sample.read_bytes(),row)!=row['sha256']:raise ValueError('Original 870 player-frame region mismatch')
        for path,digest in spread['archives'].items():
            path=args.shotgun_spread_proof.parent/path;inputs.add(path.resolve())
            if sha(path)!=digest:raise ValueError('Original 870 player-frame archive changed')
        original.update(shotgunSpreadProofSha256=sha(args.shotgun_spread_proof),shotgunSpreadRegions=len(spread['regions']))
    for name, path, sig, only in (
        ('sdk-sequence-info.inc', SDK / 'dlls/animation.cpp', 'void GetSequenceInfo(', False),
        ('sdk-sequence-flags.inc', SDK / 'dlls/animation.cpp', 'int GetSequenceFlags(', False),
        ('sdk-reset-sequence.inc', SDK / 'dlls/animating.cpp', 'void EXT_FUNC CBaseAnimating::__API_HOOK(ResetSequenceInfo)()', True)):
        inputs.add(path); (output / name).write_text(body(path, sig, only), 'utf-8')
    lifecycle = []
    for path, sig in (
        (SDK / 'dlls/weapons.cpp', 'void CBasePlayerWeapon::Spawn()'),
        (SDK / 'dlls/weapons.cpp', 'void CBasePlayerItem::AttachToPlayer('),
        (SDK / 'dlls/weapons.cpp', 'int CBasePlayerWeapon::AddToPlayer('),
        (SDK / 'dlls/weapons.cpp', 'int CBasePlayerItem::AddToPlayer('),
        (SDK / 'dlls/weapons.cpp', 'int CBasePlayerWeapon::AddDuplicate('),
        (SDK / 'dlls/player.cpp', 'int CBasePlayer::GetAmmoIndex('),
        (SDK / 'dlls/player.cpp', 'bool CBasePlayer::HasPlayerItem('),
        (SDK / 'dlls/weapons.cpp', 'const char *CBasePlayerItem::pszAmmo1('),
        (SDK / 'dlls/weapons.cpp', 'const char *CBasePlayerItem::pszAmmo2('),
        (SDK / 'dlls/API/CSPlayerItem.cpp', 'EXT_FUNC void CCSPlayerItem::SetItemInfo('),
        (SDK / 'dlls/API/CSPlayerItem.cpp', 'EXT_FUNC int CCSPlayerItem::GetItemInfo('),
        (SDK / 'dlls/util.cpp', 'void UTIL_SetOrigin('),
        (SDK / 'dlls/util.cpp', 'void UTIL_SetSize(')):
        inputs.add(path); lifecycle.append(body(path, sig).replace('m_ItemInfoEx', 'CSPlayerItem()->m_ItemInfo'))
    (output / 'sdk-world-lifecycle.inc').write_text('\n'.join(lifecycle), 'utf-8')
    recoil_source = SDK / 'dlls/weapons.cpp'
    inputs.add(recoil_source)
    kickback = body(recoil_source, 'void EXT_FUNC CBasePlayerWeapon::__API_HOOK(KickBack)(')
    (output / 'sdk-kickback.inc').write_text(
        kickback.replace('EXT_FUNC ', '').replace('__API_HOOK(KickBack)', 'KickBack'), 'utf-8')
    random_source = SDK / 'dlls/util.cpp'
    inputs.add(random_source)
    random_text = random_source.read_text('utf-8-sig')
    seeds = random_text[random_text.index('unsigned int seed_table'):random_text.index('int g_groupmask')]
    (output / 'sdk-shared-random.inc').write_text('static unsigned int glSeed;\n' + seeds + '\n'.join(body(random_source, signature) for signature in (
        'unsigned int U_Random()', 'void U_Srand(', 'int UTIL_SharedRandomLong(', 'float UTIL_SharedRandomFloat(')), 'utf-8')
    aborts = []
    for header, classes in (
        ('cbase.h', ('CBaseEntity', 'CBaseDelay', 'CBaseAnimating', 'CBaseToggle')),
        ('basemonster.h', ('CBaseMonster',)), ('player.h', ('CBasePlayer',)),
        ('weapons.h', ('CBasePlayerItem', 'CBasePlayerWeapon'))):
        path = SDK / 'dlls' / header; inputs.add(path); text = path.read_text('utf-8-sig')
        for cls in classes:
            match = re.search(r'class ' + cls + r'\s*(?::[^{};]+)?\s*{', text)
            at = match.end(); end = at; depth = 1
            while depth:
                depth += (text[end] == '{') - (text[end] == '}'); end += 1
            for sig in re.findall(r'virtual\s+([^;{}\n]+);', text[at:end - 1]):
                sig = re.sub(r'\s*=\s*[^,)]+', '', sig)
                sig = re.sub(r'\bEXPORT\b', '', sig).strip()
                match = re.fullmatch(r'(.*?)([A-Za-z_][A-Za-z_0-9]*)(\s*\(.*)', sig)
                if not match:
                    raise ValueError('Unparsed SDK virtual ' + sig)
                aborts.append(match[1] + cls + '::' + match[2] + match[3] + ' { std::abort(); }')
    replaced = ('void CBasePlayerWeapon::Spawn(', 'void CBasePlayerItem::AttachToPlayer(',
                'int CBasePlayerWeapon::AddToPlayer(', 'int CBasePlayerItem::AddToPlayer(',
                'int CBasePlayerWeapon::AddDuplicate(')
    replaced+=('void CBasePlayerWeapon::SendWeaponAnim(',)
    (output / 'sdk-abort-virtuals.inc').write_text('\n'.join(p for p in aborts if not p.startswith(replaced)), 'utf-8')
    project = SDK / 'msvc/ReGameDLL.vcxproj'
    includes = re.search(r'<AdditionalIncludeDirectories>(.*?)</AdditionalIncludeDirectories>',
                         project.read_text('utf-8-sig'))[1].split(';')
    includes = [(project.parent / p[len('$(ProjectDir)'):].replace('\\', '/').lstrip('/')).resolve()
                for p in includes if p.startswith('$(ProjectDir)')]
    definitions = ('REGAMEDLL_ADD REGAMEDLL_API REGAMEDLL_FIXES REGAMEDLL_SSE REGAMEDLL_SELF '
                   'REGAMEDLL_CHECKS UNICODE_FIXES BUILD_LATEST BUILD_LATEST_FIXES CLIENT_WEAPONS '
                   'USE_QSTRING _CRT_SECURE_NO_WARNINGS NDEBUG').split()
    flags = ['/nologo', '--target=i686-pc-windows-msvc', '/std:c++20', '/EHsc', '/MT', '/utf-8',
        '/O2', '/clang:-O3', '/clang:-flto=thin', '/clang:-fuse-ld=lld', '/arch:AVX2', '/fp:precise',
        '/clang:-ffp-contract=off', '/Gy', '/Gw', *('/D' + d for d in definitions),
        *('/I' + str(p) for p in includes), '/I' + str(ROOT), '/I' + str(output),
        '/I'+str(ROOT/'native/include'), '/I'+str(ROOT/'external/MetaHookSv-20261007/MetaHook/thirdparty/rapidjson/include')]
    environment = os.environ | json.loads(args.environment.read_text('utf-8-sig'))
    temp = output / 'temp'; temp.mkdir(); environment.update(TEMP=str(temp), TMP=str(temp))
    dependency_commands = []
    for index, source in enumerate(sources):
        dep = output / f'{index}.d'
        command = [str(args.compiler), *flags, '/clang:-M', '/clang:-MF', '/clang:' + str(dep), str(source)]
        dependency_commands.append(command)
        run = subprocess.run(command, cwd=output, env=environment, capture_output=True, text=True, timeout=60)
        (output / f'{index}-headers.log').write_text(run.stdout + run.stderr, 'utf-8')
        if run.returncode:
            raise RuntimeError('Dependency discovery failed; see headers log')
        make = dep.read_text().replace(chr(92) + chr(10), ' ')
        inputs.update(Path(p.replace(chr(92) + ' ', ' ')).resolve()
                      for p in re.findall(r'(?:\\ |[^\s])+', make.split(':', 1)[1]))
    inputs.update(output.glob('*.inc'))
    before = {str(p): sha(p) for p in sorted(inputs)}; compiler_hash = sha(args.compiler)
    revision = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True).strip()
    executable = output / 'owner-runtime.exe'
    command = [str(args.compiler), *flags, *map(str, sources), '/Fe:' + str(executable),
               '/link', '/machine:x86', '/threads:1', '/opt:ref']
    compiled = subprocess.run(command, cwd=output, env=environment, capture_output=True, text=True, timeout=600)
    (output / 'compile.log').write_text(compiled.stdout + compiled.stderr, 'utf-8')
    tested = None
    if not compiled.returncode:
        tested = subprocess.run([str(executable), str(models[0]), *(["g43"] if args.g43_proof is not None else []), *(["shotgun"] if args.shotgun_proof is not None else [])], cwd=output,
                                capture_output=True, text=True, timeout=30)
        (output / 'test.log').write_text(tested.stdout + tested.stderr, 'utf-8')
    after = {str(p): sha(p) for p in sorted(inputs)}
    success = (not compiled.returncode and tested is not None and not tested.returncode and
               before == after and compiler_hash == sha(args.compiler))
    receipt = dict(original=original, success=success, revision=revision, command=command, dependencyCommands=dependency_commands,
        compiled=compiled.returncode, tested=tested.returncode if tested else None,
        before=before, after=after, compilerSha256=compiler_hash, unchanged=before == after, sourceCopies=0,
        boundary='Actual shared Glock/P345 effect dispatcher and real packet codecs/senders; controlled native engine callbacks; no external transport, deployment or gameplay acceptance')
    (output / 'receipt.json').write_text(json.dumps(receipt, indent=2), 'utf-8')
    print((tested.stdout + tested.stderr) if tested else compiled.stdout + compiled.stderr)
    raise SystemExit(0 if success else 1)


if __name__ == '__main__':
    main()
