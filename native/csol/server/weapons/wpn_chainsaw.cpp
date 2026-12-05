// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "ammo_registry.h"
#include "wpn_chainsaw.h"
#include "weapons.h"
#include "weapon_slots.h"
#include "weapon_service.h"
#include "weapon_call_guard.h"
#include "weapon_damage_mode.h"
#include "primary_purchase.h"
#include "../custom/body_stains.h"
#include "../scenario/core/scenario_runtime.h"
#include "../scenario/core/scenario_session.h"
#include "../scenario/core/scenario_player_impulse.h"
#include "../scenario/monsters/scenario_monster_pool.h"
#include "../../weapons/chainsaw.hpp"
#include "../../weapons/balrog_prediction.hpp"
#include "../../../include/goldcraft/inventory_restore.hpp"
#include <bit>
#include <cstdlib>
#include <cstring>
#include <typeinfo>

namespace {
namespace saw=csol::chainsaw;
bool precached{};
int stopMessage{};
int DamageMode()
{
    const auto mode=CSOL_CurrentWeaponDamageMode(CSOL_ZombieMode()?
        CSOLWeaponDamageMode::Zombie:CSOLWeaponDamageMode::Normal);
    return mode==CSOLWeaponDamageMode::Scenario?2:mode==CSOLWeaponDamageMode::Zombie?1:0;
}
Vector Normalized(const Vector& value)
{
    const auto result=saw::Normalize({value.x,value.y,value.z});
    return Vector(result.data());
}
// Retain the pool lease in addition to EHANDLE: a recycled scenario slot can
// preserve the edict serial while becoming an entirely different monster.
struct TargetCall {
    const CSOLWeaponCall& weapon;
    EHANDLE handle;
    CBaseEntity* target;
    CSOLScenarioSdkScope scope;
    std::shared_ptr<CCSOLScenarioSession> session;
    CCSOLScenarioMonster* monster{};
    CCSOLMonsterPool* pool{};
    std::uint64_t generation{},lease{};
    std::size_t slot{};
    TargetCall(const CSOLWeaponCall& w,CBaseEntity* t):weapon(w),handle(t),target(t)
    {
        monster=dynamic_cast<CCSOLScenarioMonster*>(t);
        if(!monster)return;
        const auto runtime=scope.Scenario()?CSOL_ScenarioRuntimeForAccess(scope.EntityAccess().get()):nullptr;
        if(!runtime||!runtime->session)return;
        session=runtime->session;pool=&session->Monsters();
        if(monster->Pool()!=pool){pool=nullptr;return;}
        slot=monster->Slot();generation=pool->Generation();lease=pool->Lease(*monster);
    }
    bool Current()const
    {
        if(!weapon.Current()||handle.Get<CBaseEntity>()!=target||
            (target->pev->flags&FL_KILLME))return false;
        return !monster||(pool&&scope.Current()&&pool->State()==CSOLMonsterPoolState::Ready&&
            pool->Generation()==generation&&pool->At(slot)==monster&&lease&&pool->Lease(*monster)==lease);
    }
};
}

class CChainsaw final:public CBasePlayerWeapon,
    public goldcraft::inventory::RestorableWeapon,
    public CSOLWeaponDamageSource,public CSOLWeaponMonsterKillCallbacks,
    public CSOLWeaponMonsterMelee
{
public:
    int iItemSlot()override{return PRIMARY_WEAPON_SLOT;}
    float GetMaxSpeed()override{return saw::MaxSpeed;}
    BOOL UseDecrement()override{return TRUE;}
    BOOL CanDeploy()override{return CSOL_WeaponsReady()&&CSOL_ChainsawReady();}
    void Precache()override;
    void Spawn()override;
    int GetItemInfo(ItemInfo*)override;
    BOOL Deploy()override;
    void Holster(int skiplocal=0)override;
    void PrimaryAttack()override;
    void SecondaryAttack()override;
    void Reload()override;
    void WeaponIdle()override;
    int Restore(CRestore&)override;
    // MP v138 uses the real weapon ID. The three ret8 callbacks and the
    // independent v230=false are explicit original methods, not ID bypasses.
    int DamageWeaponId()const override{return m_iId;}
    void ActiveMonsterKilled(CCSOLScenarioMonster&,CBaseEntity*)override{}
    void SourceMonsterKilled(CCSOLScenarioMonster&,CBaseEntity*)override{}
    std::uint8_t MonsterMeleeType()override{return 0;}
    std::uint8_t MonsterMeleeParameters(std::array<float,7>& values)override
    {values={1,1,1,1,1,1,.7f};return 0;}
    bool DeploymentComplete()const{return m_deployed;}
    void Pack(weapon_data_t&)const;
    bool SaveInventorySnapshot(goldcraft::inventory::Snapshot&)const noexcept override;
    bool RestoreInventoryBinding(CBasePlayer& p)noexcept override
    {return m_pPlayer==&p&&pev->owner==p.edict();}
    bool RestoreInventorySnapshot(const goldcraft::inventory::Snapshot&)noexcept override;
private:
    bool StopLoops(const CSOLWeaponCall&);
    bool Event(int,int,const CSOLWeaponCall&);
    bool PrimaryTrace(const CSOLWeaponCall&);
    bool RangeAttack(const CSOLWeaponCall&);
    int m_phase{};
    unsigned short m_event{};
    bool m_deployed{};
};
LINK_ENTITY_TO_CLASS(weapon_chainsaw,CChainsaw,CCSPlayerWeapon)

bool CSOL_IsChainsaw(const CBasePlayerWeapon& weapon)
{
    return typeid(weapon)==typeid(CChainsaw)&&weapon.m_iId==saw::Id&&
        FClassnameIs(weapon.pev,saw::Classname);
}
bool CSOL_ChainsawDeploymentComplete(const CBasePlayerWeapon& weapon)
{return CSOL_IsChainsaw(weapon)&&static_cast<const CChainsaw&>(weapon).DeploymentComplete();}
void CChainsaw::Precache()
{
    PRECACHE_MODEL(saw::ViewModel);PRECACHE_MODEL(saw::PlayerModel);PRECACHE_MODEL(saw::WorldModel);
    for(const auto* sound:saw::Sounds)PRECACHE_SOUND(const_cast<char*>(sound));
    PRECACHE_GENERIC(saw::HudList);PRECACHE_GENERIC(saw::HudAtlas);PRECACHE_GENERIC(saw::AmmoAtlas);
    // The original type41 short trace uses the shared material/smoke path.
    // These remain cold resources, never synchronously loaded by an attack.
    constexpr const char* smoke[]{"sprites/pistol_smoke1.spr","sprites/pistol_smoke2.spr",
        "sprites/wall_puff1.spr","sprites/wall_puff2.spr","sprites/wall_puff3.spr","sprites/wall_puff4.spr"};
    for(const auto* path:smoke)PRECACHE_MODEL(const_cast<char*>(path));
    m_event=PRECACHE_EVENT(1,saw::Event);
}
void CChainsaw::Spawn()
{
    if(!CanDeploy()){UTIL_Remove(this);return;}
    Precache();m_iId=saw::Id;SET_MODEL(edict(),saw::WorldModel);
    m_iDefaultAmmo=saw::Clip;FallInit();CBasePlayerWeapon::Spawn();
    m_iShotsFired=m_phase=0;
}
int CChainsaw::GetItemInfo(ItemInfo* info)
{
    info->pszName=saw::Classname;info->pszAmmo1=saw::Ammo;info->iMaxAmmo1=saw::Reserve;
    info->pszAmmo2=nullptr;info->iMaxAmmo2=-1;info->iMaxClip=saw::Clip;
    info->iSlot=0;info->iPosition=1;info->iId=m_iId=saw::Id;
    info->iWeight=saw::Weight;info->iFlags=0;return 1;
}
BOOL CChainsaw::Deploy()
{
    const CSOLWeaponCall call(*this);
    if(!call.Current())return FALSE;
    m_deployed=false;m_iShotsFired=m_phase=0;
    // The original does not clear delayFire here.
    if(!DefaultDeploy(const_cast<char*>(saw::ViewModel),const_cast<char*>(saw::PlayerModel),
        m_iClip>0?1:2,const_cast<char*>("chainsaw"),UseDecrement())||!call.Current())return FALSE;
    m_pPlayer->m_flNextAttack=UTIL_WeaponTimeBase()+saw::DeployTime;
    m_flTimeWeaponIdle=UTIL_WeaponTimeBase()+saw::DeployIdle;
    m_deployed=true;return TRUE;
}
bool CChainsaw::StopLoops(const CSOLWeaponCall& call)
{
    if(!call.Current(false)||!stopMessage)return false;
    MESSAGE_BEGIN(MSG_ONE,stopMessage,nullptr,m_pPlayer->pev);
        WRITE_BYTE(saw::StopVersion);
    MESSAGE_END();
    return call.Current(false);
}
void CChainsaw::Holster(int skiplocal)
{
    const CSOLWeaponCall call(*this);
    if(!StopLoops(call))return;
    m_deployed=false;CBasePlayerWeapon::Holster(skiplocal);
}
bool CChainsaw::Event(int first,int second,const CSOLWeaponCall& call)
{
    if(!call.Current())return false;
    float zero[3]{};
    PLAYBACK_EVENT_FULL(FEV_NOTHOST,m_pPlayer->edict(),m_event,0,zero,zero,0,0,
        int(m_pPlayer->pev->punchangle.x*100),int(m_pPlayer->pev->punchangle.y*100),first,second);
    return call.Current();
}
bool CChainsaw::PrimaryTrace(const CSOLWeaponCall& call)
{
    UTIL_MakeVectors(m_pPlayer->pev->v_angle);
    if(!call.Current())return false;
    const Vector source=m_pPlayer->GetGunPosition();
    if(!call.Current())return false;
    const Vector forward=gpGlobals->v_forward,end=source+forward*saw::PrimaryRange;
    TraceResult hit{};
    UTIL_TraceLine(source,end,dont_ignore_monsters,m_pPlayer->edict(),&hit);
    if(!call.Current())return false;
    if(hit.flFraction>=1.f) {
        UTIL_TraceHull(source,end,dont_ignore_monsters,head_hull,m_pPlayer->edict(),&hit);
        if(!call.Current())return false;
        if(hit.flFraction>=1.f)return true;
        auto* target=CBaseEntity::Instance(hit.pHit);
        const EHANDLE handle(target);
        const bool bsp=!target||target->IsBSPModel();
        if(!call.Current()||(target&&handle.Get<CBaseEntity>()!=target))return false;
        if(bsp) {
            FindHullIntersection(source,hit,Vector(-16,-16,-18),Vector(16,16,32),m_pPlayer->edict());
            if(!call.Current())return false;
        }
    }
    auto* target=CBaseEntity::Instance(hit.pHit);
    if(!target)return true;
    const TargetCall contact(call,target);
    if(!contact.Current())return call.Current();
    ClearMultiDamage();
    CSOLBodyStainShot stain(m_pPlayer,source,this);
    stain.TraceAttack(target,m_pPlayer->pev,saw::PrimaryDamage[DamageMode()],forward,&hit,DMG_BULLET|DMG_NEVERGIB);
    if(!call.Current())return false;
    if(contact.Current())ApplyMultiDamage(m_pPlayer->pev,m_pPlayer->pev);
    if(!call.Current())return false;
    // The sound belongs to the attacker and remains valid if damage retired
    // the target. Never dereference that old target after ApplyMultiDamage.
    EMIT_SOUND_DYN(m_pPlayer->edict(),CHAN_WEAPON,saw::Sounds[11],1,.8f,0,100);
    return call.Current();
}
bool CChainsaw::RangeAttack(const CSOLWeaponCall& call)
{
    UTIL_MakeVectors(m_pPlayer->pev->v_angle);
    if(!call.Current())return false;
    const auto horizontal=saw::Normalize({gpGlobals->v_forward.x,gpGlobals->v_forward.y,0});
    const Vector source=m_pPlayer->GetGunPosition();
    if(!call.Current())return false;
    const float halfDegrees=saw::SwingAngle*.5f;
    const float turns=halfDegrees*std::bit_cast<float>(0x3bb60b61u);
    const float cosine=float(std::cos(double(turns)*std::bit_cast<double>(0x400921fb54442d18ULL)));
    const int mode=DamageMode();
    CSOLBodyStainShot stain(m_pPlayer,source,this);
    edict_t* cursor=nullptr;
    // Keep the native edict cursor across contacts, not a dereferenced C++
    // object that a callback may destroy or a pooled death may replace.
    while(true) {
        cursor=FIND_ENTITY_IN_SPHERE(cursor,source,saw::SwingRange);
        if(!call.Current())return false;
        if(FNullEnt(cursor))break;
        auto* target=CBaseEntity::Instance(cursor);
        if(!target||target==m_pPlayer||(target->pev->flags&(FL_DORMANT|FL_KILLME))||
            target->pev->takedamage==DAMAGE_NO)continue;
        const TargetCall contact(call,target);
        if(!contact.Current())continue;
        const bool player=target->IsPlayer()!=FALSE;
        if(!contact.Current())continue;
        Vector body;
        if(player) {
            const Vector center=target->Center();
            if(!contact.Current())continue;
            const float height=RANDOM_FLOAT(.5f,1.1f);
            if(!contact.Current())continue;
            body=center+target->pev->view_ofs*height;
        } else body=target->BodyTarget(source);
        if(!contact.Current())continue;
        const auto direction2=saw::Normalize({body.x-source.x,body.y-source.y,0});
        if(horizontal[0]*direction2[0]+horizontal[1]*direction2[1]<cosine)continue;
        TraceResult hit{};
        UTIL_TraceLine(source,body,dont_ignore_monsters,m_pPlayer->edict(),&hit);
        if(!contact.Current())continue;
        if(hit.flFraction!=1.f&&hit.pHit!=cursor)continue;
        if(hit.flFraction==1.f){hit.pHit=cursor;hit.vecEndPos=body;hit.iHitgroup=HITGROUP_GENERIC;}
        const int classification=target->Classify();
        if(!contact.Current())continue;
        if(classification!=0&&classification!=1&&classification!=16&&classification!=43) {
            EMIT_SOUND_DYN(m_pPlayer->edict(),CHAN_WEAPON,saw::Sounds[m_iClip>0?12:13],1,.8f,0,100);
            if(!contact.Current())continue;
        }
        ClearMultiDamage();
        const Vector direction=Normalized(hit.vecEndPos-source);
        stain.TraceAttack(target,m_pPlayer->pev,saw::SwingDamage[mode],direction,&hit,DMG_BULLET|DMG_NEVERGIB);
        if(!call.Current())return false;
        if(!contact.Current())continue;
        ApplyMultiDamage(m_pPlayer->pev,m_pPlayer->pev);
        if(!call.Current())return false;
        if(!contact.Current()||!saw::ControlClass(classification))continue;
        // MP1102639A: damage precedes team/skill immunity. Scenario monsters
        // have no player resistance consumer in MP11409970.
        const auto* targetPlayer=dynamic_cast<CBasePlayer*>(target);
        const int team=targetPlayer?int(targetPlayer->m_iTeam):target->pev->team;
        const auto* monster=contact.monster;
        if(classification==17&&(!monster||!monster->Type()))continue;
        if(mode!=2||!saw::ScenarioControl(classification,
            monster&&monster->Type()?monster->Type()->skill:0,team==int(m_pPlayer->m_iTeam)))continue;
        const Vector offset=Normalized(target->pev->origin-m_pPlayer->pev->origin);
        const Vector requested=target->pev->velocity+Vector(offset.x*500.f,offset.y*500.f,180.f);
        if(targetPlayer) {
            CSOLScenarioSdkScope sdk;
            const auto runtime=sdk.Scenario()?CSOL_ScenarioRuntimeForAccess(sdk.EntityAccess().get()):nullptr;
            if(!runtime||!runtime->session||!contact.Current())return false;
            bool applied{};csol::scenario::ConfigError error;
            if(!CSOL_ApplyZombieBombPlayerImpulse(runtime->session,contact.handle,requested,true,applied,error))return false;
        } else target->pev->velocity=requested;
    }
    return call.Current(); // v358 is a real empty return: no invented miss sound.
}
void CChainsaw::PrimaryAttack()
{
    const CSOLWeaponCall call(*this);
    if(!call.Current())return;
    if(m_iClip<=0) {
        if(m_phase==1) {
            SendWeaponAnim(5,UseDecrement());if(!call.Current())return;
            m_flNextPrimaryAttack=m_flTimeWeaponIdle=UTIL_WeaponTimeBase()+1.5f;m_phase=0;
        }
        // MP11329B80 returns before dispatch in scenario mode 15. Normal
        // rules forward original event 2 to the host Bot manager, not audio.
        if(DamageMode()!=2&&TheBots)TheBots->OnEvent(EVENT_WEAPON_FIRED_ON_EMPTY,m_pPlayer);
        return;
    }
    if(m_phase!=1) {
        SendWeaponAnim(3,UseDecrement());if(!call.Current())return;
        m_flTimeWeaponIdle=UTIL_WeaponTimeBase()+.5f;m_phase=1;
        m_flNextPrimaryAttack=UTIL_WeaponTimeBase()+.5f;
        Event(0,0,call);return;
    }
    m_iShotsFired=std::bit_cast<std::int32_t>(std::bit_cast<std::uint32_t>(m_iShotsFired)+1u);
    m_bDelayFire=true;--m_iClip;
    m_pPlayer->SetAnimation(PLAYER_ATTACK1);if(!call.Current()||!PrimaryTrace(call))return;
    SendWeaponAnim(4,UseDecrement());if(!call.Current())return;
    m_flTimeWeaponIdle=0;
    m_flNextPrimaryAttack=m_flNextSecondaryAttack=UTIL_WeaponTimeBase()+saw::CycleTime;
    if(!Event(0,1,call))return;
    const auto& kick=saw::RecoilParameters((m_pPlayer->pev->flags&FL_ONGROUND)!=0,
        m_pPlayer->pev->velocity.Length2D()>0,(m_pPlayer->pev->flags&FL_DUCKING)!=0);
    std::int32_t shots=m_iShotsFired;
    const auto punch=saw::Recoil({m_pPlayer->pev->punchangle.x,m_pPlayer->pev->punchangle.y},shots,kick,[]{return std::rand();});
    m_iShotsFired=shots;m_pPlayer->pev->punchangle.x=punch[0];m_pPlayer->pev->punchangle.y=punch[1];
}
void CChainsaw::SecondaryAttack()
{
    const CSOLWeaponCall call(*this);
    if(!StopLoops(call)||!call.Current())return;
    m_phase=2;m_pPlayer->SetAnimation(PLAYER_ATTACK2);if(!call.Current())return;
    const int bit=UTIL_SharedRandomLong(m_pPlayer->random_seed,0,1);
    if(!call.Current())return;
    SendWeaponAnim((m_iClip>0?8:10)-(bit!=0),UseDecrement());if(!call.Current())return;
    m_flTimeWeaponIdle=UTIL_WeaponTimeBase()+1.5f;
    m_flNextPrimaryAttack=m_flNextSecondaryAttack=UTIL_WeaponTimeBase()+saw::SwingDelay;
    if(RangeAttack(call))Event(1,0,call);
}
void CChainsaw::Reload()
{
    const CSOLWeaponCall call(*this);
    if(!call.Current()||m_iPrimaryAmmoType<0||CSOL_AmmoCount(*m_pPlayer, m_iPrimaryAmmoType)<=0)return;
    if(!DefaultReload(saw::Clip,6,saw::ReloadTime)||!call.Current())return;
    m_pPlayer->SetAnimation(PLAYER_RELOAD);if(!call.Current())return;
    m_bDelayFire=false;m_iShotsFired=m_phase=0;
    m_flTimeWeaponIdle=UTIL_WeaponTimeBase()+saw::ReloadTime;
}
void CChainsaw::WeaponIdle()
{
    const CSOLWeaponCall call(*this);
    if(!call.Current())return;
    ResetEmptySound();m_pPlayer->GetAutoaimVector(AUTOAIM_10DEGREES);
    if(!call.Current()||m_flTimeWeaponIdle>UTIL_WeaponTimeBase())return;
    if(m_phase==1) {
        if(!StopLoops(call))return;
        SendWeaponAnim(5,UseDecrement());if(!call.Current())return;
        m_flNextPrimaryAttack=m_flTimeWeaponIdle=UTIL_WeaponTimeBase()+1.5f;
    } else if(m_iClip<=0) {
        if(!StopLoops(call))return;
        SendWeaponAnim(11,UseDecrement());if(!call.Current())return;
        m_flTimeWeaponIdle=UTIL_WeaponTimeBase()+1.7f;
    } else {
        SendWeaponAnim(0,UseDecrement());if(!call.Current())return;
        m_flTimeWeaponIdle=UTIL_WeaponTimeBase()+5.f;
    }
    m_phase=0;
}
int CChainsaw::Restore(CRestore& restore)
{
    if(!CBasePlayerWeapon::Restore(restore))return 0;
    Precache();m_deployed=false;return 1;
}
void CChainsaw::Pack(weapon_data_t& data)const
{
    const auto count=csol::balrog::PackCount(m_iShotsFired);
    data.fuser2=count.low;data.fuser3=count.high;
    data.m_iWeaponState=m_phase|(m_bDelayFire?4:0);
    const auto clock=csol::balrog::PackAccuracy(m_flDecreaseShotsFired-gpGlobals->time);
    data.m_flPumpTime=clock.low;data.m_fNextAimBonus=clock.high;
    data.iuser1=saw::PredictionTag;data.m_fInZoom=0;
}
void CSOL_PackChainsawWeapon(const CBasePlayerWeapon* weapon,weapon_data_t* data)
{if(weapon&&data&&CSOL_IsChainsaw(*weapon))static_cast<const CChainsaw*>(weapon)->Pack(*data);}
bool CChainsaw::SaveInventorySnapshot(goldcraft::inventory::Snapshot& out)const noexcept
{
    const std::array<int,2> state{m_phase,m_deployed};
    out.kind=saw::Id;out.bytes=sizeof(state);std::memcpy(out.data.data(),state.data(),sizeof(state));return true;
}
bool CChainsaw::RestoreInventorySnapshot(const goldcraft::inventory::Snapshot& in)noexcept
{
    std::array<int,2> state;
    if(in.kind!=saw::Id||in.bytes!=sizeof(state))return false;
    std::memcpy(state.data(),in.data.data(),sizeof(state));m_phase=state[0];m_deployed=state[1]!=0;return true;
}
void CSOL_PrecacheChainsaw()
{
    precached=false;
    if(!stopMessage)stopMessage=REG_USER_MSG(saw::StopMessage,1);
    if(!stopMessage)return;
    UTIL_PrecacheOtherWeapon(saw::Classname);
    const auto* info=CSOL_ItemInfo(saw::Id);
    precached=info&&info->pszName&&!Q_strcmp(info->pszName,saw::Classname);
}
bool CSOL_ChainsawReady(){return precached;}
CSOLGunPurchaseAdapter CSOL_ChainsawPurchaseAdapter()
{
    return {saw::Id,PRIMARY_WEAPON_SLOT,saw::Classname,
        [](CBasePlayer&,int)noexcept{return CSOL_ChainsawReady();},
        [](const CBasePlayerWeapon& w,int)noexcept{return CSOL_IsChainsaw(w);},
        [](const CBasePlayerWeapon& w,int)noexcept{return CSOL_ChainsawDeploymentComplete(w);}};
}
bool CSOL_DeliverChainsaw(CBasePlayer& player)
{
    return CSOL_DeliverAdaptedGun(player, CSOL_ChainsawPurchaseAdapter());
}
