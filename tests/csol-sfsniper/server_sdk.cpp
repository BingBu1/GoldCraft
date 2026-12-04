// SPDX-License-Identifier: GPL-3.0-or-later
#include "../csol-scenario-rules-session/sdk_engine.hpp"
#include "../../native/csol/server/weapons/wpn_sfsniper.cpp"
#include "../../native/csol/server/weapons/wpn_cannon.h"
#include <vector>
namespace sfsniper_fixture {
using sdk_test::Engine;
unsigned checks{},failures{},shots{},animations{},traces{},sounds{},insights{};
struct Message{int id;std::vector<int> bytes,shorts;std::vector<std::string> strings;};
std::vector<Message> messages;bool clearTarget{},removeAtMessage{};
int anim=-1,pitch1{},pitch2{};bool cancelAnimation{},cancelPlayer{},cancelTrace{},deployAccepted=true;
CBasePlayer* owner{};CBaseEntity* target{};int lastMessage{};std::vector<int> bytes,shorts;std::vector<std::string> strings;
void Check(bool v,const char* label){++checks;if(!v){++failures;std::cerr<<"FAIL "<<label<<'\n';}}
BOOL Deploy(IReGameHook_CBasePlayerWeapon_DefaultDeploy*,CBasePlayerWeapon*,char* v,char* p,int a,char* pose,int)
{Check(!std::strcmp(v,sf::ViewModel)&&!std::strcmp(p,sf::PlayerModel)&&a==2&&!std::strcmp(pose,"rifle"),"original deploy identity");return deployAccepted;}
void PlayerAnimation(IReGameHook_CBasePlayer_SetAnimation*,CBasePlayer*,PLAYER_ANIM a)
{Check(a==PLAYER_ATTACK1,"original player fire animation");if(cancelPlayer)owner->m_pActiveItem=nullptr;}
void Run(Engine& e)
{
    e.Prepare("0");g_pGameRules=InstallGameRules();Check(g_pGameRules&&!CSOL_RulesRejected(),"native rules initialized");
    auto* pe=e.Reserve(1,"player");auto* p=GetClassPtr<CCSPlayer>(reinterpret_cast<CBasePlayer*>(&pe->v));owner=p;
    p->pev->flags=FL_CLIENT|FL_ONGROUND;p->pev->health=100;p->pev->deadflag=DEAD_NO;p->m_iNumSpawns=1;
    p->m_iTeam=CT;p->m_iJoiningState=JOINED;p->has_disconnected=false;p->m_bCanShoot=true;
    p->m_iFOV=90;p->pev->fov=90;
    auto* ed=e.Reserve(48,sf::Classname);auto* w=GetClassPtr<CCSPlayerWeapon>(reinterpret_cast<CSfsniper*>(&ed->v));
    w->m_iId=sf::Id;w->m_pPlayer=p;w->pev->owner=pe;w->m_iPrimaryAmmoType=1;
    p->m_pActiveItem=w;p->m_rgpPlayerItems[PRIMARY_WEAPON_SLOT]=w;w->m_iClip=20;p->m_rgAmmo[1]=0;
    g_engfuncs.pfnMessageBegin=[](int,int id,const float*,edict_t*){lastMessage=id;bytes.clear();shorts.clear();strings.clear();};
    g_engfuncs.pfnWriteByte=[](int v){bytes.push_back(v);if(lastMessage==SVC_WEAPONANIM&&bytes.size()==1){anim=v;++animations;}};
    g_engfuncs.pfnWriteShort=[](int v){shorts.push_back(v);};
    g_engfuncs.pfnWriteString=[](const char* v){strings.emplace_back(v);};
    g_engfuncs.pfnMessageEnd=[](){messages.push_back({lastMessage,bytes,shorts,strings});if(lastMessage==SVC_WEAPONANIM&&cancelAnimation)owner->m_pActiveItem=nullptr;
        if(removeAtMessage&&owner->m_pActiveItem)owner->m_pActiveItem->pev->flags|=FL_KILLME;};
    g_engfuncs.pfnCanSkipPlayer=[](const edict_t*){return 0;};
    g_engfuncs.pfnMakeVectors=[](const float*){gpGlobals->v_forward=Vector(1,0,0);gpGlobals->v_right=Vector(0,1,0);gpGlobals->v_up=Vector(0,0,1);};
    g_engfuncs.pfnSetClientMaxspeed=[](edict_t*,float){};
    g_engfuncs.pfnPlaybackEvent=[](int flags,const edict_t*,unsigned short,float,float*,float*,float,float,int a,int b,int empty,int variant)
    {Check(flags==FEV_NOTHOST&&!variant,"original remote event flags/variant");++shots;pitch1=a;pitch2=b;Check(empty==0||empty==1,"wire clip empty flag");};
    g_engfuncs.pfnEmitSound=[](edict_t*,int channel,const char* sound,float volume,float attenuation,int,int pitch)
    {++sounds;if(!std::strcmp(sound,sf::InsightSound)){++insights;Check(channel==CHAN_WEAPON&&volume==1&&attenuation==.8f&&pitch==100,"original insight audio");}if(!std::strcmp(sound,sf::ZoomSound))Check(channel==CHAN_ITEM&&volume==.2f&&attenuation==2.4f&&pitch==100,"original zoom audio");};
    g_engfuncs.pfnTraceLine=[](const float*,const float* end,int,edict_t*,TraceResult* tr){
        ++traces;*tr={};tr->flFraction=target&&!clearTarget?.5f:1.f;tr->pHit=target?target->edict():nullptr;tr->vecEndPos=Vector(end);
        if(cancelTrace)owner->m_pActiveItem=nullptr;};
    g_ReGameHookchains.m_CBasePlayerWeapon_DefaultDeploy.registerHook(Deploy,192);
    g_ReGameHookchains.m_CBasePlayer_SetAnimation.registerHook(PlayerAnimation,192);
    w->Precache();mpMessage=REG_USER_MSG("MPToCL",-1);
    ItemInfo info{};Check(w->GetItemInfo(&info)&&info.iId==181&&info.iMaxClip==20&&info.iMaxAmmo1==20&&
        info.iSlot==0&&info.iPosition==1&&info.iWeight==25&&!std::strcmp(info.pszAmmo1,"railbeam"),"actual original ItemInfo");
    Check(CSOL_RegisterItemInfo(info)&&CSOL_IsSfsniper(*w),"registry and exact type");
    CBasePlayerWeapon foreign;foreign.pev=w->pev;foreign.m_iId=181;Check(!CSOL_IsSfsniper(foreign),"foreign type cannot impersonate railbeam");
    Check(CSOL_Skull3CallWeapon(w)==w,"native helpers retain lifetime guard");
    deployAccepted=false;Check(!w->Deploy()&&!w->DeploymentComplete(),"rejected deployment");
    deployAccepted=true;w->m_flNextPrimaryAttack=.7f;
    Check(w->Deploy()&&w->DeploymentComplete()&&p->m_flNextAttack==sf::DeployTime&&
        w->m_flTimeWeaponIdle==sf::DeployTime&&w->m_flNextPrimaryAttack==.7f&&
        w->m_flNextSecondaryAttack==sf::DeployTime,"accepted original deploy deadlines");
    for(int fov:{90,35,15,20}){p->m_iFOV=fov;p->pev->fov=float(fov);w->SecondaryAttack();
        Check(p->m_iFOV==sf::NextFov(fov)&&p->pev->fov==float(p->m_iFOV)&&w->m_flNextSecondaryAttack==.3f,"actual zoom states and clock");}
    p->m_iFOV=35;p->pev->fov=35;w->m_iClip=3;w->m_flNextPrimaryAttack=0;
    p->pev->punchangle=Vector(1.25f,9,0);w->PrimaryAttack();
    Check(w->m_iClip==2&&shots==1&&anim==1&&p->m_bResumeZoom&&p->m_iLastZoom==35&&p->m_iFOV==90,"scoped fire direct state");
    Check(pitch1==125&&pitch2==125&&p->pev->punchangle.x==-.75f,"original duplicate pitch event and recoil");
    Check(w->m_flNextPrimaryAttack==2.6f&&w->m_flNextSecondaryAttack==2.6f&&w->m_flTimeWeaponIdle==2.6f,"fire uses cycle for all three deadlines");
    Check((p->pev->effects&EF_MUZZLEFLASH)==0,"no invented muzzle flag");
    const auto fired=shots;w->PrimaryAttack();Check(shots==fired&&w->m_iClip==2,"future deadline rejects repeat fire");
    const auto ammo=p->m_rgAmmo[1];w->Reload();Check(!w->m_fInReload&&w->m_iClip==2&&p->m_rgAmmo[1]==ammo,"empty original Reload remains empty");
    w->m_flNextPrimaryAttack=0;w->m_iClip=0;w->m_fFireOnEmpty=TRUE;p->m_iFOV=90;p->pev->fov=90;
    w->PrimaryAttack();Check(w->m_iClip==0&&shots==fired&&w->m_flNextPrimaryAttack==.4f,"empty chamber uses original .4 delay");
    w->m_iClip=4;w->m_flNextPrimaryAttack=0;cancelPlayer=true;w->PrimaryAttack();
    Check(p->m_pActiveItem==nullptr&&w->m_iClip==3&&shots==fired,"player callback cancellation stops before trace/event");
    cancelPlayer=false;p->m_pActiveItem=w;cancelTrace=true;w->m_flNextPrimaryAttack=0;w->PrimaryAttack();
    Check(p->m_pActiveItem==nullptr&&w->m_iClip==2&&shots==fired,"trace callback cancellation prevents stale event/state");
    cancelTrace=false;p->m_pActiveItem=w;cancelAnimation=true;w->m_flNextPrimaryAttack=0;w->m_flTimeWeaponIdle=-3;w->PrimaryAttack();
    Check(p->m_pActiveItem==nullptr&&shots==fired+1&&w->m_flTimeWeaponIdle==-3,"animation callback cancellation preserves later deadlines");
    cancelAnimation=false;p->m_pActiveItem=w;w->m_flTimeWeaponIdle=0;w->WeaponIdle();
    Check(anim==0&&w->m_flTimeWeaponIdle==60,"original idle animation and duration");
    Check(CSOL_ClipAmmo(w)&&!CSOL_ClipAmmo(&foreign),"only actual railbeam uses direct clip supply");
    w->m_iClip=2;p->m_rgAmmo[1]=7;Check(CSOL_GiveClipAmmo(p,w,160)==18&&w->m_iClip==20&&p->m_rgAmmo[1]==7,"direct supply clamps clip and preserves reserve");
    Check(CSOL_GiveClipAmmo(p,w,1)==0&&CSOL_GiveClipAmmo(p,w,-1)==0,"full/negative supply does not add");
    std::array<float,7> melee{};Check(w->DamageWeaponId()==181&&w->MonsterMeleeType()==0&&w->MonsterMeleeParameters(melee)==0&&
        melee==std::array<float,7>{1,1,1,1,1,1,.7f},"original damage identity and melee interface");
    goldcraft::inventory::Snapshot snapshot{};Check(w->SaveInventorySnapshot(snapshot)&&w->RestoreInventorySnapshot(snapshot),"custom rollback state");
    // Exercise the actual ItemPostFrame target trace, not only its pure layout consumer.
    p->m_pActiveItem=w;p->pev->button=0;p->m_bResumeZoom=false;w->m_fInReload=FALSE;
    w->m_flNextPrimaryAttack=w->m_flNextSecondaryAttack=w->m_flTimeWeaponIdle=100;
    p->m_iFOV=35;p->pev->fov=35;
    std::array<float,3> saved{gpGlobals->time,1,1};snapshot.kind=sf::Id;snapshot.bytes=sizeof(saved);
    std::memcpy(snapshot.data.data(),saved.data(),sizeof(saved));Check(w->RestoreInventorySnapshot(snapshot),"seed explicit target fixture state");
    const auto beforeTarget=traces;messages.clear();w->ItemPostFrame();
    Check(traces==beforeTarget&&messages.empty(),"strict target deadline performs no trace at equality");
    auto* enemyEd=e.Reserve(2,"player");auto* enemy=GetClassPtr<CCSPlayer>(reinterpret_cast<CBasePlayer*>(&enemyEd->v));
    enemy->pev->flags=FL_CLIENT;enemy->pev->health=100;enemy->pev->deadflag=DEAD_NO;enemy->m_iTeam=TERRORIST;
    target=enemy;gpGlobals->time+=.01f;w->ItemPostFrame();
    Check(!messages.empty()&&messages.back().id==mpMessage&&messages.back().bytes==std::vector<int>{85,1},"real enemy player enters original target message");
    Check(insights==1,"first target acquires one insight sound");
    const auto sent=messages.size(),sampleTraces=traces;w->ItemPostFrame();
    Check(messages.size()==sent&&traces==sampleTraces&&insights==1,"target sampling is throttled without repeated audio");
    gpGlobals->time+=.2f;w->ItemPostFrame();Check(insights==1,"continuous enemy hint does not replay acquisition");
    clearTarget=true;gpGlobals->time+=.2f;messages.clear();w->ItemPostFrame();
    Check(messages.empty()&&insights==1,"fully clear original trace preserves old hint and sound latch");
    clearTarget=false;enemy->m_iTeam=CT;gpGlobals->time+=.2f;messages.clear();w->ItemPostFrame();
    Check(messages.size()==1&&messages.back().bytes==std::vector<int>{85,0},"teammate is not the separate mode34 enemy exception");
    enemy->m_iTeam=TERRORIST;gpGlobals->time+=.2f;w->ItemPostFrame();Check(insights==2,"losing and reacquiring a target rearms insight");
    auto* propEd=e.Reserve(3,"info_target");auto* prop=GetClassPtr<CCSEntity>(reinterpret_cast<CBaseEntity*>(&propEd->v));
    target=prop;gpGlobals->time+=.2f;messages.clear();w->ItemPostFrame();
    Check(messages.size()==1&&messages.back().bytes==std::vector<int>{85,0},"ordinary nonplayer target cannot light player-only indicator");
    p->m_iFOV=90;p->pev->fov=90;gpGlobals->time+=.2f;const auto unscopedTraces=traces;messages.clear();w->ItemPostFrame();
    Check(traces==unscopedTraces&&messages.empty(),"normal FOV avoids target trace and target messages");
    messages.clear();w->Holster();
    Check(messages.size()==2&&messages[0].id==mpMessage&&messages[0].bytes==std::vector<int>{79}&&
        messages[0].shorts==std::vector<int>{p->entindex(),0}&&messages[0].strings==std::vector<std::string>{sf::IdleSound}&&
        messages[1].shorts==std::vector<int>{p->entindex(),1}&&messages[1].strings==std::vector<std::string>{sf::InsightSound},
        "holster sends original two stop-sound channel payloads");
    messages.clear();removeAtMessage=true;w->Holster();removeAtMessage=false;
    Check(messages.size()==1,"removal in first sound message stops subsequent entity access");w->pev->flags&=~FL_KILLME;
    g_ReGameHookchains.m_CBasePlayerWeapon_DefaultDeploy.unregisterHook(Deploy);
    g_ReGameHookchains.m_CBasePlayer_SetAnimation.unregisterHook(PlayerAnimation);
}
}
int main(){try{auto e=std::make_unique<sdk_test::Engine>();sfsniper_fixture::Run(*e);
    std::cout<<"{\"checks\":"<<sfsniper_fixture::checks<<",\"failures\":"<<sfsniper_fixture::failures<<"}\n";return sfsniper_fixture::failures?1:0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}}
