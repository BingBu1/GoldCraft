// SPDX-License-Identifier: GPL-3.0-or-later
// Actual ReGameDLL B3 methods and lifecycle guard; only engine sound/time edges are recorded.
#include "../csol-scenario-rules-session/sdk_engine.hpp"
#include "../../native/csol/server/weapons/wpn_balrog3.cpp"
#include <cmath>
namespace {
using sdk_test::Engine;
unsigned checks{},failures{};
void Check(bool value,const char* what){++checks;if(!value){++failures;std::cerr<<"FAIL "<<what<<'\n';}}
struct Sound{edict_t* entity{};int channel{},flags{},pitch{};std::string sample;float volume{},attenuation{};};
std::vector<Sound> sounds;
std::function<void()> afterSpeed,afterSound;
void ResetSpeed(IReGameHook_CBasePlayer_ResetMaxSpeed* next,CBasePlayer* p)
{next->callNext(p);if(afterSpeed)afterSpeed();}
CBasePlayer& Player(Engine& e)
{
 auto* ed=e.Reserve(1,"player");auto* p=GetClassPtr<CCSPlayer>(reinterpret_cast<CBasePlayer*>(&ed->v));
 ed->v.flags=FL_CLIENT|FL_ONGROUND;ed->v.health=100;ed->v.deadflag=DEAD_NO;
 p->m_iTeam=CT;p->m_iJoiningState=JOINED;p->m_iNumSpawns=1;p->has_disconnected=false;
 return *p;
}
void Run(Engine& e)
{
 e.Prepare("0");g_pGameRules=InstallGameRules();sdk_test::Require(g_pGameRules&&!CSOL_RulesRejected(),"real native game rules");
 auto& p=Player(e);
 g_engfuncs.pfnEmitSound=[](edict_t* ed,int channel,const char* sample,float volume,float attenuation,int flags,int pitch){
  sounds.push_back({ed,channel,flags,pitch,sample,volume,attenuation});if(afterSound)afterSound();};
 g_ReGameHookchains.m_CBasePlayer_ResetMaxSpeed.registerHook(ResetSpeed,192);
 auto* ed=e.Reserve(8,"weapon_balrog3");auto* weapon=GetClassPtr<CCSPlayerWeapon>(reinterpret_cast<CBalrog3*>(&ed->v));
 weapon->m_pPlayer=&p;weapon->pev->owner=p.edict();weapon->m_iId=195;p.m_pActiveItem=weapon;
 const auto reset=[&]{p.pev->health=100;p.pev->deadflag=DEAD_NO;p.has_disconnected=false;p.m_iNumSpawns=1;
  p.m_pActiveItem=weapon;p.m_iFOV=90;p.pev->fov=90;weapon->m_flNextSecondaryAttack=81;sounds.clear();afterSound={};afterSpeed={};};
 for(int id:{195,245})for(int fov:{90,65})
 {
  reset();weapon->m_iId=id;p.m_iFOV=fov;p.pev->fov=float(fov);
  weapon->SecondaryAttack();
  Check(p.m_iFOV==(fov==90?65:90)&&p.pev->fov==p.m_iFOV,"base/B original zoom transition");
  Check(sounds.size()==1,"one authoritative sound event per committed secondary");
  if(!sounds.empty()){const auto& s=sounds[0];Check(s.entity==p.edict()&&s.sample=="weapons/zoom.wav"&&s.channel==3&&s.volume==.2f&&s.attenuation==2.4f&&s.flags==0&&s.pitch==100,"exact original zoom sound channel/volume/attenuation/pitch");}
  Check(std::abs(weapon->m_flNextSecondaryAttack-(UTIL_WeaponTimeBase()+.3f))<.00001f,"original secondary clock follows sound");
 }
 for(bool soundBoundary:{false,true})for(int mutation=0;mutation<5;++mutation)
 {
  reset();const auto action=[&]{switch(mutation){case 0:p.m_pActiveItem=nullptr;break;case 1:p.pev->health=0;break;
   case 2:p.has_disconnected=true;break;case 3:++p.m_iNumSpawns;break;case 4:p.pev->deadflag=DEAD_DEAD;break;}};
  if(soundBoundary)afterSound=action;else afterSpeed=action;
  weapon->SecondaryAttack();
  Check(sounds.size()==(soundBoundary?1u:0u),"callbacks cannot emit after ownership/life changes; sound edge emits once");
  Check(weapon->m_flNextSecondaryAttack==81,"callback lifecycle change prevents later timer mutation");
 }
 reset();p.m_pActiveItem=nullptr;weapon->SecondaryAttack();
 Check(sounds.empty()&&weapon->m_flNextSecondaryAttack==81&&p.m_iFOV==90,"inactive weapon makes no secondary side effects");
 g_ReGameHookchains.m_CBasePlayer_ResetMaxSpeed.unregisterHook(ResetSpeed);
}
}
int main(){try{auto e=std::make_unique<Engine>();Run(*e);std::cout<<"{\"checks\":"<<checks<<",\"failures\":"<<failures<<"}\n";return failures?1:0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}}
