// SPDX-License-Identifier: GPL-3.0-or-later
// Actual B7 Precache/Primary/Reload. The mode condition and engine edges are
// explicit fixtures; this is not a complete installed scenario session.
#include "../csol-scenario-rules-session/sdk_engine.hpp"
#define CSOL_BalrogPlayerConditions Balrog7FixtureConditions
#include "../../native/csol/server/weapons/wpn_balrog7.cpp"
#undef CSOL_BalrogPlayerConditions
std::optional<csol::balrog::PlayerConditions> Balrog7FixtureConditions()
{return csol::balrog::PlayerConditions{false,true};}
namespace {
using sdk_test::Engine;
unsigned checks{},failures{},animations{},reloadCalls{},eventCalls{};
bool reloadAccepted=true,randomHigh{},recordReset{};
unsigned randomCalls{};
std::vector<int> explosionModels;
int currentMessage{};
void Check(bool good,const char* name){++checks;if(!good){++failures;std::cerr<<"FAIL "<<name<<'\n';}}
void SetAnimation(IReGameHook_CBasePlayer_SetAnimation*,CBasePlayer*,PLAYER_ANIM){++animations;}
BOOL DefaultReload(IReGameHook_CBasePlayerWeapon_DefaultReload*,CBasePlayerWeapon*,int,int,float){++reloadCalls;return reloadAccepted;}
CBasePlayer& Player(Engine& e)
{
 auto* ed=e.Reserve(1,"player");auto* p=GetClassPtr<CCSPlayer>(reinterpret_cast<CBasePlayer*>(&ed->v));
 ed->v.flags=FL_CLIENT|FL_ONGROUND;ed->v.health=100;ed->v.deadflag=DEAD_NO;
 p->m_iTeam=CT;p->m_iJoiningState=JOINED;p->m_iNumSpawns=1;p->has_disconnected=false;
 return *p;
}
void SetCharge(CBalrog7& gun,int shots,int threshold,bool armed)
{
 goldcraft::inventory::Snapshot snapshot;
 const std::array<int,6> state{0,0,1,shots,threshold,armed};
 snapshot.kind=172;snapshot.bytes=sizeof(state);std::memcpy(snapshot.data.data(),state.data(),sizeof(state));
 Check(gun.RestoreInventorySnapshot(snapshot),"real inventory rollback restores source charge state");
}
void Run(Engine& e)
{
 e.Prepare("0");g_pGameRules=InstallGameRules();sdk_test::Require(g_pGameRules&&!CSOL_RulesRejected(),"real native SDK rules");
 auto& p=Player(e);p.m_iFOV=90;p.pev->fov=90;
 g_ReGameHookchains.m_CBasePlayer_SetAnimation.registerHook(SetAnimation,192);
 g_ReGameHookchains.m_CBasePlayerWeapon_DefaultReload.registerHook(DefaultReload,192);
 g_engfuncs.pfnRandomLong=[](int32 low,int32 high)->int32{
  if(recordReset){Check(low==7&&high==11,"actual reset requests inclusive original threshold");++randomCalls;}
  return randomHigh?high:low;};
 g_engfuncs.pfnMakeVectors=[](const float*){gpGlobals->v_forward=Vector(1,0,0);gpGlobals->v_right=Vector(0,-1,0);gpGlobals->v_up=Vector(0,0,1);};
 g_engfuncs.pfnPlaybackEvent=[](int,const edict_t*,unsigned short,float,float*,float*,float,float,int,int,int,int){++eventCalls;};
 g_engfuncs.pfnMessageBegin=[](int,int id,const float*,edict_t*){currentMessage=id;};
 g_engfuncs.pfnMessageEnd=[](){currentMessage=0;};
 g_engfuncs.pfnWriteShort=[](int n){if(currentMessage==SVC_TEMPENTITY)explosionModels.push_back(n);};
 e.onTrace=[](edict_t*,TraceResult&){};
 for(int id:{172,242})
 {
  auto* ed=e.Reserve(id==172?8:9,id==172?"weapon_balrog7":"weapon_balrog7b");
  auto* weapon=GetClassPtr<CCSPlayerWeapon>(reinterpret_cast<CBalrog7*>(&ed->v));
  weapon->m_pPlayer=&p;weapon->pev->owner=p.edict();p.m_pActiveItem=weapon;
  // The actual Spawn calls Precache before assigning m_iId.
  weapon->m_iId=0;weapon->Precache();weapon->m_iId=id;weapon->m_iPrimaryAmmoType=1;
  p.m_rgAmmo[1]=240;weapon->m_iClip=120;
  Check(CSOL_IsBalrog7(*weapon),"exact base and B identity is registered");
  SetCharge(*weapon,0,7,true);explosionModels.clear();const auto priorEvents=eventCalls;
  weapon->PrimaryAttack();
  const char* sprite=id==172?"sprites/eexplo.spr":"sprites/ef_hwater.spr";
  Check(explosionModels.size()==1&&explosionModels[0]==e.models.at(sprite),"actual charged TE uses original base or blue explosion model");
  Check(weapon->m_iClip==119&&eventCalls==priorEvents+1,"charged Primary consumes one round and emits one original event");
  for(bool high:{false,true}) for(bool success:{false,true})
  {
   SetCharge(*weapon,3,9,true);weapon->m_iClip=20;reloadAccepted=success;randomHigh=high;
   const auto priorRandom=randomCalls;
   const auto priorAnimations=animations;recordReset=true;weapon->Reload();recordReset=false;weapon_data_t data{};weapon->Pack(data);
   Check((data.m_iWeaponState&2)==(success?0:2),"failed reload preserves armed state; accepted reload clears it");
   Check(data.m_fInZoom==(success?((high?11:7)<<4):((9<<4)|3)),"accepted reload resets charge and redraws original inclusive threshold");
   Check(randomCalls==priorRandom+(success?1u:0u),"failed reload consumes no threshold RNG");
   Check(animations==priorAnimations+(success?1u:0u),"accepted reload sets player animation once");
  }
 }
 g_ReGameHookchains.m_CBasePlayer_SetAnimation.unregisterHook(SetAnimation);
 g_ReGameHookchains.m_CBasePlayerWeapon_DefaultReload.unregisterHook(DefaultReload);
}
}
int main(){try{auto e=std::make_unique<Engine>();Run(*e);std::cout<<"{\"checks\":"<<checks<<",\"failures\":"<<failures<<"}\n";return failures?1:0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}}
