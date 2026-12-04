// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "wpn_sfsniper.h"
#include "weapons.h"
#include "weapon_slots.h"
#include "weapon_service.h"
#include "weapon_call_guard.h"
#include "weapon_damage_mode.h"
#include "primary_purchase.h"
#include "skull3_ballistics.h"
#include "../../weapons/sfsniper.hpp"
#include "../../weapons/sfsniper_scope.hpp"
#include "../../../include/goldcraft/inventory_restore.hpp"
#include <cstring>
#include <typeinfo>

namespace {
namespace sf=csol::sfsniper;
bool precached{};
int mpMessage{};
int Damage()
{
    const auto mode=CSOL_CurrentWeaponDamageMode(CSOL_ZombieMode()?
        CSOLWeaponDamageMode::Zombie:CSOLWeaponDamageMode::Normal);
    return int(mode==CSOLWeaponDamageMode::Scenario?sf::Defaults.damageScenario:
        mode==CSOLWeaponDamageMode::Zombie?sf::Defaults.damageZombie:sf::Defaults.damage);
}
}
class CSfsniper final:public CBasePlayerWeapon,
    public goldcraft::inventory::RestorableWeapon,public CSOLWeaponDamageSource,
    public CSOLWeaponMonsterKillCallbacks,public CSOLWeaponMonsterMelee
{
public:
    int iItemSlot()override{return PRIMARY_WEAPON_SLOT;}
    float GetMaxSpeed()override{return sf::MaxSpeed;}
    BOOL UseDecrement()override{return TRUE;}
    BOOL CanDeploy()override{return CSOL_WeaponsReady()&&CSOL_SfsniperReady();}
    void Spawn()override;
    void Precache()override;
    int GetItemInfo(ItemInfo*)override;
    BOOL Deploy()override;
    void Holster(int=0)override;
    void PrimaryAttack()override;
    void SecondaryAttack()override;
    void Reload()override{} // MP10611B70 is an empty leaf; supply goes to clip.
    void WeaponIdle()override;
    void ItemPostFrame()override;
    int DamageWeaponId()const override{return m_iId;}
    void ActiveMonsterKilled(CCSOLScenarioMonster&,CBaseEntity*)override{}
    void SourceMonsterKilled(CCSOLScenarioMonster&,CBaseEntity*)override{}
    std::uint8_t MonsterMeleeType()override{return 0;}
    std::uint8_t MonsterMeleeParameters(std::array<float,7>& p)override
    {p={1,1,1,1,1,1,.7f};return 0;}
    bool DeploymentComplete()const{return m_deployed;}
    bool SaveInventorySnapshot(goldcraft::inventory::Snapshot&)const noexcept override;
    bool RestoreInventoryBinding(CBasePlayer& p)noexcept override
    {return m_pPlayer==&p&&pev->owner==p.edict();}
    bool RestoreInventorySnapshot(const goldcraft::inventory::Snapshot&)noexcept override;
private:
    bool StopSounds(const CSOLWeaponCall&);
    bool TargetHint(const CSOLWeaponCall&);
    unsigned short m_event{};
    bool m_deployed{},m_allowInsight{};
    float m_nextTarget{};
};
LINK_ENTITY_TO_CLASS(weapon_sfsniper,CSfsniper,CCSPlayerWeapon)
bool CSOL_IsSfsniper(const CBasePlayerWeapon& w)
{return typeid(w)==typeid(CSfsniper)&&w.m_iId==sf::Id&&FClassnameIs(w.pev,sf::Classname);}
bool CSOL_SfsniperDeploymentComplete(const CBasePlayerWeapon& w)
{return CSOL_IsSfsniper(w)&&static_cast<const CSfsniper&>(w).DeploymentComplete();}
void CSfsniper::Precache()
{
    PRECACHE_MODEL(sf::ViewModel);PRECACHE_MODEL(sf::PlayerModel);PRECACHE_MODEL(sf::WorldModel);
    PRECACHE_SOUND(sf::FireSound);PRECACHE_SOUND(sf::InsightSound);PRECACHE_SOUND(sf::ZoomSound);
    PRECACHE_GENERIC("sprites/weapon_sfsniper.txt");PRECACHE_GENERIC("sprites/640hud81.spr");
    PRECACHE_GENERIC("sprites/csol/640hud2.spr");PRECACHE_MODEL("sprites/laserbeam.spr");
    PRECACHE_GENERIC(sf::scope::Arc);PRECACHE_GENERIC(sf::scope::Target);
    PRECACHE_GENERIC("sprites/sfscope.bik");PRECACHE_GENERIC(sf::scope::Atlas);
    m_event=PRECACHE_EVENT(1,sf::Event);
}
void CSfsniper::Spawn()
{
    if(!CanDeploy()){UTIL_Remove(this);return;}
    Precache();m_iId=sf::Id;SET_MODEL(edict(),sf::WorldModel);
    m_iDefaultAmmo=sf::Clip;FallInit();CBasePlayerWeapon::Spawn();
    // MP1119B0A6 ->10F5D4A0: initialize only at Spawn, not Deploy.
    m_allowInsight=true;
}
int CSfsniper::GetItemInfo(ItemInfo* p)
{
    p->pszName=sf::Classname;p->pszAmmo1=sf::Ammo;p->iMaxAmmo1=sf::Reserve;
    p->pszAmmo2=nullptr;p->iMaxAmmo2=-1;p->iMaxClip=sf::Clip;p->iSlot=0;p->iPosition=1;
    p->iId=m_iId=sf::Id;p->iFlags=0;p->iWeight=sf::Weight;return 1;
}
BOOL CSfsniper::Deploy()
{
    const CSOLWeaponCall call(*this);if(!call.Current())return FALSE;
    m_deployed=false;m_flAccuracy=0;m_iShotsFired=0;m_bDelayFire=false;
    m_pPlayer->ResetMaxSpeed();if(!call.Current())return FALSE;
    m_nextTarget=gpGlobals->time+sf::TargetInterval;
    const float primary=m_flNextPrimaryAttack;
    if(!DefaultDeploy(const_cast<char*>(sf::ViewModel),const_cast<char*>(sf::PlayerModel),
        sf::DrawAnimation,const_cast<char*>("rifle"),UseDecrement())||!call.Current())return FALSE;
    // MP1153D618/636 consume the two original 1.3666667 deploy arguments.
    m_pPlayer->m_flNextAttack=m_flTimeWeaponIdle=UTIL_WeaponTimeBase()+sf::DeployTime;
    // MP1119AB43 only extends primary when its old deadline expired.
    if(UTIL_WeaponTimeBase()>primary)
        m_pPlayer->m_flNextAttack=m_flNextPrimaryAttack=UTIL_WeaponTimeBase()+sf::DeployTime;
    else m_flNextPrimaryAttack=primary;
    m_flNextSecondaryAttack=UTIL_WeaponTimeBase()+sf::DeployTime;
    m_deployed=true;return TRUE;
}
bool CSfsniper::StopSounds(const CSOLWeaponCall& call)
{
    if(!call.Current(false)||!mpMessage)return false;
    for(int channel=0;channel!=2;++channel) {
        MESSAGE_BEGIN(MSG_ONE,mpMessage,nullptr,m_pPlayer->pev);
            WRITE_BYTE(79);WRITE_SHORT(m_pPlayer->entindex());WRITE_SHORT(channel);
            WRITE_STRING(channel?sf::InsightSound:sf::IdleSound);
        MESSAGE_END();
        if(!call.Current(false))return false;
    }
    return true;
}
void CSfsniper::Holster(int skiplocal)
{
    const CSOLWeaponCall call(*this);if(!call.Current(false))return;
    m_deployed=false;CBasePlayerWeapon::Holster(skiplocal);
    if(call.Current(false))StopSounds(call); // Original base holster precedes stop.
}
void CSfsniper::PrimaryAttack()
{
    const CSOLWeaponCall call(*this);
    if(!call.Current()||!sf::AttackDue(m_flNextPrimaryAttack,UTIL_WeaponTimeBase()))return;
    const bool scoped=m_pPlayer->pev->fov!=90.f;
    const float speed=sf::HorizontalSpeed(m_pPlayer->pev->velocity.x,m_pPlayer->pev->velocity.y);
    const float spread=sf::ShotSpread(sf::Spread((m_pPlayer->pev->flags&FL_ONGROUND)!=0,
        speed,(m_pPlayer->pev->flags&FL_DUCKING)!=0),scoped);
    if(scoped) {
        m_pPlayer->m_bResumeZoom=true;m_pPlayer->m_iLastZoom=m_pPlayer->m_iFOV;
        m_pPlayer->m_iFOV=90;m_pPlayer->pev->fov=90;
    }
    if(m_iClip<=0) {
        if(m_fFireOnEmpty){PlayEmptySound();if(!call.Current())return;
            m_flNextPrimaryAttack=float(double(UTIL_WeaponTimeBase())+.4);}
        if(CSOL_CurrentWeaponDamageMode(CSOLWeaponDamageMode::Normal)!=CSOLWeaponDamageMode::Scenario&&TheBots)
            TheBots->OnEvent(EVENT_WEAPON_FIRED_ON_EMPTY,m_pPlayer);
        return;
    }
    --m_iClip;m_pPlayer->SetAnimation(PLAYER_ATTACK1);if(!call.Current())return;
    UTIL_MakeVectors(m_pPlayer->pev->v_angle+m_pPlayer->pev->punchangle);if(!call.Current())return;
    m_pPlayer->m_iWeaponVolume=2048;m_pPlayer->m_iWeaponFlash=256;
    const Vector source=m_pPlayer->GetGunPosition();if(!call.Current())return;
    const Vector shot=CSOL_FireRailBeam(*m_pPlayer,source,gpGlobals->v_forward,spread,
        sf::Distance,int(sf::Defaults.penetration),Damage(),sf::Defaults.rangeMod,m_pPlayer->random_seed);
    if(!call.Current())return;
    float zero[3]{};const int pitch=int(m_pPlayer->pev->punchangle.x*100);
    PLAYBACK_EVENT_FULL(FEV_NOTHOST,m_pPlayer->edict(),m_event,0,zero,zero,
        shot.x,shot.y,pitch,pitch,m_iClip==0,FALSE);
    if(!call.Current())return;
    SendWeaponAnim(sf::FireAnimation,UseDecrement());if(!call.Current())return;
    m_flTimeWeaponIdle=m_flNextPrimaryAttack=m_flNextSecondaryAttack=UTIL_WeaponTimeBase()+sf::Defaults.cycleTime;
    m_pPlayer->pev->punchangle.x-=sf::Defaults.kickBack;
}
void CSfsniper::SecondaryAttack()
{
    const CSOLWeaponCall call(*this);if(!call.Current())return;
    m_pPlayer->m_iFOV=sf::NextFov(m_pPlayer->m_iFOV);
    m_pPlayer->pev->fov=float(m_pPlayer->m_iFOV);
    if(TheBots)TheBots->OnEvent(EVENT_WEAPON_ZOOMED,m_pPlayer);
    if(!call.Current())return;
    m_pPlayer->ResetMaxSpeed();if(!call.Current())return;
    EMIT_SOUND_DYN(m_pPlayer->edict(),CHAN_ITEM,sf::ZoomSound,.2f,2.4f,0,100);
    if(call.Current())m_flNextSecondaryAttack=float(double(UTIL_WeaponTimeBase())+.3);
}
void CSfsniper::WeaponIdle()
{
    const CSOLWeaponCall call(*this);if(!call.Current())return;
    ResetEmptySound();m_pPlayer->GetAutoaimVector(AUTOAIM_10DEGREES);
    if(!call.Current()||m_flTimeWeaponIdle>UTIL_WeaponTimeBase())return;
    m_flTimeWeaponIdle=UTIL_WeaponTimeBase()+sf::IdleTime;
    SendWeaponAnim(sf::IdleAnimation,UseDecrement());
}
bool CSfsniper::TargetHint(const CSOLWeaponCall& call)
{
    if(m_pPlayer->pev->fov==90.f||!(gpGlobals->time>m_nextTarget))return true;
    m_nextTarget=gpGlobals->time+sf::TargetInterval;
    const Vector forward=gpGlobals->v_forward,source=m_pPlayer->GetGunPosition();
    if(!call.Current())return false;
    TraceResult trace{};UTIL_TraceLine(source,source+forward*sf::Distance,dont_ignore_monsters,m_pPlayer->edict(),&trace);
    if(!call.Current())return false;
    // MP1119A375 preserves the previous indicator for a fully clear trace.
    if(trace.flFraction==1.f||!trace.pHit)return true;
    auto* target=CBaseEntity::Instance(trace.pHit);if(!target)return true;
    const EHANDLE handle(target);const bool player=target->IsPlayer()!=FALSE;
    if(!call.Current()||handle.Get<CBaseEntity>()!=target)return false;
    const auto* other=player?dynamic_cast<CBasePlayer*>(target):nullptr;
    // Current scenario rules are not CSO's separately gated same-team mode34.
    const bool enemy=other&&other->m_iTeam!=m_pPlayer->m_iTeam;
    MESSAGE_BEGIN(MSG_ONE,mpMessage,nullptr,m_pPlayer->pev);WRITE_BYTE(85);WRITE_BYTE(enemy);MESSAGE_END();
    if(!call.Current())return false;
    if(enemy&&m_allowInsight) {
        EMIT_SOUND_DYN(m_pPlayer->edict(),CHAN_WEAPON,sf::InsightSound,1,.8f,0,100);
        if(!call.Current())return false;
        m_allowInsight=false;
    } else if(!enemy)m_allowInsight=true;
    return true;
}
void CSfsniper::ItemPostFrame()
{
    const CSOLWeaponCall call(*this);if(!call.Current()||!TargetHint(call))return;
    CBasePlayerWeapon::ItemPostFrame();
}
bool CSfsniper::SaveInventorySnapshot(goldcraft::inventory::Snapshot& out)const noexcept
{
    const std::array<float,3> state{m_nextTarget,float(m_allowInsight),float(m_deployed)};
    out.kind=sf::Id;out.bytes=sizeof(state);std::memcpy(out.data.data(),state.data(),sizeof(state));return true;
}
bool CSfsniper::RestoreInventorySnapshot(const goldcraft::inventory::Snapshot& in)noexcept
{
    std::array<float,3> state;if(in.kind!=sf::Id||in.bytes!=sizeof(state))return false;
    std::memcpy(state.data(),in.data.data(),sizeof(state));m_nextTarget=state[0];m_allowInsight=state[1]!=0;m_deployed=state[2]!=0;return true;
}
void CSOL_PackSfsniperWeapon(const CBasePlayerWeapon* w,weapon_data_t* d)
{
    if(!w||!d||!CSOL_IsSfsniper(*w)||!w->m_pPlayer)return;
    d->iuser1=sf::Id;d->m_fInZoom=w->m_pPlayer->m_bResumeZoom;
    d->m_iWeaponState=w->m_pPlayer->m_iLastZoom;
}
void CSOL_PrecacheSfsniper()
{
    precached=false;if(!mpMessage)mpMessage=REG_USER_MSG("MPToCL",-1);if(!mpMessage)return;
    UTIL_PrecacheOtherWeapon(sf::Classname);const auto* info=CSOL_ItemInfo(sf::Id);
    precached=info&&info->pszName&&!Q_strcmp(info->pszName,sf::Classname);
}
bool CSOL_SfsniperReady(){return precached;}
CSOLGunPurchaseAdapter CSOL_SfsniperPurchaseAdapter()
{return {sf::Id,PRIMARY_WEAPON_SLOT,sf::Classname,
    [](CBasePlayer&,int)noexcept{return CSOL_SfsniperReady();},
    [](const CBasePlayerWeapon& w,int)noexcept{return CSOL_IsSfsniper(w);},
    [](const CBasePlayerWeapon& w,int)noexcept{return CSOL_SfsniperDeploymentComplete(w);}};}
bool CSOL_DeliverSfsniper(CBasePlayer& p){return CSOL_DeliverAdaptedGun(p,CSOL_SfsniperPurchaseAdapter());}
