// SPDX-License-Identifier: GPL-3.0-or-later
// Actual B1 lifecycle and actual message writer. This native-rules fixture does
// not claim the scenario DOT or client attachment consumer has been exercised.
#include "../csol-scenario-rules-session/sdk_engine.hpp"
#define CSOL_BalrogPlayerConditions Balrog1FixtureConditions
#include "../../native/csol/server/weapons/wpn_balrog1.cpp"
#undef CSOL_BalrogPlayerConditions
#include <limits>
std::optional<csol::balrog::PlayerConditions> Balrog1FixtureConditions()
{return csol::balrog::PlayerConditions{false,true};}
namespace {
using sdk_test::Engine;
unsigned checks{},failures{},anims{},events{},playerAnims{},reloads{};
bool accepted{},invalidateAnimation{};int lastAnimation{},reloadAnimation{},messageDest{},messageId{};
float reloadDuration{};std::vector<int> bytes,shorts;std::vector<float> coords;
std::function<void()> beginHook;
void Check(bool value,const char* label){++checks;if(!value){++failures;std::cerr<<"FAIL "<<label<<'\n';}}
BOOL ReloadHook(IReGameHook_CBasePlayerWeapon_DefaultReload*,CBasePlayerWeapon*,int clip,int animation,float duration)
{Check(clip==10,"original ten-round reload");++reloads;reloadAnimation=animation;reloadDuration=duration;return accepted;}
void PlayerAnimation(IReGameHook_CBasePlayer_SetAnimation*,CBasePlayer*,PLAYER_ANIM){++playerAnims;}
void Run(Engine& e)
{
 e.Prepare("0");g_pGameRules=InstallGameRules();Check(g_pGameRules&&!CSOL_RulesRejected(),"native SDK rules installed");
 auto* pe=e.Reserve(1,"player");auto* p=GetClassPtr<CCSPlayer>(reinterpret_cast<CBasePlayer*>(&pe->v));
 p->pev->flags=FL_CLIENT|FL_ONGROUND;p->pev->health=100;p->pev->deadflag=DEAD_NO;
 p->m_iTeam=CT;p->m_iJoiningState=JOINED;p->m_iNumSpawns=1;p->has_disconnected=false;p->m_iFOV=90;p->pev->fov=90;
 g_engfuncs.pfnMessageBegin=[](int dest,int id,const float*,edict_t*){messageDest=dest;messageId=id;if(id==SVC_WEAPONANIM)++events;if(beginHook)beginHook();};
 g_engfuncs.pfnMessageEnd=[](){};g_engfuncs.pfnWriteByte=[](int value){bytes.push_back(value);};
 g_engfuncs.pfnWriteShort=[](int value){shorts.push_back(value);};g_engfuncs.pfnWriteCoord=[](float value){coords.push_back(value);};
 g_engfuncs.pfnCanSkipPlayer=[](const edict_t*){return 0;};
 g_engfuncs.pfnPlaybackEvent=[](int flags,const edict_t*,unsigned short,float,float*,float*,float,float,int,int,int b1,int){
  ++events;if(flags&FEV_CLIENT){++anims;lastAnimation=b1;if(invalidateAnimation)Engine::self->edicts[1].v.health=0;}};
 g_ReGameHookchains.m_CBasePlayerWeapon_DefaultReload.registerHook(ReloadHook,192);
 g_ReGameHookchains.m_CBasePlayer_SetAnimation.registerHook(PlayerAnimation,192);
 for(int id:{191,244})
 {
  auto* ge=e.Reserve(id==191?8:9,id==191?"weapon_balrog1":"weapon_balrog1b");
  auto* w=GetClassPtr<CCSPlayerWeapon>(reinterpret_cast<CBalrog1*>(&ge->v));w->m_iId=id;w->m_pPlayer=p;w->pev->owner=pe;
  p->m_pActiveItem=w;w->m_iClip=10;w->m_iPrimaryAmmoType=1;p->m_rgAmmo[1]=50;w->Precache();
  Check(CSOL_IsBalrog1(*w)&&w->IsPistol()&&w->iItemSlot()==PISTOL_SLOT,"base/blue exact pistol identity");
  ItemInfo info{};Check(w->GetItemInfo(&info)&&info.iMaxClip==10&&info.iMaxAmmo1==50&&!std::strcmp(info.pszAmmo1,"50bcs"),"independent B1 ammo identity");
  for(bool bcs:{false,true})for(bool success:{false,true})
  {
   w->m_iWeaponState=bcs?2:0;w->m_flAccuracy=.62f;w->m_flLastFire=6.25f;w->m_iShotsFired=3;accepted=success;
   const auto prior=playerAnims;w->Reload();
   Check(reloadAnimation==(bcs?8:4)&&reloadDuration==bg::Balrog1Base.reloadTime,"original ordinary/BCS reload animation and duration");
   Check((w->m_iWeaponState&2)==(success?0:(bcs?2:0)),"failed reload preserves BCS; accepted clears it");
   Check(w->m_flAccuracy==(success?bg::Balrog1Base.accuracyMax:.62f),"reload accuracy reset only after accepted DefaultReload");
   Check(w->m_iShotsFired==3&&w->m_flLastFire==6.25f,"reload preserves original last-fire and semi gate");
   Check(playerAnims==prior+(success?1u:0u),"accepted reload animates owner once");
  }
  for(bool bcs:{false,true})
  {
   w->m_iClip=1;w->m_iWeaponState=bcs?2:0;const auto prior=events;w->SecondaryAttack();
   Check((w->m_iWeaponState&2)==(bcs?0:2),"secondary toggles BCS without consuming ammunition");
   Check(w->m_iClip==1&&events==prior+1,"secondary sends one weapon animation");
   const float expected=UTIL_WeaponTimeBase()+(bcs?1.3f:2.f);
   Check(w->m_flNextPrimaryAttack==expected&&w->m_flNextSecondaryAttack==expected&&w->m_flTimeWeaponIdle==expected,"secondary original shared clocks");
  }
  w->m_iClip=0;w->m_fFireOnEmpty=FALSE;const auto prior=events;w->m_iWeaponState=2;w->SecondaryAttack();
  Check(events==prior&&(w->m_iWeaponState&2),"empty secondary preserves BCS without animation");
  p->m_pActiveItem=nullptr;w->m_flNextPrimaryAttack=81;w->SecondaryAttack();
  Check(events==prior&&w->m_flNextPrimaryAttack==81,"inactive weapon cannot change clocks");p->m_pActiveItem=w;
  w->m_iShotsFired=1234567;w->m_flAccuracy=.7421875f;w->m_flLastFire=6.25f;weapon_data_t data{};w->Pack(data);
  Check(bg::UnpackCount({data.fuser2,data.fuser3})==1234567,"count uses tested signed delta fields");
  Check(bg::UnpackAccuracy({data.m_flPumpTime,data.m_fNextAimBonus})==w->m_flAccuracy,"accuracy preserves all bits independently of reload progress");
  Check(bg::UnpackAccuracy({data.fuser1,data.m_flNextReload})==w->m_flLastFire,"last-fire server bits preserved; clock bridge deliberately not claimed");
 }
 CCSOLScenarioMessages m;bytes.clear();shorts.clear();coords.clear();
 Check(!m.SendBalrog1PoisonAttachment(pe,42,{1,2,3},10,1)&&bytes.empty(),"unregistered attachment fails without writing");
 Check(m.Register(),"actual scenario message registration");
 for(unsigned tag:{0u,0x7fffu,0x8000u,0xffffu,0x12345678u})
 {
  bytes.clear();shorts.clear();coords.clear();Check(m.SendBalrog1PoisonAttachment(pe,42,{-1.125f,2.25f,3.5f},10,tag),"actual original case42 writer");
  Check(messageDest==MSG_ONE&&messageId==e.messages.at("MPToCL"),"reliable per-client original delivery");
  Check(bytes==std::vector<int>{42}&&shorts==std::vector<int>{42,34,100,int(std::bit_cast<std::int16_t>(std::uint16_t(tag)))},"exact target/effect/tenths/low16 tag sequence");
  Check(coords==std::vector<float>{-1.125f,2.25f,3.5f},"local offsets passed to native eighth-unit transport");
 }
 bool nestedResult=true;beginHook=[&]{nestedResult=m.SendBalrog1PoisonAttachment(pe,2,{0,0,0},10,1);};
 bytes.clear();Check(m.SendBalrog1PoisonAttachment(pe,42,{0,0,0},10,1)&&!nestedResult&&bytes==std::vector<int>{42},"nested writer cannot interleave message");beginHook={};
 for(float duration:{-1.f,std::numeric_limits<float>::infinity(),3276.8f})
 {bytes.clear();Check(!m.SendBalrog1PoisonAttachment(pe,42,{0,0,0},duration,1)&&bytes.empty(),"invalid duration rejected before begin");}
 for(int index:{0,-1,32768})
 {bytes.clear();Check(!m.SendBalrog1PoisonAttachment(pe,index,{0,0,0},10,1)&&bytes.empty(),"invalid attachment target rejected before begin");}
 bytes.clear();Check(!m.SendBalrog1PoisonAttachment(pe,42,{0,0,std::numeric_limits<float>::quiet_NaN()},10,1)&&bytes.empty(),"nonfinite attachment rejected before begin");
 g_ReGameHookchains.m_CBasePlayerWeapon_DefaultReload.unregisterHook(ReloadHook);
 g_ReGameHookchains.m_CBasePlayer_SetAnimation.unregisterHook(PlayerAnimation);
}
}
int main(){try{auto e=std::make_unique<Engine>();Run(*e);std::cout<<"{\"checks\":"<<checks<<",\"failures\":"<<failures<<"}\n";return failures?1:0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}}
