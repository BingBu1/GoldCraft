// SPDX-License-Identifier: GPL-3.0-or-later
#include "../csol-human-kick-damage/world_fixture.hpp"
#include "../../native/csol/server/scenario/monsters/scenario_monster_factory.h"
#include "../../native/csol/server/weapons/wpn_janus1.cpp"
namespace janus_combat {
using namespace kick_world_test;unsigned checks{},failures{},shots{};
void Check(bool v,const char* label){++checks;if(!v){++failures;std::cerr<<"FAIL "<<label<<'\n';}}
void Resources(std::map<std::string,std::string>& files){files["resource/item.csv"]+="598,janus1,janus1,Equipment,1,228\r\n";}
void Animation(IReGameHook_CBasePlayer_SetAnimation*,CBasePlayer*,PLAYER_ANIM){}
void Run(){
 WorldFixture f(Resources);auto& e=f.e;auto& p=f.Player();p.pev->flags=FL_CLIENT|FL_ONGROUND;p.pev->view_ofs={};p.pev->velocity={};
 auto* ed=e.Reserve(e.nextEntity++,j::Classname);auto* w=GetClassPtr<CCSPlayerWeapon>(reinterpret_cast<CJanus1*>(&ed->v));
 w->m_pPlayer=&p;w->pev->owner=p.edict();w->m_iId=j::Id;w->Store({j::Mode::Normal,5});p.m_pActiveItem=w;p.m_rgpPlayerItems[PISTOL_SLOT]=w;w->Precache();
 ItemInfo info{};w->GetItemInfo(&info);Require(CSOL_RegisterItemInfo(info),"actual JANUS registration");Require(f.session->Weapons()->SetItemIdentity(*w,j::ItemId),"actual item598 mapping");
 Require(f.runtime->gameplay->Factory().Spawn(TERRORIST,1,1,1)==CSOLMonsterSpawnResult::Spawned,"actual monster factory");
 CCSOLScenarioMonster* target{};for(std::size_t i=0;i<CCSOLMonsterPool::Capacity;++i)if(auto* m=f.session->Monsters().At(i);m&&f.session->Monsters().Borrowed(*m)){target=m;break;}
 Require(target,"actual pooled monster");target->pev->origin=p.pev->origin+Vector(40,0,0);target->pev->health=target->pev->max_health=5000;target->pev->armorvalue=0;target->pev->waterlevel=0;
 target->pev->absmin=target->pev->origin+target->pev->mins;target->pev->absmax=target->pev->origin+target->pev->maxs;
 e.onTrace=[](edict_t*,TraceResult& tr){tr.flFraction=1;};g_engfuncs.pfnCanSkipPlayer=[](const edict_t*){return 0;};
 g_engfuncs.pfnMakeVectors=[](const float*){gpGlobals->v_forward={1,0,0};gpGlobals->v_right={0,1,0};gpGlobals->v_up={0,0,1};};
 g_engfuncs.pfnPlaybackEvent=[](int,const edict_t*,unsigned short,float,float*,float*,float,float,int,int,int,int){++shots;};
 g_engfuncs.pfnFindEntityInSphere=[](edict_t* from,const float* origin,float radius){
  auto& e=*Engine::self;for(int i=from?Engine::Index(from)+1:1;i<e.nextEntity;++i){auto* ed=e.At(i);if(!ed->free&&ed->v.takedamage!=DAMAGE_NO&&(ed->v.origin-Vector(origin)).Length()<=radius)return ed;}return e.At(0);};
 g_ReGameHookchains.m_CBasePlayer_SetAnimation.registerHook(Animation,192);
 auto Fire=[&](){w->m_flNextPrimaryAttack=0;const int first=e.nextEntity;w->PrimaryAttack();CJanus1Rocket* r{};for(int n=first;n<e.nextEntity;++n)if(auto* rocket=dynamic_cast<CJanus1Rocket*>(CBaseEntity::Instance(e.At(n))))r=rocket;Require(r,"actual native rocket created");return r;};
 for(int n=0;n<5;++n){auto* rocket=Fire();Check(rocket->pev->dmg==120&&rocket->radius==78&&rocket->DamageWeaponId()==228,"original scenario damage/radius/source");rocket->pev->origin=target->pev->origin-Vector(2,0,0);auto health=target->pev->health;
  if(n==0)p.m_pActiveItem=nullptr;rocket->Impact(target);Check(target->pev->health<health&&!CSOL_RulesRejected(),"actual native blast and direct hit leave map playable");Check((rocket->pev->flags&FL_KILLME)&&w->Read().counter==n+1,"one normal rocket counts one successful impact");p.m_pActiveItem=w;}
 Check(w->m_iClip==0,"five normal projectiles use five rounds");w->m_flTimeWeaponIdle=0;w->WeaponIdle();Check(w->Read().mode==j::Mode::Signal,"actual five-hit signal");w->SecondaryAttack();w->m_flNextPrimaryAttack=0;auto* crazy=Fire();Check(crazy->pev->dmg==160&&crazy->radius==118&&w->m_iClip==0,"crazy damage/radius and infinite ammo");
 crazy->pev->origin=target->pev->origin-Vector(2,0,0);crazy->Impact(target);Check(w->Read().counter==0&&!CSOL_RulesRejected(),"crazy impact does not increment normal counter");
 auto state=f.players->Find(EHANDLE(&p));Require(bool(state),"real player attribution state");Check(state->ordinaryMonsterDamage>600,"actual authoritative damage statistics");
 w->Store({j::Mode::Normal,5});p.m_pActiveItem=w;
 e.onTrace=[&](edict_t* skip,TraceResult& tr){if(skip==p.edict()){tr.flFraction=.5f;tr.pHit=target->edict();tr.vecEndPos=target->pev->origin;}else tr.flFraction=1;};
 auto* touching=Fire();Check((touching->pev->flags&FL_KILLME)&&w->Read().counter==1&&w->m_iClip==4,"short obstruction explodes immediately without losing hit count");
 e.onTrace=[](edict_t*,TraceResult& tr){tr.flFraction=1;};
 w->m_iClip=5;w->Holster();p.m_pActiveItem=w;auto* stale=Fire();auto hp=target->pev->health;p.m_iNumSpawns++;stale->pev->origin=target->pev->origin;stale->Impact(target);Check(target->pev->health==hp&&(stale->pev->flags&FL_KILLME),"old owner life cannot damage after respawn");p.m_iNumSpawns--;
 auto* orphan=Fire();orphan->pev->origin=target->pev->origin;w->pev->flags|=FL_KILLME;hp=target->pev->health;orphan->Impact(target);Check(target->pev->health<hp&&!CSOL_RulesRejected(),"removed launcher preserves fixed projectile damage identity");
 w->pev->flags&=~FL_KILLME;w->Store({j::Mode::Normal,5});p.m_pActiveItem=w;target->pev->health=1;
 auto* lethal=Fire();lethal->pev->origin=target->pev->origin;lethal->Impact(target);
 Check(target->pev->health==0&&w->Read().counter==1&&!CSOL_RulesRejected(),"lethal blast still counts actual hit and preserves map");
 Check(state->weaponKills.contains(j::ItemId)&&state->weaponKills.at(j::ItemId)==1,"lethal projectile credits original item598");
 // GoldSrc frees the private block without calling a derived C++ destructor.
 const auto checkFree = [&](CJanus1Rocket& rocket) {
     const std::weak_ptr<const CSOLScenarioEntityAccess> access = rocket.access;
     const std::weak_ptr<CCSOLScenarioRuntime> runtime = rocket.runtime;
     const auto accessOwners = access.use_count();
     const auto runtimeOwners = runtime.use_count();
     Check(accessOwners > 0 && runtimeOwners > 0, "rocket pins the current scenario before entity retirement");
     Engine::FreePrivate(rocket.edict());
     Check(access.use_count() == accessOwners - 1, "engine retirement releases exactly one entity-access owner");
     Check(runtime.use_count() == runtimeOwners - 1, "engine retirement releases exactly one scenario-runtime owner");
 };
 checkFree(*lethal);
 checkFree(*Fire());
 g_ReGameHookchains.m_CBasePlayer_SetAnimation.unregisterHook(Animation);
}
}
int main(){try{janus_combat::Run();std::cout<<"{\"checks\":"<<janus_combat::checks<<",\"failures\":"<<janus_combat::failures<<"}\n";return janus_combat::failures?1:0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}}
