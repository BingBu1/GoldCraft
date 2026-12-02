// SPDX-License-Identifier: GPL-3.0-or-later
// Actual B9 class and native SDK callbacks. Scenario mode is explicit input;
// this fixture records the final target call instead of implementing damage.
#include "../csol-scenario-rules-session/sdk_engine.hpp"
#include "../../native/csol/server/weapons/weapon_damage_mode.h"
CSOLWeaponDamageMode Balrog9FixtureMode(CSOLWeaponDamageMode);
#define CSOL_CurrentWeaponDamageMode Balrog9FixtureMode
#include "../../native/csol/server/weapons/wpn_balrog9.cpp"
#undef CSOL_CurrentWeaponDamageMode
CSOLWeaponDamageMode Balrog9FixtureMode(CSOLWeaponDamageMode){return CSOLWeaponDamageMode::Scenario;}
namespace {
using sdk_test::Engine;
unsigned checks{},failures{},animations{},ownerAnimations{},hits{},hullCalls{};
bool highRandom{},hitTarget{},backstab{};std::vector<int> sequences;std::vector<std::string> cues;
float amount{};CBasePlayer* player{};edict_t* victim{};std::function<void()> onSound,onTrace;
void Check(bool v,const char* label){++checks;if(!v){++failures;std::cerr<<"FAIL "<<label<<'\n';}}
struct Receiver final:CBaseEntity
{
 int Classify()override{return 17;}
 void TraceAttack(entvars_t* a,float d,Vector direction,TraceResult* trace,int bits)override
 {++hits;amount=d;Check(a==player->pev&&direction==Vector(1,0,0)&&trace&&trace->pHit==edict()&&bits==(DMG_BULLET|DMG_NEVERGIB),"actual original knife hit uses native attacker/direction/contact/damage semantics");}
};
void PlayerAnimation(IReGameHook_CBasePlayer_SetAnimation*,CBasePlayer*,PLAYER_ANIM){++ownerAnimations;}
void Run(Engine& e)
{
 e.Prepare("0");g_pGameRules=InstallGameRules();Check(g_pGameRules&&!CSOL_RulesRejected(),"native SDK baseline rules");
 auto* pe=e.Reserve(1,"player");player=GetClassPtr<CCSPlayer>(reinterpret_cast<CBasePlayer*>(&pe->v));
 auto& p=*player;p.pev->flags=FL_CLIENT|FL_ONGROUND;p.pev->health=100;p.pev->deadflag=DEAD_NO;
 p.m_iTeam=CT;p.m_iJoiningState=JOINED;p.m_iNumSpawns=1;p.has_disconnected=false;p.pev->view_ofs={0,0,0};p.pev->origin={100,200,300};
 victim=e.Reserve(12,"test_receiver");GetClassPtr<CCSEntity>(reinterpret_cast<Receiver*>(&victim->v));
 victim->v.origin={70,200,300};victim->v.takedamage=DAMAGE_YES;
 g_engfuncs.pfnCanSkipPlayer=[](const edict_t*){return 0;};
 int currentMessage{};
 g_engfuncs.pfnMessageBegin=[](int,int id,const float*,edict_t*){(void)id;};
 g_engfuncs.pfnWriteByte=[](int value){sequences.push_back(value);};
 g_engfuncs.pfnMessageEnd=[](){};
 g_engfuncs.pfnMakeVectors=[](const float*){gpGlobals->v_forward={1,0,0};gpGlobals->v_right={0,-1,0};gpGlobals->v_up={0,0,1};};
 g_engfuncs.pfnRandomLong=[](int32 low,int32 high)->int32{return highRandom?high:low;};
 g_engfuncs.pfnRandomFloat=[](float low,float high){return highRandom?high:low;};
 g_engfuncs.pfnTraceHull=[](const float*,const float* end,int,int hull,edict_t*,TraceResult* out){++hullCalls;Check(hull==head_hull,"B9 uses original head hull after line miss");*out={};out->flFraction=1;out->vecEndPos=Vector(end);};
 e.onTrace=[](edict_t*,TraceResult& out){out.flFraction=hitTarget?.5f:1.f;out.pHit=hitTarget?victim:nullptr;out.vecEndPos={125,200,300};if(onTrace)onTrace();};
 g_engfuncs.pfnEmitSound=[](edict_t* ed,int channel,const char* sample,float volume,float attenuation,int flags,int pitch){
  cues.emplace_back(sample);Check(ed==player->edict()&&channel==CHAN_WEAPON&&volume==1&&attenuation==.8f&&!flags,"original knife sound route");Check(pitch==(hitTarget?100:94),"original flesh or empty pitch");if(onSound)onSound();};
 g_ReGameHookchains.m_CBasePlayer_SetAnimation.registerHook(PlayerAnimation,192);
 for(const auto& id:bg::Identities)
 {
  auto* we=e.Reserve(id.hostId==1020?8:9,id.classname.data());
  auto* w=GetClassPtr<CCSPlayerWeapon>(reinterpret_cast<CBalrog9*>(&we->v));w->m_iId=id.hostId;w->m_pPlayer=&p;w->pev->owner=pe;p.m_pActiveItem=w;
  w->Precache();Check(CSOL_IsBalrog9(*w)&&CSOL_Balrog9ItemId(*w)==id.itemId,"base/blue compiled class retains separate host and original directory IDs");
  ItemInfo item{};Check(w->GetItemInfo(&item)&&item.iId==id.hostId&&item.iMaxClip==WEAPON_NOCLIP&&item.iSlot==2,"B9 native knife slot and no ammo");
  for(int ordinal:{0,1,254,255})for(bool hit:{false,true})for(bool high:{false,true})for(bool rear:{false,true})
  {
   w->State({0,ordinal,0,true});p.m_pActiveItem=w;p.pev->health=100;p.pev->punchangle={};p.has_disconnected=false;
   p.pev->origin={100,200,300};victim->v.origin={rear?130.f:70.f,200,300};hitTarget=hit;highRandom=high;
   const auto before=hits;amount=0;sequences.clear();cues.clear();w->PrimaryAttack();
   Check(w->State().ordinal==(ordinal+1)%256&&w->State().attackKind==1,"outer original primary wraps ordinal at256");
   const int expected=(ordinal&1)?(high?3:1):(high?5:2);
   Check(sequences.size()==2&&sequences[0]==expected&&sequences[1]==0,"original odd/even random sequence and body0");
   Check(hits==before+unsigned(hit)&&(!hit||amount==(rear?1050.f:350.f)),"actual primary reproduces original350/1050 target callback");
   Check(cues.size()==1,"one hit or swing sound");
   Check(w->m_flNextPrimaryAttack==UTIL_WeaponTimeBase()+(hit?.32f:.5f)&&w->m_flNextSecondaryAttack==w->m_flNextPrimaryAttack,"original contact-dependent primary/secondary clocks");
   Check(w->m_flTimeWeaponIdle==float(double(UTIL_WeaponTimeBase())+1.2),"original double idle clock");
  }
  for(int phase:{0,1,2,3,4})
  {
   w->State({phase,0,2,true});sequences.clear();w->m_flNextPrimaryAttack=w->m_flNextSecondaryAttack=w->m_flTimeWeaponIdle=81;
   w->SecondaryAttack();const auto state=w->State();
   Check(state.phase==(phase<4?phase+1:4),"actual original charge phase transition");
   const int animation=phase==0?7:phase==1?9:phase==2?8:phase==3?10:-1;
   Check(sequences.size()==(animation<0?0:2)&& (animation<0||sequences[0]==animation),"original charge animation sequence");
   std::array<float,7> parameters{1,1,1,1,1,1,.7f};
   Check(CSOL_Balrog9MonsterMeleeParameters(*w,parameters)&&parameters==std::array<float,7>{.4f*1.2f,.35f*1.2f,.25f*1.2f,.3f*1.2f,0,1.2f,.7f*1.2f},"actual mode15 secondary melee impulse parameter record");
  }
  for(int phase:{0,1,2})for(bool hit:{false,true})
  {
   w->State({phase,0,2,true});hitTarget=hit;highRandom=false;victim->v.origin={70,200,300};
   w->m_flTimeWeaponIdle=-1;sequences.clear();cues.clear();w->WeaponIdle();
   Check(w->State().phase==0,"idle/early release clears phase after original actions");
   Check(sequences.size()==(phase?4:2)&&sequences[sequences.size()-2]==(phase?11:0),"early-release followthrough11 or ordinary idle0");
   Check(w->m_flTimeWeaponIdle==UTIL_WeaponTimeBase()+(phase?1.64f:67.f),"original release1.64/ordinary idle67");
   if(phase)Check(w->m_flNextPrimaryAttack==UTIL_WeaponTimeBase()+1.f&&w->m_flNextSecondaryAttack==w->m_flNextPrimaryAttack,"early release resets both cooldowns to1");
  }
  w->State({2,255,2,true});goldcraft::inventory::Snapshot snap;Check(w->SaveInventorySnapshot(snap),"actual rollback snapshot saved");w->State({});Check(w->RestoreInventorySnapshot(snap)&&w->State().phase==2&&w->State().ordinal==255,"rollback preserves in-flight charge and ordinal");
  weapon_data_t packed{};w->Pack(packed);Check(packed.m_iWeaponState==(2|(2<<3))&&packed.m_fInZoom==255,"bounded active prediction fields preserve phase/input/parity");
  w->State({0,0,0,true});hitTarget=true;p.pev->health=100;p.m_pActiveItem=w;sequences.clear();cues.clear();const auto oldHits=hits;
  onTrace=[&]{p.m_pActiveItem=nullptr;};w->PrimaryAttack();onTrace={};
  Check(hits==oldHits&&cues.empty(),"trace callback weapon switch cancels later damage and sounds");p.m_pActiveItem=w;
 }
 g_ReGameHookchains.m_CBasePlayer_SetAnimation.unregisterHook(PlayerAnimation);
}
}
int main(){try{auto e=std::make_unique<Engine>();Run(*e);std::cout<<"{\"checks\":"<<checks<<",\"failures\":"<<failures<<"}\n";return failures?1:0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}}
