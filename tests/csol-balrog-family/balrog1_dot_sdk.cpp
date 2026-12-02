// SPDX-License-Identifier: GPL-3.0-or-later
// Real B1 primary -> pooled monster effect record -> actual DOT consumer.
#include "../csol-human-kick-damage/world_fixture.hpp"
#include "../../native/csol/server/weapons/wpn_balrog1.cpp"
#include "../../native/csol/server/scenario/monsters/scenario_monster_factory.h"
namespace {
using namespace kick_world_test;
unsigned dotChecks{},dotFailures{},traceCalls{};
edict_t* queryTarget{};
void AssertDot(bool value,const char* text){++dotChecks;if(!value){++dotFailures;std::cerr<<"FAIL "<<text<<'\n';}}
void Resources(std::map<std::string,std::string>& files)
{
 files["resource/item.csv"]+="517,balrog1,balrog1,Equipment,1,191\r\n685,balrog1b,balrog1b,Equipment,1,244\r\n";
}
void Run()
{
 for(int id:{191,244})
 {
  WorldFixture f(Resources);auto& e=f.e;auto& p=f.Player();
  p.pev->flags=FL_CLIENT|FL_ONGROUND;p.pev->view_ofs={};p.pev->origin={1000,1000,128};
  Require(f.runtime->gameplay->Factory().Spawn(TERRORIST,1,1,1)==CSOLMonsterSpawnResult::Spawned,"actual B1 poison target factory");
  CCSOLScenarioMonster* target{};
  for(std::size_t slot=0;slot<CCSOLMonsterPool::Capacity;++slot)
   if(auto* m=f.session->Monsters().At(slot);m&&f.session->Monsters().Borrowed(*m)){target=m;break;}
  Require(target!=nullptr,"actual poison target lease");
  target->pev->health=target->pev->max_health=1000;target->pev->armorvalue=0;target->pev->waterlevel=0;
  target->pev->origin=p.pev->origin+Vector(40,0,0);target->HostState().lastHitgroup=0;
  const auto* identity=gun::Find(id);auto* ed=e.Reserve(e.nextEntity++,identity->classname.data());
  auto* w=GetClassPtr<CCSPlayerWeapon>(reinterpret_cast<CBalrog1*>(&ed->v));
  w->m_iId=id;w->m_pPlayer=&p;w->pev->owner=p.edict();p.m_pActiveItem=w;
  p.m_rgpPlayerItems[PISTOL_SLOT]=w;w->m_iPrimaryAmmoType=1;w->m_iClip=10;p.m_rgAmmo[1]=50;
  w->m_iWeaponState=2;w->m_flAccuracy=.95f;w->Precache();
  Require(f.session->Weapons()->SetItemIdentity(*w,id==191?517:685),"real pistol binds its original directory item");
  queryTarget=target->edict();traceCalls=0;
  g_engfuncs.pfnFindEntityInSphere=[](edict_t* previous,const float*,float)->edict_t*{return previous?nullptr:queryTarget;};
  g_engfuncs.pfnPointContents=[](const float*){return CONTENTS_EMPTY;};
  g_engfuncs.pfnMakeVectors=[](const float*){gpGlobals->v_forward={1,0,0};gpGlobals->v_right={0,-1,0};gpGlobals->v_up={0,0,1};};
  e.onTrace=[](edict_t*,TraceResult& out){if(!traceCalls++){out.flFraction=.5f;out.pHit=nullptr;out.vecEndPos={1040,1000,128};}else out.flFraction=1;};
  g_engfuncs.pfnCanSkipPlayer=[](const edict_t*){return 0;};
  g_engfuncs.pfnPlaybackEvent=[](int,const edict_t*,unsigned short,float,float*,float*,float,float,int,int,int,int){};
  w->PrimaryAttack();
  Require(!CSOL_RulesRejected(),"BCS primary preserves real playable rules");
  auto effects=target->DamageEffects();Require(bool(effects),"real target owns DOT records");
  const auto& record=effects->At(1);
  AssertDot(record.count==10&&record.damage==85&&record.sourceId==id&&record.source.Get<CBaseEntity>()==&p,"BCS installs exact source,85 damage and10 ticks");
  AssertDot(target->pev->health==1000&&w->m_iClip==9,"poison installs before later ticks and consumes one round");
  // Hold another item while the source pistol remains carried.
  p.m_pActiveItem=nullptr;
  CSOLMonsterSpawnCall call(f.session->Map(),f.session->Monsters(),f.runtime->gameplay->Deaths().Requests(),*target,target->Behavior());
  const CSOLMonsterEffectGuard guard{[](const void* value){return static_cast<const CSOLMonsterSpawnCall*>(value)->Current();},&call};
  for(int tick=1;tick<=10;++tick)
  {
   e.globals.time=100.f+tick;csol::scenario::ConfigError error;
   Require(effects->Tick(call,guard,error),error.message.c_str());
   AssertDot(!CSOL_RulesRejected(),"delayed poison retains valid original weapon source after switching");
   AssertDot(target->pev->health==1000.f-85.f*tick,"actual DOT consumer deducts85 per tick");
  }
  AssertDot(effects->At(1).count==0,"last tick clears its source record");
  const auto state=f.players->Find(EHANDLE(&p));
  AssertDot(state&&state->ordinaryMonsterDamage==850&&state->monsterDamageHits==10,"actual delayed damage credits the original player10 times");
 }
}
}
int main(){try{Run();std::cout<<"{\"checks\":"<<dotChecks<<",\"failures\":"<<dotFailures<<"}\n";return dotFailures?1:0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}}
