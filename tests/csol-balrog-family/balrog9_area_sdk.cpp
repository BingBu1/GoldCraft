// SPDX-License-Identifier: GPL-3.0-or-later
// Real scenario owner, actual pooled monsters and actual B9 WeaponIdle/TakeDamage.
#include "../csol-human-kick-damage/world_fixture.hpp"
#include "../../native/csol/server/weapons/wpn_balrog9.cpp"
#include <cmath>
namespace {
using namespace kick_world_test;
unsigned areaChecks{},areaFailures{};
void AssertArea(bool value,const char* text){++areaChecks;if(!value){++areaFailures;std::cerr<<"FAIL "<<text<<'\n';}}
std::vector<edict_t*> sphere;
std::vector<int> bytes,shorts;
std::vector<float> coords;
Vector queried{};float queriedRadius{};
void Resources(std::map<std::string,std::string>& files)
{
 files["resource/item.csv"]+="504,balrog9,balrog9,Equipment,11,4017\r\n689,balrog9b,balrog9b,Equipment,11,4029\r\n";
}
void Run()
{
 for(int id:{1020,1021})for(int phase:{3,4})for(bool lethal:{false,true})
 {
  WorldFixture f(Resources);auto& e=f.e;auto& p=f.Player();
  p.pev->flags=FL_CLIENT|FL_ONGROUND;p.pev->view_ofs={};p.pev->origin={1000,1000,128};
  std::array<CCSOLScenarioMonster*,3> monsters{};
  for(auto& target:monsters)
  {
   Require(f.runtime->gameplay->Factory().Spawn(TERRORIST,1,1,1)==CSOLMonsterSpawnResult::Spawned,"actual B9 area target factory");
   for(std::size_t slot=0;slot<CCSOLMonsterPool::Capacity;++slot)
   {
    auto* candidate=f.session->Monsters().At(slot);
    if(candidate&&f.session->Monsters().Borrowed(*candidate)&&std::find(monsters.begin(),monsters.end(),candidate)==monsters.end())
    {target=candidate;break;}
   }
   Require(target!=nullptr,"actual target lease");
   target->pev->health=target->pev->max_health=2000;target->pev->armorvalue=0;
   target->pev->origin=p.pev->origin+Vector(40,0,0);target->pev->waterlevel=0;
   target->HostState().lastHitgroup=0;
  }
  const auto* identity=bg::Find(id);auto* ed=e.Reserve(e.nextEntity++,identity->classname.data());
  auto* w=GetClassPtr<CCSPlayerWeapon>(reinterpret_cast<CBalrog9*>(&ed->v));
  w->m_iId=id;w->m_pPlayer=&p;w->pev->owner=p.edict();p.m_pActiveItem=w;
  p.m_rgpPlayerItems[KNIFE_SLOT]=w;w->Precache();
  Require(f.session->Weapons()->SetItemIdentity(*w,identity->itemId),"real instance has exact original item identity");
  w->State({phase,0,2,true});w->m_flTimeWeaponIdle=-1;
  sphere={p.edict(),monsters[0]->edict(),monsters[1]->edict(),monsters[2]->edict()};
  std::sort(sphere.begin(),sphere.end(),[](const edict_t* a,const edict_t* b){return Engine::Index(a)<Engine::Index(b);});
  monsters[1]->pev->waterlevel=lethal?0:3;monsters[2]->pev->takedamage=lethal?DAMAGE_YES:DAMAGE_NO;
  if(lethal)monsters[0]->pev->health=500;
  g_engfuncs.pfnFindEntityInSphere=[](edict_t* previous,const float* center,float radius)->edict_t*{
   queried=Vector(center);queriedRadius=radius;
   const int before=previous?Engine::Index(previous):0;
   for(auto* next:sphere)if(Engine::Index(next)>before)return next;
   return nullptr;
  };
  g_engfuncs.pfnPointContents=[](const float*){return CONTENTS_EMPTY;};
  g_engfuncs.pfnMakeVectors=[](const float*){gpGlobals->v_forward={1,0,0};gpGlobals->v_right={0,-1,0};gpGlobals->v_up={0,0,1};};
  g_engfuncs.pfnTraceHull=[](const float*,const float* end,int,int,edict_t*,TraceResult* out){*out={};out->flFraction=1;out->vecEndPos=Vector(end);};
  e.onTrace=[](edict_t*,TraceResult& out){out.flFraction=1;};
  g_engfuncs.pfnCanSkipPlayer=[](const edict_t*){return 0;};
  bytes.clear();shorts.clear();coords.clear();
  g_engfuncs.pfnWriteByte=[](int value){bytes.push_back(value);};
  g_engfuncs.pfnWriteShort=[](int value){shorts.push_back(value);};
  g_engfuncs.pfnWriteCoord=[](float value){coords.push_back(value);};
  w->WeaponIdle();
  AssertArea(!CSOL_RulesRejected(),"full charge does not reject the real map");
  AssertArea((lethal?monsters[0]->pev->health<=0:monsters[0]->pev->health==1000),"full charge deducts actual scenario1000 via target pipeline");
  AssertArea(monsters[1]->pev->health==(lethal?1000:2000)&&monsters[2]->pev->health==(lethal?1000:2000),"water/solid exclusion or lethal first hit preserves the following two actual targets");
  AssertArea(p.pev->health==100,"area never damages its own attacker");
  AssertArea(queried==p.pev->origin+Vector(40,0,0)&&queriedRadius==60,"original forward40 impact center and radius60");
  AssertArea(w->State().phase==0&&w->m_flTimeWeaponIdle==UTIL_WeaponTimeBase()+1.64f,"full release commits phase and idle only after real target calls");
  const auto state=f.players->Find(EHANDLE(&p));
  // The actual health pipeline clamps each hit to the victim's remaining
  // health (scenario_monster_damage.cpp MP health stage), excluding overkill.
  AssertArea(state&&state->ordinaryMonsterDamage==(lethal?2500:1000)&&state->monsterDamageHits==(lethal?3:1),"actual player damage statistics attribute each victim once without overkill");
  int item{};csol::scenario::ConfigError error;
  AssertArea(f.session->Weapons()->Item(p,id,item,error)&&item==identity->itemId,"original item identity remains bound after full charge");
 }
}
}
int main(){try{Run();std::cout<<"{\"areaChecks\":"<<areaChecks<<",\"areaFailures\":"<<areaFailures<<"}\n";return areaFailures?1:0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}}
