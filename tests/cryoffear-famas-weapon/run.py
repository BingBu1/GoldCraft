# SPDX-License-Identifier: GPL-3.0-or-later
"""Compile actual SDK FAMAS lifecycle with verified original control/shot components."""
import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import subprocess

ROOT=Path(__file__).resolve().parents[2]
SDK=ROOT/'external/ReGameDLL_CS/regamedll'
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def body(path,signature,only=False):
    text=path.read_text('utf-8-sig');start=text.index(signature);at=text.index('{',start);end=at+1;depth=1
    while depth:depth+=(text[end]=='{')-(text[end]=='}');end+=1
    return text[at+1:end-1] if only else text[start:end]

def main(factory=False):
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('sample','proof','camera-proof','client-sample','view-model','compiler','environment','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();output=a.output.absolute()
    gitBefore=subprocess.check_output(['git','rev-parse','HEAD'],cwd=ROOT,text=True).strip()
    for path in (output,*output.parents):
        if path.is_symlink() or os.path.isjunction(path):raise ValueError('Linked output path')
    if output.exists() or not output.resolve().is_relative_to(ROOT/'build'):raise ValueError('Use fresh workspace build directory')
    output.mkdir(parents=True)
    sources=[ROOT/'tests/cryoffear-famas-weapon/main.cpp',ROOT/'native/guest/cof/server/famas_weapon.cpp',
        ROOT/'native/csol/server/weapons/ammo_registry.cpp',
        ROOT/'native/guest/cof/famas_control.cpp',ROOT/'native/guest/cof/famas_shot.cpp',
        ROOT/'native/guest/cof/famas_aim.cpp',ROOT/'native/guest/cof/famas_frame.cpp',ROOT/'native/guest/cof/famas_reload.cpp',
        ROOT/'native/guest/cof/m16_control.cpp',ROOT/'native/guest/cof/magazine_reload.cpp',
        ROOT/'native/guest/cof/spread.cpp',ROOT/'native/guest/cof/server/player_animation.cpp',ROOT/'native/guest/cof/player_actions.cpp']
    if factory:
        sources[0]=ROOT/'tests/cryoffear-famas-factory/main.cpp'
        sources.append(ROOT/'native/csol/server/weapons/guest_cof_famas_factory.cpp')
    project=SDK/'msvc/ReGameDLL.vcxproj'
    model=ROOT/'sandbox/cs-server/Half-Life/cstrike/models/player/urban/urban.mdl'
    inputs=set(sources)|{project,model,a.environment.resolve(),Path(__file__).resolve(),a.proof.resolve(),a.sample.resolve()}
    proof=json.loads(a.proof.read_text('utf-8-sig'))
    if sha(a.sample)!=proof['sampleSha256'] or not proof['beforeImplementation']:raise ValueError('Original identity/pre-edit proof mismatch')
    pe=a.sample.read_bytes();nt=int.from_bytes(pe[60:64],'little');count=int.from_bytes(pe[nt+6:nt+8],'little')
    opt=nt+24;optional=int.from_bytes(pe[nt+20:nt+22],'little');base=int.from_bytes(pe[opt+28:opt+32],'little')
    regions=proof['newRegions']+proof['sharedInventory']
    scheduler=actionOwnership=None
    for name,digest in proof['archives'].items():
        path=a.proof.parent/name;inputs.add(path)
        if sha(path)!=digest:raise ValueError('Pre-edit archive mismatch: '+name)
    for region in regions:
        rva=int(region['va'],16)-base;found=False
        for i in range(count):
            at=opt+optional+i*40;virtual=int.from_bytes(pe[at+12:at+16],'little');size=int.from_bytes(pe[at+16:at+20],'little');raw=int.from_bytes(pe[at+20:at+24],'little')
            if virtual<=rva and rva+region['size']<=virtual+size:
                start=raw+rva-virtual;got=hashlib.sha256(pe[start:start+region['size']]).hexdigest();found=True;break
        if not found or got!=region['sha256']:raise ValueError('Original region mismatch: '+region['va'])
    if factory:
        inputs.add(ROOT/'tests/cryoffear-famas-factory/run.py')
        factory_proof=ROOT/'analysis/cof-weapons-20261111/famas-20261118/PREEDIT-cold-factory.json'
        record=json.loads(factory_proof.read_text('utf-8'))
        if not record['beforeImplementation'] or record['sampleSha256']!=sha(a.sample):raise ValueError('Factory pre-edit identity mismatch')
        for region in record['regions']:
            rva=int(region['va'],16)-base;found=False
            for i in range(count):
                at=opt+optional+i*40;virtual=int.from_bytes(pe[at+12:at+16],'little');size=int.from_bytes(pe[at+16:at+20],'little');raw=int.from_bytes(pe[at+20:at+24],'little')
                if virtual<=rva and rva+region['size']<=virtual+size:
                    start=raw+rva-virtual;found=hashlib.sha256(pe[start:start+region['size']]).hexdigest()==region['sha256'];break
            if not found:raise ValueError('Factory original bytes differ')
        inputs.add(factory_proof)
        for name,digest in record['archives'].items():
            path=factory_proof.parent/name;inputs.add(path)
            if sha(path)!=digest:raise ValueError('Factory IDA archive differs')
        path=SDK/'dlls/cbase.cpp';inputs.add(path)
        (output/'sdk-on-create.inc').write_text(body(path,'void CBaseEntity::OnCreate()'),'utf-8')
    shared=ROOT/proof['sharedProof'];inputs.add(shared)
    if sha(shared)!=proof['sharedProofSha256']:raise ValueError('Shared inventory proof mismatch')
    camera=json.loads(a.camera_proof.read_text('utf-8-sig'))
    if not camera['beforeImplementation'] or camera['sampleSha256']!=sha(a.sample) or camera['clientSha256']!=sha(a.client_sample):raise ValueError('CameraZoom original identity/pre-edit proof mismatch')
    inputs.update((a.camera_proof.resolve(),a.client_sample.resolve()))
    for record in camera['archives']:
        path=a.camera_proof.parent/record['path'];inputs.add(path)
        if sha(path)!=record['sha256']:raise ValueError('CameraZoom IDA archive changed')
    client_archive=ROOT/camera['clientHandler']['source'];inputs.add(client_archive)
    if sha(client_archive)!=camera['clientHandler']['archiveSha256']:raise ValueError('CameraZoom original client archive changed')
    def region_sha(image,va,length):
        nt=int.from_bytes(image[60:64],'little');opt=nt+24;base=int.from_bytes(image[opt+28:opt+32],'little')
        sections=opt+int.from_bytes(image[nt+20:nt+22],'little');rva=int(va,16)-base
        for i in range(int.from_bytes(image[nt+6:nt+8],'little')):
            at=sections+i*40;virtual=int.from_bytes(image[at+12:at+16],'little');size=int.from_bytes(image[at+16:at+20],'little')
            if virtual<=rva and rva+length<=virtual+size:
                offset=int.from_bytes(image[at+20:at+24],'little')+rva-virtual
                return hashlib.sha256(image[offset:offset+length]).hexdigest()
        raise ValueError('Original camera region is not file-backed')
    if region_sha(pe,'0x100e65e0',36)!=camera['registryByteSha256']:raise ValueError('Original CameraZoom registry mismatch')
    consumer=camera['clientHandler']
    if region_sha(a.client_sample.read_bytes(),consumer['va'],consumer['size'])!=consumer['sha256']:raise ValueError('Original CameraZoom client consumer mismatch')
    for name,digest in proof['componentProofs'].items():
        path=a.proof.parent/name;inputs.add(path)
        if sha(path)!=digest:raise ValueError('FAMAS component pre-edit proof changed: '+name)
    if sha(a.view_model)!='175cb022365adf25dc333b14b63dc7c1d6119817ea65f43f817acc6a7c631e54':raise ValueError('Wrong original FAMAS view model')
    inputs.add(a.view_model.resolve())
    import sys
    sys.path.insert(0,str(ROOT/'tests/cryoffear-famas-weapon'))
    import fidget_oracle
    with (output/'cases.txt').open('w') as cases,(output/'expected.txt').open('w') as expected:
        fidget=fidget_oracle.generate(a.sample,cases,expected)
    for path in (ROOT/'tests/cryoffear-famas-weapon/fidget_oracle.py',ROOT/'tests/cryoffear-vp70-weapon/oracle.py',ROOT/'tests/cryoffear-ballistics/oracle.py'):
        inputs.add(path)
    original=dict(sampleSha256=proof['sampleSha256'],verifiedRegions=len(regions)+1,proofSha256=sha(a.proof),
        cameraProofSha256=sha(a.camera_proof),clientSampleSha256=sha(a.client_sample),cameraClientRegions=1)
    for name,path,sig,only in (
        ('sdk-sequence-info.inc',SDK/'dlls/animation.cpp','void GetSequenceInfo(',False),
        ('sdk-sequence-flags.inc',SDK/'dlls/animation.cpp','int GetSequenceFlags(',False),
        ('sdk-reset-sequence.inc',SDK/'dlls/animating.cpp','void EXT_FUNC CBaseAnimating::__API_HOOK(ResetSequenceInfo)()',True)):
        inputs.add(path);(output/name).write_text(body(path,sig,only),'utf-8')
    lifecycle=[]
    for path,sig in (
        (SDK/'dlls/weapons.cpp','void CBasePlayerWeapon::Spawn()'),
        (SDK/'dlls/weapons.cpp','void CBasePlayerItem::AttachToPlayer('),
        (SDK/'dlls/weapons.cpp','int CBasePlayerWeapon::AddToPlayer('),
        (SDK/'dlls/weapons.cpp','int CBasePlayerItem::AddToPlayer('),
        (SDK/'dlls/weapons.cpp','int CBasePlayerWeapon::AddDuplicate('),
        (SDK/'dlls/player.cpp','int CBasePlayer::GetAmmoIndex('),
        (SDK/'dlls/player.cpp','bool CBasePlayer::HasPlayerItem('),
        (SDK/'dlls/weapons.cpp','const char *CBasePlayerItem::pszAmmo1('),
        (SDK/'dlls/weapons.cpp','const char *CBasePlayerItem::pszAmmo2('),
        (SDK/'dlls/API/CSPlayerItem.cpp','EXT_FUNC void CCSPlayerItem::SetItemInfo('),
        (SDK/'dlls/API/CSPlayerItem.cpp','EXT_FUNC int CCSPlayerItem::GetItemInfo('),
        (SDK/'dlls/util.cpp','void UTIL_SetOrigin('),
        (SDK/'dlls/util.cpp','void UTIL_SetSize(')):
        inputs.add(path);lifecycle.append(body(path,sig).replace('m_ItemInfoEx','CSPlayerItem()->m_ItemInfo'))
    (output/'sdk-world-lifecycle.inc').write_text('\n'.join(lifecycle),'utf-8')
    aborts=[]
    for header,classes in (('cbase.h',('CBaseEntity','CBaseDelay','CBaseAnimating','CBaseToggle')),
                           ('basemonster.h',('CBaseMonster',)),('player.h',('CBasePlayer',)),
                           ('weapons.h',('CBasePlayerItem','CBasePlayerWeapon'))):
        path=SDK/'dlls'/header;inputs.add(path);text=path.read_text('utf-8-sig')
        for cls in classes:
            match=re.search(r'class '+cls+r'\s*(?::[^{};]+)?\s*{',text);at=match.end();end=at;depth=1
            while depth:depth+=(text[end]=='{')-(text[end]=='}');end+=1
            for sig in re.findall(r'virtual\s+([^;{}\n]+);',text[at:end-1]):
                sig=re.sub(r'\s*=\s*[^,)]+','',sig);sig=re.sub(r'\bEXPORT\b','',sig).strip()
                m=re.fullmatch(r'(.*?)([A-Za-z_][A-Za-z_0-9]*)(\s*\(.*)',sig)
                if not m:raise ValueError('SDK declaration not parsed: '+sig)
                aborts.append(m[1]+cls+'::'+m[2]+m[3]+' { std::abort(); }')
    replaced=('void CBasePlayerWeapon::Spawn(','void CBasePlayerItem::AttachToPlayer(',
              'int CBasePlayerWeapon::AddToPlayer(','int CBasePlayerItem::AddToPlayer(',
              'int CBasePlayerWeapon::AddDuplicate(')
    aborts=[v for v in aborts if not v.startswith(replaced) and not (factory and v.startswith('void CBaseEntity::OnCreate('))]
    (output/'sdk-abort-virtuals.inc').write_text('\n'.join(aborts),'utf-8')
    includes=re.search(r'<AdditionalIncludeDirectories>(.*?)</AdditionalIncludeDirectories>',project.read_text('utf-8-sig'))[1].split(';')
    includes=[(project.parent/v[len('$(ProjectDir)'):].replace('\\','/').lstrip('/')).resolve() for v in includes if v.startswith('$(ProjectDir)')]
    defs='REGAMEDLL_ADD REGAMEDLL_API REGAMEDLL_FIXES REGAMEDLL_SSE REGAMEDLL_SELF REGAMEDLL_CHECKS UNICODE_FIXES BUILD_LATEST BUILD_LATEST_FIXES CLIENT_WEAPONS USE_QSTRING _CRT_SECURE_NO_WARNINGS NDEBUG'.split()
    flags=['/nologo','--target=i686-pc-windows-msvc','/std:c++20','/EHsc','/MT','/utf-8','/O2','/clang:-O3',
           '/clang:-flto=thin','/clang:-fuse-ld=lld','/arch:AVX2','/fp:precise','/clang:-ffp-contract=off','-Wno-overriding-option','/Gy','/Gw',
           *('/D'+d for d in defs),*('/I'+str(v) for v in includes),'/I'+str(ROOT),'/I'+str(output)]
    env=os.environ|json.loads(a.environment.read_text('utf-8-sig'));temp=output/'temp';temp.mkdir();env.update(TEMP=str(temp),TMP=str(temp))
    deps=set(inputs);commands=[]
    for i,source in enumerate(sources):
        dep=output/f'{i}.d';command=[str(a.compiler),*flags,'/clang:-M','/clang:-MF','/clang:'+str(dep),str(source)]
        commands.append(command);run=subprocess.run(command,cwd=output,env=env,capture_output=True,text=True,timeout=60)
        (output/f'{i}-headers.log').write_text(run.stdout+run.stderr,'utf-8')
        if run.returncode:raise RuntimeError('SDK dependency discovery failed')
        make=dep.read_text().replace(chr(92)+chr(10),' ')
        deps.update(Path(v.replace(chr(92)+' ',' ')).resolve() for v in re.findall(r'(?:\\ |[^\s])+',make.split(':',1)[1]))
    deps.update(output.glob('*.inc'))
    before={str(v):sha(v) for v in sorted(deps)};compilerBefore=sha(a.compiler)
    exe=output/'famas.exe';command=[str(a.compiler),*flags,*map(str,sources),'/Fe:'+str(exe),'/link','/machine:x86','/threads:1','/opt:ref']
    compiled=subprocess.run(command,cwd=output,env=env,capture_output=True,text=True,timeout=120)
    (output/'compile.log').write_text(compiled.stdout+compiled.stderr,'utf-8');tested=None
    if not compiled.returncode:
        testArgs=[str(exe),str(model),str(a.view_model),str(output/'cases.txt'),str(output/'expected.txt')]
        if scheduler is not None:testArgs.extend((str(output/'cases.txt'),str(output/'expected.txt')))
        tested=subprocess.run(testArgs,cwd=output,capture_output=True,text=True,timeout=30)
        (output/'test.log').write_text(tested.stdout+tested.stderr,'utf-8')
    negative=[]
    handling=None
    if tested is not None and not tested.returncode:
        if not factory:
            samples=output/'shots.csv'
            run=subprocess.run([str(exe),str(model),str(a.view_model),'--handling',str(samples)],
                               cwd=output,capture_output=True,text=True,timeout=30)
            (output/'handling.log').write_text(run.stdout+run.stderr,'utf-8')
            handling=dict(exit=run.returncode,samplesSha256=sha(samples) if samples.is_file() else None)
        text=(output/'expected.txt').read_text();lines=text.splitlines(keepends=True)
        wrong=lines.copy();parts=wrong[0].split();parts[0]=format(int(parts[0],16)^1,'x');wrong[0]=' '.join(parts)+chr(10)
        for name,value in (('empty',''),('truncated',''.join(lines[:-1])),('extra',text+'0'+chr(10)),('wrong',''.join(wrong))):
            path=output/('bad-'+name+'.txt');path.write_text(value)
            run=subprocess.run([str(exe),str(model),str(a.view_model),str(output/'cases.txt'),str(path)],cwd=output,capture_output=True,text=True,timeout=30)
            (output/('bad-'+name+'.log')).write_text(run.stdout+run.stderr,'utf-8')
            negative.append(dict(name=name,exit=run.returncode,passed=run.returncode==2))
    after={str(v):sha(v) for v in sorted(deps)}
    handlingPassed=factory or (handling is not None and handling['exit']==0)
    success=not compiled.returncode and tested is not None and not tested.returncode and handlingPassed and before==after and compilerBefore==sha(a.compiler) and all(v['passed'] for v in negative)
    gitAfter=subprocess.check_output(['git','rev-parse','HEAD'],cwd=ROOT,text=True).strip()
    receipt=dict(success=success,gitBefore=gitBefore,gitAfter=gitAfter,command=command,dependencyCommands=commands,dependencyBefore=before,dependencyAfter=after,
                 compilerSha256=compilerBefore,original=original,compiled=compiled.returncode,tested=tested.returncode if tested else None,
                 negative=negative,handling=handling,fidget=fidget,scheduler=scheduler,actionOwnership=actionOwnership,sourceCopies=0,boundary='Actual SDK lifecycle composition with controlled engine stage/ballistics/pushback/audio/transport; no registry wiring, deployment, gameplay or live performance acceptance')
    (output/'receipt.json').write_text(json.dumps(receipt,indent=2),'utf-8')
    print((tested.stdout+tested.stderr) if tested else compiled.stdout+compiled.stderr)
    raise SystemExit(0 if success else 1)
if __name__=='__main__':main()
