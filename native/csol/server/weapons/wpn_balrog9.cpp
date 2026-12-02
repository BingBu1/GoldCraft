// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "wpn_balrog9.h"
#include "weapons.h"
#include "weapon_slots.h"
#include "weapon_service.h"
#include "weapon_call_guard.h"
#include "weapon_damage_mode.h"
#include "melee_trace.h"
#include "../custom/body_stains.h"
#include "../scenario/core/scenario_runtime.h"
#include "../scenario/core/scenario_session.h"
#include "../scenario/core/scenario_messages.h"
#include "../scenario/monsters/scenario_monster_pool.h"
#include "../../weapons/balrog9_state.hpp"
#include "../../../include/goldcraft/inventory_restore.hpp"
#include <cmath>
#include <cstring>
#include <typeinfo>

namespace {
namespace bg=csol::balrog::knife9;
bool precached{};
constexpr const char* sounds[]{
    "weapons/balrog9_hit1.wav","weapons/balrog9_hit2.wav",
    "weapons/balrog9_slash1.wav","weapons/balrog9_slash2.wav","weapons/balrog9_slash3.wav",
    "weapons/balrog9_slash4.wav","weapons/balrog9_slash5.wav","weapons/balrog9_draw.wav",
    "weapons/balrog9_charge_start1.wav","weapons/balrog9_charge_finish1.wav",
    "weapons/balrog9_charge_attack2.wav","weapons/skullaxe_wall.wav"};
float ModeMultiplier()
{
    const auto mode=CSOL_CurrentWeaponDamageMode(CSOL_ZombieMode()?CSOLWeaponDamageMode::Zombie:CSOLWeaponDamageMode::Normal);
    return mode==CSOLWeaponDamageMode::Scenario?10.f:mode==CSOLWeaponDamageMode::Zombie?13.f:1.f;
}
// The pool can reuse one SDK edict without changing its EHANDLE serial.
// Pin the session and require the original generation/slot lease at callbacks.
struct TargetCall
{
    const CSOLWeaponCall& weapon;EHANDLE handle;CBaseEntity* target;
    CSOLScenarioSdkScope scope;std::shared_ptr<CCSOLScenarioSession> session;
    CCSOLScenarioMonster* monster{};CCSOLMonsterPool* pool{};
    std::uint64_t generation{},lease{};std::size_t slot{};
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
        if(!weapon.Current()||handle.Get<CBaseEntity>()!=target)return false;
        return !monster||(pool&&scope.Current()&&pool->State()==CSOLMonsterPoolState::Ready&&
            pool->Generation()==generation&&pool->At(slot)==monster&&lease&&pool->Lease(*monster)==lease);
    }
};
const char* SwingSound(int animation)
{
    switch(animation){case 2:case 11:return sounds[3];case 3:return sounds[4];
        case 4:return sounds[5];case 5:return sounds[6];case 12:return sounds[10];default:return sounds[2];}
}
}

class CBalrog9 final:public CBasePlayerWeapon,public goldcraft::inventory::RestorableWeapon
{
public:
    int iItemSlot() override{return KNIFE_SLOT;}
    BOOL UseDecrement() override{return TRUE;}
    BOOL CanDrop() override{return FALSE;}
    BOOL CanDeploy() override{return CSOL_WeaponsReady()&&CSOL_Balrog9Ready(m_iId);}
    float GetMaxSpeed() override{return 250.f;}
    void Precache() override;void Spawn() override;int GetItemInfo(ItemInfo*) override;
    BOOL Deploy() override;void Holster(int skiplocal=0) override;
    void PrimaryAttack() override;void SecondaryAttack() override;void WeaponIdle() override;
    void Reload() override{}
    int Restore(CRestore& restore) override{if(!CBasePlayerWeapon::Restore(restore))return 0;Precache();m_deployed=false;return 1;}
    void Pack(weapon_data_t&)const;
    CSOLBalrog9PurchaseState State()const{return {m_phase,m_ordinal,m_attackKind,m_deployed};}
    void State(CSOLBalrog9PurchaseState s){m_phase=s.phase;m_ordinal=s.ordinal;m_attackKind=s.attackKind;m_deployed=s.deployed;}
    bool SaveInventorySnapshot(goldcraft::inventory::Snapshot&)const noexcept override;
    bool RestoreInventoryBinding(CBasePlayer& p)noexcept override{return m_pPlayer==&p&&pev->owner==p.edict();}
    bool RestoreInventorySnapshot(const goldcraft::inventory::Snapshot&)noexcept override;
    // Original1192FA9C v1E4/v1E8 are ret8; v22C is false. The independent
    // native-knife melee-parameter entry is exposed by the helpers below.
    bool Parameters(std::array<float,7>& values)const;
private:
    bool Swing(float distance,int fullDamage,int fastDamage,bool ordinary,const CSOLWeaponCall&);
    void Area(int damage,float distance,float radius,const CSOLWeaponCall&);
    void RefineHull(const Vector&,TraceResult&,const CSOLWeaponCall&);
    int m_phase{},m_ordinal{},m_attackKind{};bool m_deployed{};
    std::array<int,2> m_explosions{};
};
LINK_ENTITY_TO_CLASS(weapon_balrog9,CBalrog9,CCSPlayerWeapon)
LINK_ENTITY_TO_CLASS(weapon_balrog9b,CBalrog9,CCSPlayerWeapon)
namespace {
const bg::Identity* Identity(const CBasePlayerWeapon& w)
{
    if(typeid(w)!=typeid(CBalrog9))return nullptr;
    const auto* id=bg::Find(w.m_iId);
    return id&&FClassnameIs(w.pev,id->classname.data())?id:nullptr;
}
}
bool CSOL_IsBalrog9(const CBasePlayerWeapon& w){return Identity(w)!=nullptr;}
int CSOL_Balrog9ItemId(const CBasePlayerWeapon& w){const auto* id=Identity(w);return id?id->itemId:0;}
bool CSOL_Balrog9DeploymentComplete(const CBasePlayerWeapon& w)
{return Identity(w)&&static_cast<const CBalrog9&>(w).State().deployed;}
bool CSOL_SaveBalrog9Purchase(const CBasePlayerWeapon& w,CSOLBalrog9PurchaseState& s)
{if(!Identity(w))return false;s=static_cast<const CBalrog9&>(w).State();return true;}
bool CSOL_RestoreBalrog9Purchase(CBasePlayerWeapon& w,const CSOLBalrog9PurchaseState& s)
{if(!Identity(w))return false;static_cast<CBalrog9&>(w).State(s);return true;}
void CBalrog9::Precache()
{
    for(const auto& id:bg::Identities){PRECACHE_MODEL(const_cast<char*>(id.viewModel.data()));PRECACHE_MODEL(const_cast<char*>(id.playerModel.data()));}
    PRECACHE_MODEL(const_cast<char*>(bg::WorldModel.data()));
    for(const char* s:sounds)PRECACHE_SOUND(const_cast<char*>(s));
    m_explosions[0]=PRECACHE_MODEL("sprites/eexplo.spr");m_explosions[1]=PRECACHE_MODEL("sprites/ef_hwater.spr");
    PRECACHE_MODEL("sprites/balrogcritical.spr");PRECACHE_MODEL("sprites/balrogcritical_blue.spr");
}
void CBalrog9::Spawn()
{
    const auto* id=bg::Find(STRING(pev->classname));
    if(!id||!CSOL_WeaponsReady()||!CSOL_Balrog9Ready(id->hostId)){UTIL_Remove(this);return;}
    Precache();m_iId=id->hostId;m_iClip=WEAPON_NOCLIP;m_iDefaultAmmo=0;
    m_phase=m_ordinal=m_attackKind=0;SET_MODEL(edict(),bg::WorldModel.data());FallInit();CBasePlayerWeapon::Spawn();
}
int CBalrog9::GetItemInfo(ItemInfo* info)
{
    const auto* id=bg::Find(STRING(pev->classname));if(!id)return 0;
    *info={};info->pszName=id->classname.data();info->iMaxAmmo1=info->iMaxAmmo2=-1;
    info->iMaxClip=WEAPON_NOCLIP;info->iSlot=2;info->iPosition=1;info->iWeight=KNIFE_WEIGHT;info->iId=m_iId=id->hostId;return 1;
}
BOOL CBalrog9::Deploy()
{
    const CSOLWeaponCall call(*this);if(!call.Current())return FALSE;
    m_deployed=false;const auto* id=Identity(*this);if(!id)return FALSE;
    m_ordinal=m_phase=0;
    if(!DefaultDeploy(const_cast<char*>(id->viewModel.data()),const_cast<char*>(id->playerModel.data()),6,
        const_cast<char*>("dragontail"),UseDecrement())||!call.Current())return FALSE;
    m_pPlayer->m_flNextAttack=UTIL_WeaponTimeBase()+1.3f;
    m_flTimeWeaponIdle=UTIL_WeaponTimeBase()+1.3f;m_deployed=true;return TRUE;
}
void CBalrog9::Holster(int skiplocal)
{m_deployed=false;CBasePlayerWeapon::Holster(skiplocal);}
void CBalrog9::PrimaryAttack()
{
    const CSOLWeaponCall call(*this);if(!call.Current())return;
    m_attackKind=1;
    if(!m_phase){const int damage=int(35.f*ModeMultiplier());Swing(50.f,damage,damage,true,call);}
    if(!call.Current())return;m_ordinal%=256;
}
void CBalrog9::SecondaryAttack()
{
    const CSOLWeaponCall call(*this);if(!call.Current())return;m_attackKind=2;
    bg::State state;state.phase=m_phase;const auto step=state.BeginSecondary();m_phase=state.phase;
    if(step.animation>=0)
    {
        SendWeaponAnim(step.animation,UseDecrement());if(!call.Current())return;
        const float duration=bg::State::SecondaryDuration(step,1.35f);
        const auto clock=[duration]{return static_cast<float>(static_cast<double>(UTIL_WeaponTimeBase())+duration);};
        if(step.clockMask&1)m_flNextPrimaryAttack=clock();
        if(step.clockMask&2)m_flNextSecondaryAttack=clock();
        if(step.clockMask&4)m_flTimeWeaponIdle=clock();
    }
    if(call.Current())m_ordinal%=256;
}
void CBalrog9::WeaponIdle()
{
    const CSOLWeaponCall call(*this);if(!call.Current()||m_flTimeWeaponIdle>UTIL_WeaponTimeBase())return;
    const int phase=m_phase;
    if(phase>=1&&phase<=4)
    {
        const int damage=int(58.f*ModeMultiplier());
        Swing(48.f,damage,damage,phase<=2,call);if(!call.Current())return;
        if(phase>=3){Area(int(100.f*ModeMultiplier()),40.f,60.f,call);if(!call.Current())return;}
        m_pPlayer->SetAnimation(PLAYER_ATTACK1);if(!call.Current())return;
        m_flNextPrimaryAttack=m_flNextSecondaryAttack=UTIL_WeaponTimeBase()+1.f;
        SendWeaponAnim(phase<=2?11:12,UseDecrement());if(!call.Current())return;
        m_flTimeWeaponIdle=UTIL_WeaponTimeBase()+1.64f;
    }
    else
    {
        ResetEmptySound();m_pPlayer->GetAutoaimVector(AUTOAIM_10DEGREES);if(!call.Current())return;
        m_flTimeWeaponIdle=UTIL_WeaponTimeBase()+67.f;SendWeaponAnim(0,UseDecrement());if(!call.Current())return;
    }
    m_phase=0;
}
void CBalrog9::RefineHull(const Vector& source,TraceResult& hit,const CSOLWeaponCall& call)
{
    const Vector end=source+(hit.vecEndPos-source)*2.f;TraceResult line{};
    UTIL_TraceLine(source,end,dont_ignore_monsters,m_pPlayer->edict(),&line);if(!call.Current())return;
    if(line.flFraction<1.f){hit=line;return;}
    float closest=1000000.f;
    const Vector mins{-16,-16,-18},maxs{16,16,32};
    for(int x=0;x<2;++x)for(int y=0;y<2;++y)for(int z=0;z<2;++z)
    {
        const Vector corner=end+Vector(x?maxs.x:mins.x,y?maxs.y:mins.y,z?maxs.z:mins.z);
        UTIL_TraceLine(source,corner,dont_ignore_monsters,m_pPlayer->edict(),&line);if(!call.Current())return;
        if(line.flFraction>=1.f)continue;
        const Vector delta=line.vecEndPos-source;
        const float distance=static_cast<float>(std::sqrt(static_cast<double>((delta.y*delta.y+delta.x*delta.x)+delta.z*delta.z)));
        if(distance<closest){closest=distance;hit=line;}
    }
}
bool CBalrog9::Swing(float distance,int fullDamage,int fastDamage,bool ordinary,const CSOLWeaponCall& call)
{
    ++m_ordinal;
    const bool odd=(m_ordinal&1)!=0;
    const int roll=RANDOM_LONG(0,odd?2:1);if(!call.Current())return false;
    constexpr int oddAnimations[]{2,4,5},evenAnimations[]{1,3};
    const int animation=odd?oddAnimations[roll]:evenAnimations[roll];
    SendWeaponAnim(animation,UseDecrement());if(!call.Current())return false;
    m_flNextPrimaryAttack=m_flNextSecondaryAttack=m_flTimeWeaponIdle=UTIL_WeaponTimeBase()+.5f;
    UTIL_MakeVectors(m_pPlayer->pev->v_angle);if(!call.Current())return false;
    const Vector forward=gpGlobals->v_forward,source=m_pPlayer->GetGunPosition();if(!call.Current())return false;
    const Vector end=source+forward*distance;TraceResult hit{};
    UTIL_TraceLine(source,end,dont_ignore_monsters,m_pPlayer->edict(),&hit);if(!call.Current())return false;
    if(!(hit.flFraction<1.f))
    {
        UTIL_TraceHull(source,end,dont_ignore_monsters,head_hull,m_pPlayer->edict(),&hit);if(!call.Current())return false;
        if(hit.flFraction<1.f)
        {
            auto* entity=CBaseEntity::Instance(hit.pHit);if(!call.Current())return false;
            const TargetCall handle(call,entity);const bool bsp=!entity||entity->IsBSPModel();
            if(!call.Current()||(entity&&!handle.Current()))return false;
            if(bsp)RefineHull(source,hit,call);if(!call.Current())return false;
        }
    }
    if(!(hit.flFraction<1.f))
    {
        m_flNextPrimaryAttack=m_flNextSecondaryAttack=UTIL_WeaponTimeBase()+.5f;
        m_flTimeWeaponIdle=static_cast<float>(static_cast<double>(UTIL_WeaponTimeBase())+1.2);
        EMIT_SOUND_DYN(m_pPlayer->edict(),CHAN_WEAPON,SwingSound(animation),1,.8f,0,94);if(!call.Current())return false;
        m_pPlayer->SetAnimation(PLAYER_ATTACK1);return false;
    }
    const float x=RANDOM_FLOAT(-.02f,.02f);if(!call.Current())return false;
    m_pPlayer->pev->punchangle.x+=static_cast<float>(static_cast<double>(x)*100.f);
    const float y=RANDOM_FLOAT(-.02f,.02f);if(!call.Current())return false;
    m_pPlayer->pev->punchangle.y+=static_cast<float>(static_cast<double>(y)*100.f);
    m_flNextPrimaryAttack=m_flNextSecondaryAttack=UTIL_WeaponTimeBase()+.32f;
    m_flTimeWeaponIdle=static_cast<float>(static_cast<double>(UTIL_WeaponTimeBase())+1.2);
    auto* target=CBaseEntity::Instance(hit.pHit);if(!call.Current()||!target)return false;
    const TargetCall lifetime(call,target);
    const auto current=[&]{return lifetime.Current();};
    if(!current())return false;
    const int classification=target->Classify();if(!current())return false;
    // Two base damage getters are equal for the supported descriptor. Retain
    // the original slow/fast selection for a future separately proved override.
    float damage=UTIL_WeaponTimeBase()>double(m_flNextPrimaryAttack)+.4?float(fullDamage):float(fastDamage);
    if(target->IsPlayer()){if(!current())return false;return false;} // player-only critical provider remains unresolved
    if(!current())return false;
    if(classification==17)
    {
        UTIL_MakeVectors(target->pev->angles);if(!current())return false;
        const Vector targetForward=gpGlobals->v_forward;
        if(CSOL_MeleeBackstabFacing(target->pev->origin,m_pPlayer->pev->origin,targetForward))damage*=3.f;
    }
    m_pPlayer->SetAnimation(PLAYER_ATTACK1);if(!current())return false;
    const float vertical=target->pev->velocity.z;
    ClearMultiDamage();if(!current())return false;
    CSOLBodyStainShot stain(m_pPlayer,source,this);
    // Original CSO metadata0x24001002 is carried by the knife/source owner;
    // native damage semantics are BULLET|NEVERGIB, as for the existing knives.
    stain.TraceAttack(target,m_pPlayer->pev,damage,forward,&hit,DMG_BULLET|DMG_NEVERGIB);
    if(!current())return false;ApplyMultiDamage(m_pPlayer->pev,m_pPlayer->pev);if(!current())return false;
    // The original secondary full-charge call restores only Z after damage.
    // Its mode15 area impulse is separately limited to player targets.
    if(!ordinary)target->pev->velocity.z=vertical;
    const int resultClass=target->Classify();if(!current())return false;
    if(resultClass!=0&&resultClass!=1&&resultClass!=16&&resultClass!=43)
    {
        const int index=RANDOM_LONG(0,1);if(!current())return false;
        EMIT_SOUND_DYN(m_pPlayer->edict(),CHAN_WEAPON,sounds[index],1,.8f,0,100);
        if(call.Current())m_pPlayer->m_iWeaponVolume=128;
    }
    else
    {
        TEXTURETYPE_PlaySound(&hit,source,end+(end-source),BULLET_PLAYER_CROWBAR);if(!current())return false;
        RANDOM_LONG(0,0);if(!current())return false;
        const int pitch=98+RANDOM_LONG(0,3);if(!current())return false;
        EMIT_SOUND_DYN(m_pPlayer->edict(),CHAN_ITEM,"weapons/skullaxe_wall.wav",1,.8f,0,pitch);
    }
    return true;
}
void CBalrog9::Area(int damage,float distance,float radius,const CSOLWeaponCall& call)
{
    UTIL_MakeVectors(m_pPlayer->pev->v_angle);if(!call.Current())return;
    const Vector forward=gpGlobals->v_forward,source=m_pPlayer->GetGunPosition();if(!call.Current())return;
    TraceResult hit{};UTIL_TraceLine(source,source+forward*distance,dont_ignore_monsters,m_pPlayer->edict(),&hit);
    if(!call.Current())return;const Vector center=hit.vecEndPos;
    const bool blue=Identity(*this)->selector==30;
    MESSAGE_BEGIN(MSG_PAS,SVC_TEMPENTITY,center);WRITE_BYTE(TE_EXPLOSION);
    WRITE_COORD(center.x);WRITE_COORD(center.y);WRITE_COORD(center.z);WRITE_SHORT(m_explosions[blue]);
    WRITE_BYTE(2-int(double(radius)*-.3));WRITE_BYTE(150);WRITE_BYTE(0);MESSAGE_END();if(!call.Current())return;
    CSOLScenarioSdkScope scope;const auto runtime=scope.Scenario()?CSOL_ScenarioRuntimeForAccess(scope.EntityAccess().get()):nullptr;
    if(!runtime||!runtime->session||!scope.Current()||!call.Current())return;
    const auto session=runtime->session;
    CCSOLScenarioMessages::TempEmit effect;effect.sprite=blue?"sprites/balrogcritical_blue.spr":"sprites/balrogcritical.spr";
    effect.count=1;effect.interval=.01f;effect.life=.75f;effect.flags=0x30;effect.byte9=effect.byte10=5;
    effect.alpha=230;effect.red=255;effect.green=effect.blue=210;effect.offset={center.x,center.y,center.z};
    effect.velocity={0,0,30};effect.size=40;effect.fade=35;effect.growth=6;effect.attached=false;
    session->Messages().SendTempEmit(effect);if(!call.Current())return;
    const bool water=UTIL_PointContents(center)==CONTENTS_WATER;if(!call.Current())return;
    int cursor{};
    while(cursor<gpGlobals->maxEntities)
    {
        auto* found=g_engfuncs.pfnFindEntityInSphere(cursor?INDEXENT(cursor):nullptr,center,radius);
        if(!call.Current())return;if(FNullEnt(found))break;
        const int index=ENTINDEX(found);if(!call.Current())return;
        if(index<=cursor||index>=gpGlobals->maxEntities)break;cursor=index;
        auto* target=CBaseEntity::Instance(found);if(!call.Current())return;
        if(!target||target==m_pPlayer||!damage||target->pev->takedamage==0||
            (water?target->pev->waterlevel==0:target->pev->waterlevel==3))continue;
        const TargetCall lifetime(call,target);if(!lifetime.Current())return;
        target->TakeDamage(m_pPlayer->pev,m_pPlayer->pev,float(damage),DMG_BULLET|DMG_NEVERGIB);
        if(!lifetime.Current())return;
        // Original mode15's generic velocity path only acts on players.
        // The scenario monster's pre-death knife impulse remains its own owner.
    }
}
bool CBalrog9::Parameters(std::array<float,7>& values)const
{
    if(CSOL_CurrentWeaponDamageMode(CSOLWeaponDamageMode::Normal)!=CSOLWeaponDamageMode::Scenario)return false;
    if(m_attackKind==1){values={0,0,0,0,0,0,0};return false;}
    if(m_attackKind!=2)return false;
    constexpr std::array<float,7> original{.4f,.35f,.25f,.3f,0,1,.7f};
    for(unsigned i=0;i<values.size();++i)values[i]=static_cast<float>(double(original[i])*1.2f);
    return true;
}
void CBalrog9::Pack(weapon_data_t& data)const
{data.m_iWeaponState=m_phase|(m_attackKind<<3);data.m_fInZoom=m_ordinal&255;}
void CSOL_PackBalrog9Weapon(const CBasePlayerWeapon* w,weapon_data_t* data)
{if(w&&data&&Identity(*w))static_cast<const CBalrog9*>(w)->Pack(*data);}
bool CBalrog9::SaveInventorySnapshot(goldcraft::inventory::Snapshot& data)const noexcept
{const std::array<int,4> state{m_phase,m_ordinal,m_attackKind,m_deployed};data.kind=1020;data.bytes=sizeof(state);std::memcpy(data.data.data(),state.data(),sizeof(state));return true;}
bool CBalrog9::RestoreInventorySnapshot(const goldcraft::inventory::Snapshot& data)noexcept
{std::array<int,4> state;if(data.kind!=1020||data.bytes!=sizeof(state))return false;std::memcpy(state.data(),data.data.data(),sizeof(state));State({state[0],state[1],state[2],state[3]!=0});return true;}
void CSOL_PrecacheBalrog9()
{
    precached=false;
    for(const auto& id:bg::Identities){UTIL_PrecacheOtherWeapon(id.classname.data());const auto* info=CSOL_ItemInfo(id.hostId);
        if(!info||!info->pszName||Q_strcmp(info->pszName,id.classname.data()))return;}
    precached=true;
}
bool CSOL_Balrog9Ready(int id){return precached&&bg::Find(id);}

bool CSOL_Balrog9MonsterMeleeParameters(const CBasePlayerWeapon& w,std::array<float,7>& p)
{return Identity(w)&&static_cast<const CBalrog9&>(w).Parameters(p);}
