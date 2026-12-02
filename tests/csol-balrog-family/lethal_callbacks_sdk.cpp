// SPDX-License-Identifier: GPL-3.0-or-later
// Real ordinary pooled-monster death chain with each compiled Balrog held.
#include "../csol-human-kick-damage/world_fixture.hpp"
#include "../../native/csol/server/scenario/monsters/scenario_monster_factory.h"
#include "../../native/csol/server/weapons/wpn_balrog1.h"
#include "../../native/csol/server/weapons/wpn_balrog3.h"
#include "../../native/csol/server/weapons/wpn_balrog5.h"
#include "../../native/csol/server/weapons/wpn_balrog7.h"
#include "../../native/csol/server/weapons/wpn_balrog9.h"
namespace {
using namespace kick_world_test;
struct Identity {const char* name;int id,item,slot;};
constexpr Identity guns[]{
 {"weapon_balrog1",191,517,PISTOL_SLOT},{"weapon_balrog1b",244,685,PISTOL_SLOT},
 {"weapon_balrog3",195,532,PRIMARY_WEAPON_SLOT},{"weapon_balrog3b",245,686,PRIMARY_WEAPON_SLOT},
 {"weapon_balrog5",177,482,PRIMARY_WEAPON_SLOT},{"weapon_balrog5b",243,687,PRIMARY_WEAPON_SLOT},
 {"weapon_balrog7",172,466,PRIMARY_WEAPON_SLOT},{"weapon_balrog7b",242,688,PRIMARY_WEAPON_SLOT},
 {"weapon_balrog9",1020,504,KNIFE_SLOT},{"weapon_balrog9b",1021,689,KNIFE_SLOT}};
unsigned lethalChecks{},lethalFailures{};
void CheckLethal(bool value,const char* text){++lethalChecks;if(!value){++lethalFailures;std::cerr<<"FAIL "<<text<<'\n';}}
void Resources(std::map<std::string,std::string>& files)
{
 for(const auto& gun:guns)
 {
  const std::string model=gun.name+7;
  const int category=gun.slot==KNIFE_SLOT?11:1;
  const int directory=gun.id==1020?4017:gun.id==1021?4029:gun.id;
  files["resource/item.csv"]+=std::to_string(gun.item)+','+model+','+model+",Equipment,"+
    std::to_string(category)+','+std::to_string(directory)+"\r\n";
 }
}
void Run()
{
 for(const auto& gun:guns)for(bool held:{false,true})
 {
  WorldFixture f(Resources);auto& e=f.e;auto& p=f.Player();
  p.pev->flags=FL_CLIENT|FL_ONGROUND;p.pev->origin={1000,1000,128};p.pev->view_ofs={};
  g_engfuncs.pfnCanSkipPlayer=[](const edict_t*){return 0;};
  auto* ed=Engine::Create(Engine::String(gun.name));Require(ed!=nullptr,"actual registered Balrog entity");
  auto* w=dynamic_cast<CBasePlayerWeapon*>(CBaseEntity::Instance(ed));Require(w!=nullptr,"actual compiled weapon factory type");
  w->m_iId=gun.id;w->m_pPlayer=&p;w->pev->owner=p.edict();p.m_rgpPlayerItems[gun.slot]=w;
  p.m_pActiveItem=held?w:nullptr;
  Require(f.session->Weapons()->SetItemIdentity(*w,gun.item),"actual source has correct original item");
  const bool registered=CSOL_IsBalrog1(*w)||CSOL_IsBalrog3(*w)||CSOL_IsBalrog5(*w)||CSOL_IsBalrog7(*w)||CSOL_IsBalrog9(*w);
  CheckLethal(registered,"compiled identity passes its exact Balrog predicate");
  CCSOLScenarioMonster* target{};
  Require(f.runtime->gameplay->Factory().Spawn(TERRORIST,1,1,1)==CSOLMonsterSpawnResult::Spawned,"native ordinary pooled spawn");
  for(std::size_t i=0;i<CCSOLMonsterPool::Capacity;++i)if(auto* m=f.session->Monsters().At(i);m&&f.session->Monsters().Borrowed(*m)){target=m;break;}
  Require(target!=nullptr,"actual live pooled monster");
  target->pev->health=target->pev->max_health=25;target->pev->armorvalue=0;target->pev->waterlevel=0;
  target->pev->origin=p.pev->origin+Vector(40,0,0);target->HostState().lastHitgroup=0;
  const auto state=f.players->Find(EHANDLE(&p));Require(bool(state),"real attacker state");
  target->TakeDamage(p.pev,p.pev,100,DMG_BULLET);
  CheckLethal(!CSOL_RulesRejected(),held?"lethal current weapon callback retains playable rules":"lethal carried source callback retains playable rules");
  CheckLethal(target->pev->health<=0,"native actual damage is lethal");
  CheckLethal(state->ordinaryMonsterDamage==25,"actual statistics clamp overkill");
  CheckLethal(!held || (state->weaponKills.contains(gun.item) && state->weaponKills.at(gun.item)==1),"active original item receives one kill statistic");
  CheckLethal(!f.players->KillPositions().empty(),"native notification reaches kill-position tail");
  CheckLethal(p.pev->health==100&&p.pev->deadflag==DEAD_NO,"attacker remains playable after native kill");
  std::cout<<gun.name<<" held="<<held<<" rejected="<<CSOL_RulesRejected()<<" reason="<<CSOL_RulesRejectionReason()<<'\n';
 }
}
}
int main(){try{Run();std::cout<<"{\"lethalChecks\":"<<lethalChecks<<",\"lethalFailures\":"<<lethalFailures<<"}\n";return lethalFailures?1:0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}}
