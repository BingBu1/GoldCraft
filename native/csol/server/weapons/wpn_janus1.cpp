// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "../ammo_enchant_effects.h"
#include "wpn_janus1.h"
#include "weapons.h"
#include "weapon_slots.h"
#include "weapon_service.h"
#include "weapon_call_guard.h"
#include "weapon_damage_mode.h"
#include "primary_purchase.h"
#include "../scenario/core/scenario_runtime.h"
#include "../scenario/core/scenario_session.h"
#include "../scenario/monsters/scenario_monster_pool.h"
#include "../../../include/goldcraft/inventory_restore.hpp"
#include "../../weapons/janus1.hpp"
#include "../../events.hpp"
#include <cstring>
#include <cstdlib>
#include <typeinfo>
namespace {namespace j=csol::janus1;bool janusPrecached{};int trailModel{},blastModel{},secondBlastModel{};}
class CJanus1;
class CJanus1Rocket final:public CBaseEntity,public CSOLWeaponDamageSource {
public:
 void Spawn()override;
 void OnDestroy() override
 {
     access.reset();
     runtime.reset();
     CBaseEntity::OnDestroy();
 }
 void Ignite();void Follow();void Impact(CBaseEntity*);
 int DamageWeaponId()const override{return j::Id;}
 EHANDLE weapon,owner;
 csol::scenario::enchant::fx::Projectile enchant{};
 Vector launchPoint;
 int spawn{},launchMode{};float radius{};bool exploded{};
 CGameRules* rules{};std::shared_ptr<const CSOLScenarioEntityAccess> access;
 std::shared_ptr<CCSOLScenarioRuntime> runtime;std::uint64_t round{};
private:
 bool Current(const EHANDLE&,const CSOLScenarioSdkScope&)const;
};
class CJanus1 final:public CBasePlayerWeapon,public goldcraft::inventory::RestorableWeapon,
 public CSOLWeaponDamageSource,public CSOLWeaponMonsterKillCallbacks,public CSOLWeaponMonsterMelee {
public:
 int iItemSlot()override{return PISTOL_SLOT;}float GetMaxSpeed()override{return j::MaxSpeed;}
 BOOL UseDecrement()override{return TRUE;}BOOL CanDeploy()override{return CSOL_WeaponsReady()&&CSOL_Janus1Ready();}
 void Spawn()override;void Precache()override;int GetItemInfo(ItemInfo*)override;
 BOOL Deploy()override;void Holster(int=0)override;void PrimaryAttack()override;void SecondaryAttack()override;
 void Reload()override{};void WeaponIdle()override;
 int DamageWeaponId()const override{return j::Id;}
 void ActiveMonsterKilled(CCSOLScenarioMonster&,CBaseEntity*)override{}
 void SourceMonsterKilled(CCSOLScenarioMonster&,CBaseEntity*)override{}
 std::uint8_t MonsterMeleeType()override{return 0;}
 std::uint8_t MonsterMeleeParameters(std::array<float,7>& p)override{p={1,1,1,1,1,1,.7f};return 0;}
 bool DeploymentComplete()const{return deployed;}
 bool SaveInventorySnapshot(goldcraft::inventory::Snapshot&)const noexcept override;
 bool RestoreInventoryBinding(CBasePlayer& p)noexcept override{return m_pPlayer==&p&&pev->owner==p.edict();}
 bool RestoreInventorySnapshot(const goldcraft::inventory::Snapshot&)noexcept override;
 void CountHit(){hits+=1.f;}
 j::State Read()const;void Store(const j::State&);
private:
 bool Apply(const j::Effects&,const CSOLWeaponCall&);
 bool Launch(j::Mode,const CSOLWeaponCall&,EHANDLE&,EHANDLE&,bool&);
 float hits{},deadline{};int special{};unsigned short event{};bool deployed{};
 std::array<EHANDLE,j::MaxRockets> rockets;
};
LINK_ENTITY_TO_CLASS(weapon_janus1,CJanus1,CCSPlayerWeapon)
LINK_ENTITY_TO_CLASS(janus1_rocket,CJanus1Rocket,CCSEntity)
bool CSOL_IsJanus1(const CBasePlayerWeapon& w){return typeid(w)==typeid(CJanus1)&&w.m_iId==j::Id&&FClassnameIs(w.pev,j::Classname);}
bool CSOL_Janus1DeploymentComplete(const CBasePlayerWeapon& w){return CSOL_IsJanus1(w)&&static_cast<const CJanus1&>(w).DeploymentComplete();}
void CJanus1::Precache(){
 for(const char* model:{j::ViewModel,j::PlayerModel,j::WorldModel,j::RocketModel})PRECACHE_MODEL(const_cast<char*>(model));
 for(const char* sound:j::FireSounds)PRECACHE_SOUND(const_cast<char*>(sound));PRECACHE_SOUND(j::ExplosionSound);
 for(const char* sound:{"weapons/m79_draw.wav","weapons/janus1_change1.wav","weapons/janus1_change2.wav"})PRECACHE_SOUND(const_cast<char*>(sound));
 for(const char* resource:{"sprites/weapon_janus1.txt","sprites/640hud100.spr","sprites/csol/640hud7.spr","sprites/csol/640hud12.spr","sprites/scope_vip_grenade.spr"})PRECACHE_GENERIC(const_cast<char*>(resource));
 PRECACHE_GENERIC(csol::Janus1MuzzleFlash);
 trailModel=PRECACHE_MODEL("sprites/smoke.spr");blastModel=PRECACHE_MODEL("sprites/fexplo.spr");secondBlastModel=PRECACHE_MODEL("sprites/eexplo.spr");
 event=PRECACHE_EVENT(1,j::Event);
}
void CJanus1::Spawn(){if(!CanDeploy()){UTIL_Remove(this);return;}Precache();m_iId=j::Id;SET_MODEL(edict(),j::WorldModel);
 m_iDefaultAmmo=j::Clip;m_iWeaponState=int(j::Mode::Normal);hits=deadline=0;special=0;FallInit();CBasePlayerWeapon::Spawn();}
int CJanus1::GetItemInfo(ItemInfo* p){p->pszName=j::Classname;p->pszAmmo1=j::Ammo;p->iMaxAmmo1=j::Reserve;
 p->pszAmmo2=nullptr;p->iMaxAmmo2=-1;p->iMaxClip=j::Clip;p->iSlot=1;p->iPosition=1;p->iId=m_iId=j::Id;p->iFlags=0;p->iWeight=j::Weight;return 1;}
j::State CJanus1::Read()const{return {j::Mode(m_iWeaponState),m_iClip,hits,deadline,m_flNextPrimaryAttack,m_flNextSecondaryAttack,m_flTimeWeaponIdle,special};}
void CJanus1::Store(const j::State& s){m_iWeaponState=int(s.mode);m_iClip=s.clip;hits=s.counter;deadline=s.deadline;
 m_flNextPrimaryAttack=s.primary;m_flNextSecondaryAttack=s.secondary;m_flTimeWeaponIdle=s.idle;special=s.special;}
BOOL CJanus1::Deploy(){const CSOLWeaponCall call(*this);if(!call.Current())return FALSE;deployed=false;
 auto s=Read();j::Reset(s);Store(s);m_iShotsFired=0;m_bDelayFire=true;
 if(!DefaultDeploy(const_cast<char*>(j::ViewModel),const_cast<char*>(j::PlayerModel),1,const_cast<char*>("onehanded"),UseDecrement())||!call.Current())return FALSE;
 m_pPlayer->m_flNextAttack=UTIL_WeaponTimeBase()+j::DeployTime;m_flTimeWeaponIdle=UTIL_WeaponTimeBase()+j::DeployIdle;deployed=true;return TRUE;}
void CJanus1::Holster(int skip){const CSOLWeaponCall call(*this);if(!call.Current())return;auto s=Read();j::Reset(s);Store(s);deployed=false;CBasePlayerWeapon::Holster(skip);}
bool CJanus1::Apply(const j::Effects& fx,const CSOLWeaponCall& call){
 if(fx.empty){PlayEmptySound();if(!call.Current())return false;}
 if(fx.animation>=0){SendWeaponAnim(fx.animation,UseDecrement());if(!call.Current())return false;}
 return true;
}
bool CJanus1::Launch(j::Mode mode,const CSOLWeaponCall& call,EHANDLE& launched,EHANDLE& contact,bool& blocked){
 EHANDLE* free{};for(auto& h:rockets){auto* active=h.Get<CBaseEntity>();if(!active||(active->pev->flags&FL_KILLME)){free=&h;break;}}if(!free)return false;
 UTIL_MakeVectors(m_pPlayer->pev->v_angle+m_pPlayer->pev->punchangle);if(!call.Current())return false;
 const Vector direction=gpGlobals->v_forward;
 const Vector eye=m_pPlayer->GetGunPosition();
 if(!call.Current())return false;
 const Vector velocity=m_pPlayer->pev->velocity;
 TraceResult tr{};
 UTIL_TraceLine(eye,eye+direction*16.f,dont_ignore_monsters,m_pPlayer->edict(),&tr);
 if(!call.Current())return false;const Vector source=tr.vecEndPos;
 blocked=tr.flFraction<1.f||tr.fStartSolid;
 if(blocked)contact=CBaseEntity::Instance(tr.pHit);
 auto* ed=CREATE_NAMED_ENTITY(MAKE_STRING(j::RocketClassname));
 if(!call.Current()){if(ed&&!FNullEnt(ed))REMOVE_ENTITY(ed);return false;}
 auto* rocket=ed?dynamic_cast<CJanus1Rocket*>(CBaseEntity::Instance(ed)):nullptr;if(!rocket)return false;
 const EHANDLE handle(rocket);rocket->weapon=this;rocket->owner=m_pPlayer;rocket->spawn=m_pPlayer->m_iNumSpawns;rocket->launchMode=int(mode);
 rocket->rules=g_pGameRules;CSOLScenarioSdkScope scope;rocket->access=scope.EntityAccess();
 if(scope.Scenario()){rocket->runtime=CSOL_ScenarioRuntimeForAccess(rocket->access.get());
  if(!rocket->runtime||!rocket->runtime->session){UTIL_Remove(rocket);return false;}
  rocket->round=rocket->runtime->session->Map().RoundGeneration();}
 const auto damageMode=CSOL_CurrentWeaponDamageMode(CSOL_ZombieMode()?CSOLWeaponDamageMode::Zombie:CSOLWeaponDamageMode::Normal);
 const int damageIndex=damageMode==CSOLWeaponDamageMode::Scenario?2:damageMode==CSOLWeaponDamageMode::Zombie?1:0;
 const int crazy=mode==j::Mode::Crazy;rocket->pev->dmg=j::Damage[damageIndex][crazy];rocket->radius=float(int(j::Radius[damageIndex][crazy]*j::RadiusUnits));
 rocket->launchPoint=source;
 rocket->pev->origin=source;rocket->pev->owner=m_pPlayer->edict();rocket->pev->velocity=direction*j::ShootPower+velocity;
 rocket->pev->angles=m_pPlayer->pev->v_angle;rocket->Spawn();
 if(handle.Get<CJanus1Rocket>()!=rocket)return false;
 if(!call.Current()){UTIL_Remove(rocket);return false;}
 *free=rocket;launched=rocket;
 return call.Current();
}
void CJanus1::PrimaryAttack(){const CSOLWeaponCall call(*this);if(!call.Current()||!m_pPlayer->IsAlive())return;
 auto s=Read();j::Effects fx;const int coin=s.mode==j::Mode::Crazy&&s.primary<=0&&gpGlobals->time<=s.deadline?(std::rand()%2?1:-1):1;if(!call.Current())return;
 EHANDLE launched,contact;bool blocked{};
 j::Primary(s,gpGlobals->time,coin,fx);if(fx.playbackAnimation>=0&&!Launch(s.mode,call,launched,contact,blocked))return;if(!call.Current())return;
 if(fx.playbackAnimation<0){Store(s);Apply(fx,call);return;}
 const float primary=s.primary,secondary=s.secondary,idle=s.idle;
 const int consumed = m_iClip - s.clip;
 s.primary=m_flNextPrimaryAttack;s.secondary=m_flNextSecondaryAttack;s.idle=m_flTimeWeaponIdle;Store(s);
 if (auto* rocket = launched.Get<CJanus1Rocket>())
 {
     const CSOLAmmoEnchantShot shot(m_pPlayer, rocket->launchPoint, this, consumed);
     if (!call.Current() || launched.Get<CJanus1Rocket>() != rocket) return;
     rocket->enchant = shot.Capture();
 }
 if (!call.Current()) return;
 if(blocked){if(auto* rocket=launched.Get<CJanus1Rocket>())rocket->Impact(contact.Get<CBaseEntity>());if(!call.Current())return;}
 if(!Apply(fx,call))return;
 m_bDelayFire=true;m_pPlayer->m_iWeaponVolume=600;m_pPlayer->m_iExtraSoundTypes=32;m_pPlayer->m_iWeaponFlash=512;
 m_pPlayer->SetAnimation(fx.playerAnimation==9?PLAYER_RELOAD:PLAYER_ATTACK1);if(!call.Current())return;
 float eventOrigin[3]{},eventAngles[3]{};
 PLAYBACK_EVENT_FULL(FEV_NOTHOST,m_pPlayer->edict(),event,0,eventOrigin,eventAngles,0,0,fx.playbackAnimation,0,0,0);
 if(!call.Current())return;
 m_flNextPrimaryAttack=primary;m_flNextSecondaryAttack=secondary;m_flTimeWeaponIdle=idle;
}
void CJanus1::SecondaryAttack(){const CSOLWeaponCall call(*this);if(!call.Current())return;auto s=Read();j::Effects fx;j::Secondary(s,gpGlobals->time,fx);Store(s);Apply(fx,call);}
void CJanus1::WeaponIdle(){const CSOLWeaponCall call(*this);if(!call.Current())return;ResetEmptySound();auto s=Read();j::Effects fx;j::Idle(s,gpGlobals->time,fx);Store(s);Apply(fx,call);}
bool CJanus1::SaveInventorySnapshot(goldcraft::inventory::Snapshot& out)const noexcept{const auto s=Read();out.kind=j::Id;out.bytes=sizeof(s)+1;std::memcpy(out.data.data(),&s,sizeof(s));out.data[sizeof(s)]=std::byte(deployed);return true;}
bool CJanus1::RestoreInventorySnapshot(const goldcraft::inventory::Snapshot& in)noexcept{if(in.kind!=j::Id||in.bytes!=sizeof(j::State)+1)return false;j::State s;std::memcpy(&s,in.data.data(),sizeof(s));Store(s);deployed=std::to_integer<unsigned char>(in.data[sizeof(s)])!=0;return true;}
void CSOL_PackJanus1Weapon(const CBasePlayerWeapon* w,weapon_data_t* d){if(!w||!d||!CSOL_IsJanus1(*w))return;
 const auto s=static_cast<const CJanus1&>(*w).Read();d->iuser1=j::Id;d->m_iWeaponState=int(s.mode);d->fuser1=std::max(0.f,s.deadline-gpGlobals->time);d->m_fInZoom=s.special;}
void CSOL_PrecacheJanus1(){janusPrecached=false;UTIL_PrecacheOtherWeapon(j::Classname);const auto* info=CSOL_ItemInfo(j::Id);janusPrecached=info&&info->pszName&&!Q_strcmp(info->pszName,j::Classname);}
bool CSOL_Janus1Ready(){return janusPrecached;}
CSOLGunPurchaseAdapter CSOL_Janus1PurchaseAdapter(){return {j::Id,PISTOL_SLOT,j::Classname,
 [](CBasePlayer&,int)noexcept{return CSOL_Janus1Ready();},[](const CBasePlayerWeapon& w,int)noexcept{return CSOL_IsJanus1(w);},
 [](const CBasePlayerWeapon& w,int)noexcept{return CSOL_Janus1DeploymentComplete(w);}};}
bool CSOL_DeliverJanus1(CBasePlayer& p){return CSOL_DeliverAdaptedGun(p,CSOL_Janus1PurchaseAdapter());}

// The producer below is the project adapter approved by the owner on2026-12-04.
// The original producer was not recovered; do not label it an exact reconstruction.
bool CJanus1Rocket::Current(const EHANDLE& self,const CSOLScenarioSdkScope& scope)const{
 if(self.Get<CJanus1Rocket>()!=this||!scope.Current()||g_pGameRules!=rules||(pev->flags&FL_KILLME))return false;
 if(runtime&&(runtime->Closing()||!runtime->session||runtime->session->Map().RoundGeneration()!=round))return false;
 return !access||(scope.EntityAccess()==access&&access->Allowed());
}
void CJanus1Rocket::Spawn(){pev->classname=MAKE_STRING(j::RocketClassname);pev->movetype=MOVETYPE_BOUNCE;pev->solid=SOLID_BBOX;pev->gravity=j::Gravity;
 const EHANDLE self(this);CSOLScenarioSdkScope scope;
 SET_MODEL(edict(),j::RocketModel);if(!Current(self,scope))return;
 UTIL_SetSize(pev,g_vecZero,g_vecZero);if(!Current(self,scope))return;
 UTIL_SetOrigin(pev,pev->origin);if(!Current(self,scope))return;
 SetTouch(&CJanus1Rocket::Impact);SetThink(&CJanus1Rocket::Ignite);pev->nextthink=float(double(gpGlobals->time)+.1);}
void CJanus1Rocket::Ignite(){const EHANDLE self(this);CSOLScenarioSdkScope scope;if(!Current(self,scope)){if(self.Get<CBaseEntity>()==this&&scope.Current())UTIL_Remove(this);return;}
 MESSAGE_BEGIN(MSG_BROADCAST,SVC_TEMPENTITY);WRITE_BYTE(TE_BEAMFOLLOW);WRITE_SHORT(entindex());WRITE_SHORT(trailModel);
 WRITE_BYTE(10);WRITE_BYTE(5);WRITE_BYTE(224);WRITE_BYTE(224);WRITE_BYTE(255);WRITE_BYTE(255);MESSAGE_END();
 if(!Current(self,scope))return;SetThink(&CJanus1Rocket::Follow);Follow();}
void CJanus1Rocket::Follow(){const EHANDLE self(this);CSOLScenarioSdkScope scope;if(!Current(self,scope)){if(self.Get<CBaseEntity>()==this&&scope.Current())UTIL_Remove(this);return;}
 const Vector angles=UTIL_VecToAngles(pev->velocity);if(!Current(self,scope))return;pev->angles=angles;
 auto* player=owner.Get<CBasePlayer>();if(!player||player->has_disconnected||player->m_iNumSpawns!=spawn){UTIL_Remove(this);return;}pev->nextthink=float(double(gpGlobals->time)+.1);}
void CJanus1Rocket::Impact(CBaseEntity* other){
 if(exploded||other==owner.Get<CBasePlayer>())return;const EHANDLE self(this);CSOLScenarioSdkScope scope;if(!Current(self,scope))return;
 const Vector direction = pev->velocity.Normalize();
 exploded=true;SetTouch(nullptr);SetThink(nullptr);pev->solid=SOLID_NOT;pev->effects|=EF_NODRAW;pev->velocity=g_vecZero;
 const EHANDLE contact(other);
 auto* contactMonster=dynamic_cast<CCSOLScenarioMonster*>(other);
 auto* contactPool=contactMonster?contactMonster->Pool():nullptr;
 const auto contactGeneration=contactPool?contactPool->Generation():0,contactLease=contactPool?contactPool->Lease(*contactMonster):0;
 const auto contactSlot=contactMonster?contactMonster->Slot():0;
 const auto contactCurrent=[&]{return contact.Get<CBaseEntity>()==other&&(!contactMonster||
  (contactPool&&contactPool->Generation()==contactGeneration&&contactPool->At(contactSlot)==contactMonster&&contactPool->Lease(*contactMonster)==contactLease));};
 const Vector center=pev->origin;const float damage=pev->dmg,range=radius;auto* attacker=owner.Get<CBasePlayer>();
 if(!attacker||attacker->has_disconnected||attacker->m_iNumSpawns!=spawn){UTIL_Remove(this);return;}
 const EHANDLE attackerHandle(attacker);bool damaged{};
 const auto valid=[&]{return Current(self,scope)&&attackerHandle.Get<CBasePlayer>()==attacker&&!attacker->has_disconnected&&attacker->m_iNumSpawns==spawn;};
 for(int effect=0;effect<2;++effect){Vector point=center;if(!effect)point.z+=20.f;else{point.x+=RANDOM_FLOAT(-64,64);if(!valid())return;point.y+=RANDOM_FLOAT(-64,64);if(!valid())return;point.z+=RANDOM_FLOAT(30,35);if(!valid())return;}
  MESSAGE_BEGIN(MSG_BROADCAST,SVC_TEMPENTITY);WRITE_BYTE(TE_EXPLOSION);WRITE_COORD(point.x);WRITE_COORD(point.y);WRITE_COORD(point.z);
  WRITE_SHORT(effect?secondBlastModel:blastModel);WRITE_BYTE(effect?30:25);WRITE_BYTE(30);WRITE_BYTE(TE_EXPLFLAG_NOSOUND);MESSAGE_END();if(!valid())return;}
 EMIT_SOUND_DYN(edict(),CHAN_VOICE,j::ExplosionSound,1,.8f,0,100);if(!valid())return;
 const CSOLAmmoEnchantShot shot(attacker, launchPoint, enchant);
 if (contactCurrent())
 {
     TraceResult impact{};
     impact.vecEndPos = center;
     impact.pHit = other ? other->edict() : nullptr;
     shot.Trace(other, damage, direction, &impact);
     if (!valid()) return;
 }
 // A single broad-phase pass. Each target is borrowed only until its damage
 // callback; a recycled monster pool lease cannot count as the previous hit.
 edict_t* cursor{};
 while((cursor=FIND_ENTITY_IN_SPHERE(cursor,center,range))!=nullptr&&!FNullEnt(cursor)){
  if(!valid())return;auto* target=CBaseEntity::Instance(cursor);if(!target||target==this||target->pev->takedamage==DAMAGE_NO)continue;
  const EHANDLE life(target);auto* monster=dynamic_cast<CCSOLScenarioMonster*>(target);auto* pool=monster?monster->Pool():nullptr;
  const auto generation=pool?pool->Generation():0,lease=pool?pool->Lease(*monster):0;const auto slot=monster?monster->Slot():0;
  const auto targetCurrent=[&]{return life.Get<CBaseEntity>()==target&&(!monster||(pool&&pool->Generation()==generation&&pool->At(slot)==monster&&pool->Lease(*monster)==lease));};
  auto* player=dynamic_cast<CBasePlayer*>(target);if(player&&player!=attacker&&player->m_iTeam==attacker->m_iTeam)continue;
  const Vector spot=target->BodyTarget(center);if(!valid())return;if(!targetCurrent())continue;
  const float distance=(target->pev->origin-(center+Vector(0,0,1))).Length();if(distance>range)continue;
  TraceResult trace{};UTIL_TraceLine(center,spot,dont_ignore_monsters,edict(),&trace);
  if(!valid())return;if(!targetCurrent())continue;if(trace.flFraction<1&&trace.pHit!=cursor)continue;
  const float amount=(damage-distance*(damage/range))*(target==attacker?j::SelfDamage:1.f);if(!(amount>0))continue;
  const float health=target->pev->health,armor=target->pev->armorvalue;
  target->TakeDamage(pev,attacker->pev,amount,DMG_BLAST);if(!valid())return;
  if(!targetCurrent())continue;
  if(target!=attacker&&(target->pev->health<health||target->pev->armorvalue<armor))damaged=true;
 }
 // MP11093148..110931CB adds a two-point direct hit after the blast.
 if(auto* target=contact.Get<CBaseEntity>();target&&contactCurrent()&&target!=attacker&&target->pev->takedamage!=DAMAGE_NO){
  auto* monster=dynamic_cast<CCSOLScenarioMonster*>(target);
  auto* player=dynamic_cast<CBasePlayer*>(target);
  if(monster||(player&&player->m_iTeam!=attacker->m_iTeam)){
   auto* pool=monster?monster->Pool():nullptr;
   const auto generation=pool?pool->Generation():0,lease=pool?pool->Lease(*monster):0;
   const auto slot=monster?monster->Slot():0;
   const float health=target->pev->health,armor=target->pev->armorvalue;
   target->TakeDamage(pev,attacker->pev,2.f,DMG_GENERIC);if(!valid())return;
   if(contact.Get<CBaseEntity>()==target&&(!monster||(pool&&pool->Generation()==generation&&pool->At(slot)==monster&&pool->Lease(*monster)==lease))&&
      (target->pev->health<health||target->pev->armorvalue<armor))damaged=true;
  }
 }
 if(damaged&&launchMode==int(j::Mode::Normal))if(auto* item=weapon.Get<CBasePlayerWeapon>();item&&CSOL_IsJanus1(*item)&&item->m_pPlayer==attacker&&item->pev->owner==attacker->edict())static_cast<CJanus1*>(item)->CountHit();
 if(valid())UTIL_Remove(this);
}
