// SPDX-License-Identifier: GPL-3.0-or-later
// Actual ItemPostFrame, actual callbacks; engine input/trace edges are controlled.
#include "../csol-scenario-rules-session/sdk_engine.hpp"
#include "../../native/csol/server/weapons/wpn_chainsaw.cpp"
namespace lifecycle_test {
using sdk_test::Engine;
unsigned checks{},failures{},eventCount{},traceCount{},playerAnimations{},hookCalls{};
std::function<void()> boundary;
int edge{};
std::map<std::string,std::pair<cvar_t*,std::string>> registrations;
void Check(bool v,const char* t){++checks;if(!v){++failures;std::cerr<<"FAIL "<<t<<'\n';}}
void Animation(IReGameHook_CBasePlayer_SetAnimation*,CBasePlayer*,PLAYER_ANIM)
{++playerAnimations;if((edge==0||edge==1||edge==3)&&boundary){++hookCalls;boundary();}}
void WeaponAnimation(IReGameHook_CBasePlayerWeapon_SendWeaponAnim* next,CBasePlayerWeapon* w,int a,int s)
{next->callNext(w,a,s);if((edge==2||edge==6)&&boundary){++hookCalls;boundary();}}
BOOL Reload(IReGameHook_CBasePlayerWeapon_DefaultReload* next,CBasePlayerWeapon* w,int c,int a,float d)
{if(edge==5){if(boundary){++hookCalls;boundary();}return TRUE;}return next->callNext(w,c,a,d);}
CBasePlayer* Player(Engine& e)
{
 auto* ed=e.Reserve(1,"player");auto* p=GetClassPtr<CCSPlayer>(reinterpret_cast<CBasePlayer*>(&ed->v));
 p->pev->flags=FL_CLIENT|FL_ONGROUND;p->pev->health=100;p->pev->deadflag=DEAD_NO;
 p->m_iTeam=CT;p->m_iJoiningState=JOINED;p->m_iNumSpawns=1;p->has_disconnected=false;
 p->m_bCanShoot=true;p->CSPlayer()->m_bCanShootOverride=true;p->m_iFOV=90;p->pev->fov=90;
 return p;
}
void Prepare(Engine& e)
{
 for(const auto& [name,value]:registrations){e.Var(name.c_str()).registered=value.first;e.Set(name.c_str(),value.second.c_str());}
 e.Prepare("0");g_pGameRules=InstallGameRules();sdk_test::Require(g_pGameRules&&!CSOL_RulesRejected(),"actual native rules");
 e.onTrace=[](edict_t*,TraceResult& hit){++traceCount;hit.flFraction=1;};
 g_engfuncs.pfnMakeVectors=[](const float*){
  gpGlobals->v_forward={1,0,0};gpGlobals->v_right={0,-1,0};gpGlobals->v_up={0,0,1};
  if(edge==4&&boundary){++hookCalls;boundary();}};
 g_engfuncs.pfnTraceHull=[](const float*,const float* end,int,int,edict_t*,TraceResult* hit){
  ++traceCount;*hit={};hit->flFraction=1;hit->vecEndPos=Vector(end);};
 g_engfuncs.pfnFindEntityInSphere=[](edict_t*,const float*,float)->edict_t*{return nullptr;};
 g_engfuncs.pfnTraceTexture=[](edict_t*,const float*,const float*)->const char*{return nullptr;};
 g_engfuncs.pfnCanSkipPlayer=[](const edict_t*){return 0;};
 g_engfuncs.pfnPlaybackEvent=[](int,const edict_t*,unsigned short,float,float*,float*,float,float,int,int,int,int){++eventCount;};
 g_ReGameHookchains.m_CBasePlayer_SetAnimation.registerHook(Animation,192);
 g_ReGameHookchains.m_CBasePlayerWeapon_SendWeaponAnim.registerHook(WeaponAnimation,192);
 g_ReGameHookchains.m_CBasePlayerWeapon_DefaultReload.registerHook(Reload,192);
}
void Unhook()
{
 boundary={};
 g_ReGameHookchains.m_CBasePlayer_SetAnimation.unregisterHook(Animation);
 g_ReGameHookchains.m_CBasePlayerWeapon_SendWeaponAnim.unregisterHook(WeaponAnimation);
 g_ReGameHookchains.m_CBasePlayerWeapon_DefaultReload.unregisterHook(Reload);
}
void SaveRegistrations(Engine& e)
{e.Clear();for(const auto& [name,value]:e.cvars)if(value.registered)registrations[name]={value.registered,value.text};}
void One(int phase,int mutation)
{
 auto storage=std::make_unique<Engine>();auto& e=*storage;edge=phase;boundary={};Prepare(e);
 auto* p=Player(e);auto* ed=e.Reserve(40,saw::Classname);
 auto* w=GetClassPtr<CCSPlayerWeapon>(reinterpret_cast<CChainsaw*>(&ed->v));
 w->m_iId=193;w->m_pPlayer=p;w->pev->owner=p->edict();p->m_pActiveItem=w;
 p->m_rgpPlayerItems[PRIMARY_WEAPON_SLOT]=w;w->m_iPrimaryAmmoType=1;w->m_iClip=10;p->m_rgAmmo[1]=100;
 ItemInfo info{};w->GetItemInfo(&info);sdk_test::Require(CSOL_RegisterItemInfo(info),"actual chainsaw info");
 w->Precache();stopMessage=REG_USER_MSG(saw::StopMessage,1);
 const EHANDLE owner(p),weapon(w);auto* rules=g_pGameRules;
 if(phase==3||phase==4){w->PrimaryAttack();Check(w->m_iClip==10,"running case starts from real startup");}
 w->m_flNextPrimaryAttack=w->m_flNextSecondaryAttack=0;w->m_flTimeWeaponIdle=99;p->m_flNextAttack=0;
 if(phase==0||phase==1)p->pev->button=IN_ATTACK2;
 else if(phase==5||phase==6){p->pev->button=IN_RELOAD;w->m_flNextPrimaryAttack=-1;w->m_iShotsFired=17;w->m_bDelayFire=true;}
 else p->pev->button=IN_ATTACK;
 if(phase==1){p->m_bOwnsShield=true;w->m_fInReload=TRUE;}
 const auto beforeEvents=eventCount,beforeTraces=traceCount,beforeAnimations=playerAnimations,beforeCalls=hookCalls;
 boundary=[&]{
  // Set sentinels before any immediate release; later test reads use EHANDLE.
  p->m_flNextAttack=77;w->m_flNextPrimaryAttack=w->m_flNextSecondaryAttack=99;
  switch(mutation){
   case 0:p->m_pActiveItem=nullptr;break;
   case 1:p->m_pActiveItem=nullptr;p->m_rgpPlayerItems[PRIMARY_WEAPON_SLOT]=nullptr;Engine::Remove(w->edict());break;
   case 2:Engine::Remove(p->edict());break;
   case 3:p->pev->health=0;p->pev->deadflag=DEAD_DEAD;break;
   case 4:++p->m_iNumSpawns;break;
   case 5:p->has_disconnected=true;break;
   case 6:g_pGameRules=nullptr;break;
  }
 };
 w->ItemPostFrame();boundary={};
 Check(hookCalls==beforeCalls+1,"selected native callback executed exactly once");
 if(auto* live=owner.Get<CBasePlayer>()){
  Check(live->m_flNextAttack==77,"retired ItemPostFrame preserves callback owner clocks");
  if(phase<=1)Check((live->pev->button&IN_ATTACK2)!=0,"retired SecondaryAttack cannot clear the new selection input");}
 if(auto* live=weapon.Get<CBasePlayerWeapon>()){
  Check(live->m_flNextPrimaryAttack==99&&live->m_flNextSecondaryAttack==99,"callback clocks survive native tail cancellation");
  if(phase==1)Check(live->m_fInReload,"shield cancellation does not clear callback reload state");
  if(phase==2)Check(live->m_iClip==10,"cancelled startup consumes no fuel");
  if(phase==3||phase==4)Check(live->m_iClip==9,"running cancellation retains the already consumed fuel");
  if(phase==5||phase==6)Check(live->m_iShotsFired==17&&live->m_bDelayFire&&!live->m_fInReload,
      "cancelled manual reload does not commit later weapon state");}
 Check(eventCount==beforeEvents,"cancelled callbacks suppress later weapon events");
 if(phase==3||phase==4)Check(traceCount==beforeTraces,"cancelled primary callback cannot enter target trace");
 if(phase==5||phase==6)Check(playerAnimations==beforeAnimations,"cancelled DefaultReload cannot play player reload animation");
 if(mutation==1)Check(!weapon.Get(),"actual SDK weapon private allocation was released");
 if(mutation==2)Check(!owner.Get(),"actual SDK owner private allocation was released");
 g_pGameRules=rules;Unhook();SaveRegistrations(e);
}
void OrdinaryAndBalrog()
{
 for(const char* classname:{"weapon_m4a1","weapon_balrog3"}){
  auto storage=std::make_unique<Engine>();auto& e=*storage;edge=-1;boundary={};Prepare(e);auto* p=Player(e);
  auto* ed=Engine::Create(Engine::String(classname));auto* w=dynamic_cast<CBasePlayerWeapon*>(CBaseEntity::Instance(ed));
  sdk_test::Require(w,"actual stock/Balrog factory");w->m_iId=std::strcmp(classname,"weapon_m4a1")?195:WEAPON_M4A1;
  w->m_pPlayer=p;w->pev->owner=p->edict();p->m_pActiveItem=w;p->m_rgpPlayerItems[PRIMARY_WEAPON_SLOT]=w;
  ItemInfo info{};w->GetItemInfo(&info);if(w->m_iId<32)CBasePlayerItem::m_ItemInfoArray[w->m_iId]=info;else CSOL_RegisterItemInfo(info);
  w->m_iPrimaryAmmoType=1;w->m_iClip=30;p->m_rgAmmo[1]=90;
  if(w->m_iId==WEAPON_M4A1){
   Check(CSOL_Skull3CallWeapon(w)==nullptr,"stock weapon retains the native empty guard");
   p->pev->button=IN_ATTACK;w->ItemPostFrame();
   Check(w->m_iClip==29&&p->m_pActiveItem==w,"ordinary M4 primary still fires through ItemPostFrame");
  }else{
   Check(CSOL_Skull3CallWeapon(w)==w,"actual Balrog identity keeps the shared lifecycle guard");
   p->pev->button=IN_ATTACK2;w->ItemPostFrame();
   Check(p->m_iFOV==65&&!(p->pev->button&IN_ATTACK2),"normal Balrog secondary preserves zoom and input commit");
   w->m_flNextSecondaryAttack=0;p->pev->button=IN_ATTACK2;
   e.onSound=[&](auto*,const char*){p->m_pActiveItem=nullptr;};w->ItemPostFrame();
   Check(!p->m_pActiveItem&&(p->pev->button&IN_ATTACK2),"Balrog callback switch preserves replacement input");
  }
  Unhook();SaveRegistrations(e);
 }
}
}
int main(){try{for(int edge=0;edge<7;++edge)for(int mutation=0;mutation<7;++mutation)lifecycle_test::One(edge,mutation);
 lifecycle_test::OrdinaryAndBalrog();std::cout<<"{\"checks\":"<<lifecycle_test::checks<<",\"failures\":"<<lifecycle_test::failures<<"}\n";return lifecycle_test::failures?1:0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}}
