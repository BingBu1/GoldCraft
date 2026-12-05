// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "ammo_registry.h"
#include "wpn_balrog1.h"
#include "weapons.h"
#include "weapon_slots.h"
#include "weapon_service.h"
#include "weapon_damage_mode.h"
#include "weapon_call_guard.h"
#include "balrog_ballistics.h"
#include "balrog_source_state.h"
#include "primary_purchase.h"
#include "../../weapons/balrog1_state.hpp"
#include "../../weapons/balrog1_clock.hpp"
#include "../scenario/core/scenario_runtime.h"
#include "../scenario/core/scenario_session.h"
#include "../scenario/core/scenario_messages.h"
#include "../scenario/monsters/scenario_monster_pool.h"
#include <cmath>
#include "../scenario/monsters/scenario_monster_effects.h"
#include "../../../include/goldcraft/inventory_restore.hpp"
#include <cstring>
#include <numbers>
#include <typeinfo>

namespace {
namespace bg=csol::balrog;namespace gun=bg::gun1;
bool precached{};std::uint32_t attachmentTag{};
int ModeIndex()
{
    const auto mode=CSOL_CurrentWeaponDamageMode(CSOL_ZombieMode()?CSOLWeaponDamageMode::Zombie:CSOLWeaponDamageMode::Normal);
    return mode==CSOLWeaponDamageMode::Scenario?2:mode==CSOLWeaponDamageMode::Zombie?1:0;
}
Vector RotateLocal(const Vector& position,const Vector& origin,float yaw)
{
    const Vector value=position-origin;
    const float radians=static_cast<float>(static_cast<double>(-yaw/180.f)*std::numbers::pi);
    const float cosine=static_cast<float>(std::cos(static_cast<double>(radians)));
    const float sine=static_cast<float>(std::sin(static_cast<double>(radians)));
    return {cosine*value.x-sine*value.y,cosine*value.y+sine*value.x,value.z};
}
}
class CBalrog1 final:public CBasePlayerWeapon,public goldcraft::inventory::RestorableWeapon
{
public:
    int iItemSlot() override{return PISTOL_SLOT;}
    BOOL IsPistol() override{return TRUE;}
    BOOL UseDecrement() override{return TRUE;}
    BOOL CanDeploy() override{return CSOL_WeaponsReady()&&CSOL_Balrog1Ready();}
    float GetMaxSpeed() override{return gun::MaxSpeed;}
    void Spawn() override;void Precache() override;int GetItemInfo(ItemInfo*) override;
    BOOL Deploy() override;void PrimaryAttack() override;void SecondaryAttack() override;
    void Reload() override;void WeaponIdle() override;
    void Holster(int skiplocal=0) override{m_deployed=false;CBasePlayerWeapon::Holster(skiplocal);}
    int Restore(CRestore& restore) override{if(!CBasePlayerWeapon::Restore(restore))return 0;Precache();m_deployed=false;return 1;}
    bool DeploymentComplete()const{return m_deployed;}
    void Pack(weapon_data_t&)const;
    bool SaveInventorySnapshot(goldcraft::inventory::Snapshot&)const noexcept override;
    bool RestoreInventoryBinding(CBasePlayer& player)noexcept override{return m_pPlayer==&player&&pev->owner==player.edict();}
    bool RestoreInventorySnapshot(const goldcraft::inventory::Snapshot&)noexcept override;
private:
    void BcsImpact(const Vector&,const Vector&,const CSOLWeaponCall&);
    bool m_deployed{};unsigned short m_event{};
};
LINK_ENTITY_TO_CLASS(weapon_balrog1,CBalrog1,CCSPlayerWeapon)
LINK_ENTITY_TO_CLASS(weapon_balrog1b,CBalrog1,CCSPlayerWeapon)
namespace {
const gun::Identity* IdentityFor(const CBasePlayerWeapon& weapon)
{
    if(typeid(weapon)!=typeid(CBalrog1))return nullptr;
    const auto* identity=gun::Find(weapon.m_iId);
    return identity&&FClassnameIs(weapon.pev,identity->classname.data())?identity:nullptr;
}
}
bool CSOL_IsBalrog1(const CBasePlayerWeapon& weapon){return IdentityFor(weapon)!=nullptr;}
int CSOL_Balrog1ItemId(const CBasePlayerWeapon& weapon){const auto* id=IdentityFor(weapon);return id?id->id:0;}
bool CSOL_Balrog1DeploymentComplete(const CBasePlayerWeapon& weapon)
{return CSOL_IsBalrog1(weapon)&&static_cast<const CBalrog1&>(weapon).DeploymentComplete();}
void CBalrog1::Precache()
{
    for(const auto& id:gun::Identities)
        for(auto path:{id.viewModel,id.playerModel,id.worldModel})PRECACHE_MODEL(const_cast<char*>(path.data()));
    for(auto path:{"models/pshell.mdl","sprites/ef_balrog1.spr","sprites/ef_balrog1_blue.spr",
        "sprites/ef_smoke_poison.spr","sprites/flame_burn01.spr"})PRECACHE_MODEL(const_cast<char*>(path));
    PRECACHE_SOUND("weapons/balrog1-1.wav");PRECACHE_SOUND("weapons/balrog1-2.wav");
    m_event=PRECACHE_EVENT(1,gun::Event);
}
void CBalrog1::Spawn()
{
    if(!CanDeploy()){UTIL_Remove(this);return;}
    const auto* id=gun::Find(STRING(pev->classname));if(!id){UTIL_Remove(this);return;}
    Precache();m_iId=id->id;SET_MODEL(edict(),id->worldModel.data());m_iDefaultAmmo=gun::Clip;
    m_flAccuracy=bg::Balrog1Base.accuracyMax;m_iWeaponState=0;FallInit();CBasePlayerWeapon::Spawn();
}
int CBalrog1::GetItemInfo(ItemInfo* info)
{
    const auto* id=gun::Find(STRING(pev->classname));if(!id)return 0;
    *info={};info->pszName=id->classname.data();info->pszAmmo1=gun::Ammo;info->iMaxAmmo1=gun::Reserve;
    info->pszAmmo2=nullptr;info->iMaxAmmo2=-1;info->iMaxClip=gun::Clip;info->iSlot=1;info->iPosition=1;
    info->iId=m_iId=id->id;info->iWeight=gun::Weight;return 1;
}
BOOL CBalrog1::Deploy()
{
    const CSOLWeaponCall call(*this);if(!call.Current()||!CSOL_BalrogPlayerConditions())return FALSE;
    m_deployed=false;const auto* id=IdentityFor(*this);if(!id)return FALSE;
    m_flAccuracy=bg::Balrog1Base.accuracyMax;m_iWeaponState&=~2;
    if(!DefaultDeploy(const_cast<char*>(id->viewModel.data()),const_cast<char*>(id->playerModel.data()),
        5,const_cast<char*>("onehanded"),UseDecrement())||!call.Current())return FALSE;
    m_pPlayer->m_flNextAttack=UTIL_WeaponTimeBase()+.75f;m_flTimeWeaponIdle=UTIL_WeaponTimeBase()+1.5f;
    m_deployed=true;return TRUE;
}
void CBalrog1::PrimaryAttack()
{
    const CSOLWeaponCall call(*this);if(!call.Current()||!m_pPlayer->IsAlive())return;
    const auto conditions=CSOL_BalrogPlayerConditions();if(!conditions||!call.Current())return;
    const auto primary=gun::Primary(bg::Balrog1Base,{m_flAccuracy,float(m_pPlayer->m_iFOV),
        m_pPlayer->pev->velocity.Length2D(),conditions->deadline,conditions->forceStand,
        (m_pPlayer->pev->flags&FL_ONGROUND)!=0,(m_pPlayer->pev->flags&FL_DUCKING)!=0});
    gun::State state{m_iShotsFired,m_flLastFire,m_flAccuracy,(m_iWeaponState&2)!=0};
    const bool trigger=state.BeginTrigger(gpGlobals->time);m_iShotsFired=state.shots;
    if(!trigger)return;
    m_flLastFire=state.lastFire;m_flAccuracy=state.accuracy;
    if(m_iClip<=0){if(m_fFireOnEmpty){PlayEmptySound();if(call.Current())m_flNextPrimaryAttack=UTIL_WeaponTimeBase()+.2f;}return;}
    --m_iClip;m_pPlayer->pev->effects|=EF_MUZZLEFLASH;m_pPlayer->SetAnimation(PLAYER_ATTACK1);
    if(!call.Current())return;
    UTIL_MakeVectors(m_pPlayer->pev->v_angle+m_pPlayer->pev->punchangle);if(!call.Current())return;
    const Vector forward=gpGlobals->v_forward,source=m_pPlayer->GetGunPosition();if(!call.Current())return;
    m_pPlayer->m_iWeaponVolume=2048;m_pPlayer->m_iWeaponFlash=512;
    if(state.bcs)BcsImpact(source,forward,call);if(!call.Current())return;
    const Vector direction=CSOL_FireBalrogBullet(*m_pPlayer,source,forward,primary.spread,4096.f,2,
        int(bg::Balrog1Base.damage[ModeIndex()]),bg::Balrog1Base.rangeModifier,m_pPlayer->random_seed,bg::Bullet::Pistol);
    if(!call.Current())return;float zero[3]{};
    // Native event delta transmits one boolean bit, so original flag2 becomes1.
    PLAYBACK_EVENT_FULL(FEV_NOTHOST,m_pPlayer->edict(),m_event,0,zero,zero,direction.x,direction.y,
        int(m_pPlayer->pev->punchangle.x*100),int(m_pPlayer->pev->punchangle.y*100),state.bcs?1:0,0);
    if(!call.Current())return;
    m_flNextPrimaryAttack=m_flNextSecondaryAttack=UTIL_WeaponTimeBase()+(state.bcs?2.5f:primary.interval);
    if(!m_iClip&&CSOL_AmmoCount(*m_pPlayer, m_iPrimaryAmmoType)<=0)m_pPlayer->SetSuitUpdate("!HEV_AMO0",SUIT_SENTENCE,SUIT_REPEAT_OK);
    if(!call.Current())return;m_flTimeWeaponIdle=UTIL_WeaponTimeBase()+(state.bcs?3.f:1.f);
    m_pPlayer->pev->punchangle.x-=bg::Balrog1Base.kickBack[0];m_iWeaponState&=~2;
}

void CBalrog1::BcsImpact(const Vector& source,const Vector& forward,const CSOLWeaponCall& call)
{
    CSOLScenarioSdkScope scope;
    const auto runtime=scope.Scenario()?CSOL_ScenarioRuntimeForAccess(scope.EntityAccess().get()):nullptr;
    if(!runtime||!runtime->session||!scope.Current()||!call.Current())return;
    const auto session=runtime->session;
    auto& pool=session->Monsters();
    TraceResult impact{};
    UTIL_TraceLine(source,source+forward*4096.f,dont_ignore_monsters,m_pPlayer->edict(),&impact);
    if(!call.Current())return;
    Vector center{};bool water{};
    if(impact.flFraction!=1.f)
    {
        center=impact.vecEndPos;
        CCSOLScenarioMessages::TempEmit smoke;
        smoke.sprite="sprites/ef_smoke_poison.spr";smoke.count=4;smoke.interval=.1f;smoke.life=1.3f;
        smoke.flags=0x34;smoke.byte8=2;
        smoke.growth=RANDOM_FLOAT(1.f,2.f);if(!call.Current())return;
        smoke.size=float(RANDOM_LONG(20,25));if(!call.Current())return;
        smoke.spread=float(RANDOM_LONG(-25,25));if(!call.Current())return;
        smoke.byte9=RANDOM_LONG(5,10);if(!call.Current())return;
        smoke.byte10=5;smoke.alpha=110;smoke.red=255;smoke.green=smoke.blue=50;
        smoke.offset={center.x,center.y,center.z};smoke.velocity={0,0,50};
        smoke.gravity=.08f;smoke.fade=1;smoke.attached=false;
        session->Messages().SendTempEmit(smoke);if(!call.Current())return;
        CCSOLScenarioMessages::TempEmit flash;
        flash.sprite=m_iId==gun::BId?"sprites/ef_balrog1_blue.spr":"sprites/ef_balrog1.spr";
        flash.count=1;flash.interval=.01f;flash.life=1.2f;flash.flags=0x30;
        flash.byte9=14;flash.byte10=5;flash.alpha=230;flash.red=255;flash.green=flash.blue=210;
        flash.offset={center.x+0.f,center.y+0.f,center.z+24.f};flash.velocity={0,0,3};
        flash.size=300;flash.fade=3.5f;flash.attached=false;
        session->Messages().SendTempEmit(flash);if(!call.Current())return;
        water=UTIL_PointContents(center)==CONTENTS_WATER;if(!call.Current())return;
    }
    CBaseEntity* target{};
    while((target=UTIL_FindEntityInSphere(target,center,135.f))!=nullptr)
    {
        if(!call.Current())return;
        struct TargetCall
        {
            const CSOLWeaponCall& weapon;EHANDLE handle;CBaseEntity* target;
            CCSOLMonsterPool& pool;std::uint64_t generation,lease{};
            CCSOLScenarioMonster* monster{};std::shared_ptr<CCSOLMonsterEffects> effects;
            TargetCall(const CSOLWeaponCall& w,CBaseEntity* t,CCSOLMonsterPool& p)
                :weapon(w),handle(t),target(t),pool(p),generation(p.Generation())
            {
                monster=dynamic_cast<CCSOLScenarioMonster*>(t);
                if(monster&&monster->Pool()==&pool){lease=pool.Lease(*monster);effects=monster->DamageEffects();}
            }
            bool Current() const
            {
                if(!weapon.Current()||pool.Generation()!=generation||handle.Get<CBaseEntity>()!=target)return false;
                return !monster||(lease&&pool.State()==CSOLMonsterPoolState::Ready&&
                    pool.At(monster->Slot())==monster&&pool.Lease(*monster)==lease&&monster->DamageEffects()==effects);
            }
            CSOLMonsterEffectGuard Guard() const
            {
                return {[](const void* p)->CCSOLScenarioMonster*{
                    const auto& t=*static_cast<const TargetCall*>(p);return t.Current()?t.monster:nullptr;},this};
            }
        } lifetime(call,target,pool);
        if(!lifetime.Current())return;
        if(target==m_pPlayer||target->pev->flags<0||target->pev->takedamage==0)continue;
        const int classification=target->Classify();if(!lifetime.Current())return;
        if(!classification||(water?target->pev->waterlevel==0:target->pev->waterlevel==3)||
            (dynamic_cast<CBasePlayer*>(target)?int(static_cast<CBasePlayer*>(target)->m_iTeam):target->pev->team)==int(m_pPlayer->m_iTeam))continue;
        const Vector point=target->BodyTarget(center);if(!lifetime.Current())return;
        Vector direction=point-center;
        const float squared=(direction.y*direction.y+direction.x*direction.x)+direction.z*direction.z;
        const float length=static_cast<float>(std::sqrt(static_cast<double>(squared)));
        direction=length==0.f?Vector(0,0,1):direction*(1.f/length);
        TraceResult hit{};UTIL_TraceLine(center,point,dont_ignore_monsters,m_pPlayer->edict(),&hit);
        if(!lifetime.Current())return;
        if(hit.flFraction!=1.f&&hit.pHit!=target->edict())continue;
        ClearMultiDamage();if(!lifetime.Current())return;
        if(classification==17)
        {
            if(!lifetime.monster||!lifetime.effects)continue;
            Vector effectOrigin;
            const float x=RANDOM_FLOAT(-7.f,7.f);if(!lifetime.Current())return;
            effectOrigin.x=static_cast<float>(static_cast<double>(target->pev->origin.x)+x);
            const float y=RANDOM_FLOAT(-7.f,7.f);if(!lifetime.Current())return;
            effectOrigin.y=static_cast<float>(static_cast<double>(target->pev->origin.y)+y);
            effectOrigin.z=hit.vecEndPos.z;
            const Vector local=RotateLocal(effectOrigin,target->pev->origin,target->pev->angles.y);
            const std::uint32_t tag=++attachmentTag;
            const int index=target->entindex();
            for(int slot=1;slot<=gpGlobals->maxClients;++slot)
            {
                auto* recipient=UTIL_PlayerByIndex(slot);if(!lifetime.Current())return;
                if(!recipient||recipient->has_disconnected||!(recipient->pev->flags&FL_CLIENT))continue;
                session->Messages().SendBalrog1PoisonAttachment(recipient->edict(),index,{local.x,local.y,local.z},10.f,tag);
                if(!lifetime.Current())return;
            }
            if(!lifetime.effects->Install(lifetime.Guard(),m_pPlayer->pev,85.f,10,0,m_iId,-1,g_vecZero,{}))return;
            if(!lifetime.Current())return;
            // MP10FF10EC jumps straight to ApplyMultiDamage: unlike the
            // non-monster path, class17 does not receive TraceAttack(0).
        }
        else
        {
            // Player poison uses a different original owner; it is not
            // represented by the scenario monster slots in this mode15 port.
            if(target->IsPlayer()){if(!lifetime.Current())return;continue;}
            if(!lifetime.Current())return;
            target->TraceAttack(m_pPlayer->pev,0.f,direction,&hit,DMG_BURN);
            if(!lifetime.Current())return;
        }
        ApplyMultiDamage(m_pPlayer->pev,m_pPlayer->pev);if(!lifetime.Current())return;
    }
}

void CBalrog1::SecondaryAttack()
{
    const CSOLWeaponCall call(*this);if(!call.Current())return;
    if(m_iClip<=0){if(m_fFireOnEmpty){PlayEmptySound();if(call.Current())m_flNextSecondaryAttack=UTIL_WeaponTimeBase()+.2f;}return;}
    gun::State state;state.bcs=(m_iWeaponState&2)!=0;const float duration=state.ToggleBcs();
    m_iWeaponState=(m_iWeaponState&~2)|(state.bcs?2:0);SendWeaponAnim(state.bcs?6:7,UseDecrement());
    if(!call.Current())return;m_flNextPrimaryAttack=m_flNextSecondaryAttack=m_flTimeWeaponIdle=UTIL_WeaponTimeBase()+duration;
}
void CBalrog1::Reload()
{
    const CSOLWeaponCall call(*this);if(!call.Current()||!DefaultReload(gun::Clip,(m_iWeaponState&2)?8:4,bg::Balrog1Base.reloadTime)||!call.Current())return;
    m_pPlayer->SetAnimation(PLAYER_RELOAD);if(!call.Current())return;m_iWeaponState&=~2;m_flAccuracy=bg::Balrog1Base.accuracyMax;
}
void CBalrog1::WeaponIdle()
{
    const CSOLWeaponCall call(*this);if(!call.Current())return;ResetEmptySound();m_pPlayer->GetAutoaimVector(AUTOAIM_10DEGREES);
    if(!call.Current()||m_flTimeWeaponIdle>UTIL_WeaponTimeBase()||!m_iClip)return;
    m_flTimeWeaponIdle=UTIL_WeaponTimeBase()+1.6f;SendWeaponAnim((m_iWeaponState>>1)&1,UseDecrement());
}
void CBalrog1::Pack(weapon_data_t& data)const
{
    const auto count=bg::PackCount(m_iShotsFired);data.fuser2=count.low;data.fuser3=count.high;
    const auto accuracy=bg::PackAccuracy(m_flAccuracy);data.m_flPumpTime=accuracy.low;data.m_fNextAimBonus=accuracy.high;
    // Server clock identity is explicit. The client must not consume this
    // absolute timestamp before the connection time-basis bridge is installed.
    const auto lastFire=bg::PackAccuracy(m_flLastFire);data.fuser1=lastFire.low;data.m_flNextReload=lastFire.high;
    data.m_iWeaponState=m_iWeaponState&2;if(const auto state=CSOL_BalrogPlayerConditions())data.iuser1=bg::PackConditions(*state);
}
void CSOL_PackBalrog1Weapon(const CBasePlayerWeapon* weapon,weapon_data_t* data)
{if(weapon&&data&&CSOL_IsBalrog1(*weapon))static_cast<const CBalrog1*>(weapon)->Pack(*data);}
bool CBalrog1::SaveInventorySnapshot(goldcraft::inventory::Snapshot& snapshot)const noexcept
{
    const std::array<int,2> state{m_iWeaponState,m_deployed};snapshot.kind=gun::Id;snapshot.bytes=sizeof(state);
    std::memcpy(snapshot.data.data(),state.data(),sizeof(state));return true;
}
bool CBalrog1::RestoreInventorySnapshot(const goldcraft::inventory::Snapshot& snapshot)noexcept
{
    std::array<int,2> state;if(snapshot.kind!=gun::Id||snapshot.bytes!=sizeof(state))return false;
    std::memcpy(state.data(),snapshot.data.data(),sizeof(state));m_iWeaponState=state[0];m_deployed=state[1]!=0;return true;
}
void CSOL_PrecacheBalrog1()
{
    precached=false;for(const auto& id:gun::Identities){UTIL_PrecacheOtherWeapon(id.classname.data());
        const auto* info=CSOL_ItemInfo(id.id);if(!info||!info->pszName||Q_strcmp(info->pszName,id.classname.data()))return;}precached=true;
}
bool CSOL_Balrog1Ready(){return precached;}
CSOLGunPurchaseAdapter CSOL_Balrog1PurchaseAdapter(int id)
{
    const auto* value = gun::Find(id);
    if (!value) return {};
    return {id, PISTOL_SLOT, value->classname.data(),
        [](CBasePlayer&, int) noexcept { return CSOL_Balrog1Ready(); },
        [](const CBasePlayerWeapon& weapon, int expected) noexcept { return CSOL_Balrog1ItemId(weapon) == expected; },
        [](const CBasePlayerWeapon& weapon, int expected) noexcept {
            return CSOL_Balrog1ItemId(weapon) == expected && CSOL_Balrog1DeploymentComplete(weapon);
        }};
}
bool CSOL_DeliverBalrog1(CBasePlayer& player, int id)
{
    return CSOL_DeliverAdaptedGun(player, CSOL_Balrog1PurchaseAdapter(id));
}

void CSOL_PackBalrog1CommandClock(const CBasePlayerWeapon* w,weapon_data_t* out,double commandEnd)
{
    if(!out)return;*out={};
    if(!w||!CSOL_IsBalrog1(*w))return;
    const CSOLWeaponCall call(const_cast<CBasePlayerWeapon*>(w));
    if(!call.Current()||!w->m_pPlayer->IsAlive()||!CSOL_BalrogPlayerConditions()||!call.Current())return;
    csol::balrog::gun1::clock::Write(*out,w->m_iId,commandEnd);
}
