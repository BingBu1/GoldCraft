// SPDX-License-Identifier: GPL-3.0-or-later
// Actual production predictor, registry and fire-event TU with bounded SDK callbacks.
#define SKULL3_CLIENT_EVENTS_NO_MAIN
#define presented Skull3PresentedForFixture
#define FireEvent Skull3FireEventForFixture
#define FindWeaponDefinition Skull3FixtureDefinition
#include "../csol-skull3/client_events.cpp"
#undef FindWeaponDefinition
#undef FireEvent
#undef presented
namespace csol::client { const WeaponDefinition* FindWeaponDefinition(int id); }
#include "../../native/csol/client/weapons/balrog3.cpp"
#include <bit>

namespace b3_fixture {
unsigned checks{},failures{},stockCalls{},nativeRandomCalls{},reconciles{},shellCalls{};
struct ReconcileCall { int id{}, model{}, sequence{}, body{}; bool newAction{}; };
ReconcileCall lastReconcile;
decltype(efx_api_t::R_TempModel) originalTempModel{};
float localPrediction=1;
int __cdecl NativeCrtRandom(){return 0;}
int (__cdecl* nativeCrtRandom)()=NativeCrtRandom;
void Check(bool value,const char* text){++checks;if(!value){++failures;std::cerr<<"FAIL "<<text<<'\n';}}
bool Near(float a,float b){return std::abs(a-b)<.00001f;}
float __cdecl NativeRandom(unsigned seed,float low,float high)
{++nativeRandomCalls;Check(seed>=123&&seed<=126&&low==-.5f&&high==.5f,"native seeded spread ABI");return float(int(seed)-124)*.125f;}
}
namespace csol::client {
WeaponDefinition baseB3{},blueB3{};
WeaponCurrent currentB3{};
const WeaponDefinition* FindWeaponDefinition(int id)
{return id==195?&baseB3:id==245?&blueB3:Skull3FixtureDefinition(id);}
const WeaponCurrent& CurrentExtendedWeapon(){return currentB3;}
void ReconcileWeaponAnimation(int id,int model,int sequence,int modelBody,bool newAction)
{++b3_fixture::reconciles;b3_fixture::lastReconcile={id,model,sequence,modelBody,newAction};fixture::anim=sequence;fixture::body=modelBody;}
}
namespace b3_fixture {
using namespace csol;using namespace csol::client;
const WeaponModule* module{};
void Select(int id)
{activeId=id;currentB3.id=id;currentB3.state=1;allow=true;}
void Setup()
{
 fixture::Setup();
 originalTempModel=fixture::fx.R_TempModel;
 fixture::fx.R_TempModel=[](float* origin,float* velocity,float* angles,float life,int model,int bounce)->TEMPENTITY*{
  ++shellCalls;return originalTempModel(origin,velocity,angles,life,model,bounce);};
 fixture::ev.EV_IsLocal=[](int index){Check(index>=0&&index<32,"invalid event never reaches engine entity lookup");return int(index==0);};
 baseB3.id=195;baseB3.name="weapon_balrog3";blueB3.id=245;blueB3.name="weapon_balrog3b";
 engine.pfnGetCvarFloat=[](const char* name){return std::strcmp(name,"cl_lw")?1.f:localPrediction;};
 api->GetClientBase=[]()->void*{return reinterpret_cast<void*>(0x10000000);};
 api->ResolveGameSymbol=[](void*,const char* name,mh_gamesymbol_kind_t,void** value){
  if(!std::strcmp(name,"UTIL_SharedRandomFloat"))*value=reinterpret_cast<void*>(&NativeRandom);
  else if(!std::strcmp(name,"CSOL_ClientCRTRand"))*value=&nativeCrtRandom;
  else return MH_GAMESYMBOL_SYMBOL_NOT_FOUND;
  return MH_GAMESYMBOL_OK;};
 InitializeSharedRandom();
 downstream.HUD_PostRunCmd=[](local_state_t* from,local_state_t* to,usercmd_t*,int,double,unsigned){
  ++stockCalls;Check(from->client.m_iId==0,"extended identity hidden from stock predictor");*to=*from;
  to->client.viewmodel=99;to->client.weaponanim=99;to->client.vuser4[1]=99;};
 module=FindWeaponModule(195);
 Check(module&&module==FindWeaponModule(245),"base/B share one registered predictor lifecycle");
 module->initialize();
 Check(fixture::hooks.count("events/balrog3.sc")==1,"one original B3 fire event hook");
}
local_state_t State(int id,int clip=5,int reserve=10)
{
 local_state_t s{};s.client.m_iId=id;s.client.health=100;s.client.iuser3=1;s.client.flags=FL_ONGROUND;
 s.client.viewmodel=12;s.client.weaponanim=2;s.client.fov=90;s.client.vuser4[1]=float(reserve);
 s.client.punchangle[0]=1.25f;s.client.punchangle[1]=-2.5f;
 auto& w=s.weapondata[ActiveWeaponSlot];w.m_iId=id;w.m_iClip=clip;w.fuser1=.35f;
 const auto count=csol::balrog::PackCount(0);w.fuser2=count.low;w.fuser3=count.high;
 const auto accuracy=csol::balrog::PackAccuracy(w.fuser1);w.m_flPumpTime=accuracy.low;w.m_fNextAimBonus=accuracy.high;
 w.iuser1=csol::balrog::PackConditions({false,true});
 w.m_flNextPrimaryAttack=w.m_flNextSecondaryAttack=w.m_flTimeWeaponIdle=-.001f;
 return s;
}
struct Prediction {bool accepted{};local_state_t state{};};
Prediction Run(local_state_t input,int buttons,int run=1)
{
 Prediction result;usercmd_t cmd{};cmd.msec=10;cmd.buttons=short(buttons);
 // Production PostRunCmd applies this gate before the module callback. The
 // animation reconciler itself consumes the supplied identity without it.
 if(!WeaponPresentationAllowed(input.client.m_iId))run=0;
 result.accepted=module->predict(&input,&result.state,&cmd,run,100.,123);
 if(result.accepted)Check(input.client.m_iId==result.state.client.m_iId&&result.state.client.viewmodel==12,
  "identity restored after native predictor; authoritative viewmodel retained");
 return result;
}
void Ready(local_state_t& s)
{s.client.m_flNextAttack=0;s.weapondata[0].m_flNextPrimaryAttack=s.weapondata[0].m_flNextSecondaryAttack=-.001f;}
void Tests()
{
 for(int id:{195,245})for(int clip:{1,5,30})
 {
  module->reset();Select(id);fixture::anim=-1;const int sound=fixture::calls;
  auto input=State(id,clip);auto p=Run(input,IN_ATTACK);
  Check(p.accepted,"each exact identity reaches actual B3 predictor");if(!p.accepted)continue;
  Check(p.state.weapondata[0].m_iClip==clip-1&&p.state.client.vuser4[1]==10,"normal shot spends one magazine round");
  Check(csol::balrog::UnpackCount({p.state.weapondata[0].fuser2,p.state.weapondata[0].fuser3})==1,"first trigger keeps original shot ordinal");
  Check(Near(p.state.weapondata[0].m_flNextPrimaryAttack,.065f),"normal original interval minus command time");
  Check(fixture::anim==3&&fixture::sound=="weapons/balrig3-1.wav"&&fixture::calls==sound+1,"one normal local animation and sound");
  fixture::anim=-1;const int replaySounds=fixture::calls;const auto replay=Run(input,IN_ATTACK,0);
  Check(replay.accepted&&replay.state.weapondata[0].m_iClip==clip-1&&fixture::anim==-1&&fixture::calls==replaySounds,
   "prediction replay changes state without duplicate audiovisual calls");
 }
 for(int id:{195,245})
 {
  module->reset();Select(id);auto input=State(id,1,2);const auto ordinal=csol::balrog::PackCount(22);input.weapondata[0].fuser2=ordinal.low;input.weapondata[0].fuser3=ordinal.high;
  auto bcs=Run(input,IN_ATTACK);
  Check(bcs.accepted&&bcs.state.weapondata[0].m_iClip==1&&bcs.state.client.vuser4[1]==1,
   "BCS spends reserve and preserves last magazine round for both identities");
  Check((bcs.state.weapondata[0].m_iWeaponState&1)!=0&&fixture::anim==4&&fixture::sound=="weapons/balrig3-2.wav",
   "BCS event and state agree");
  input=State(id,5,7);const int beforeZoom=fixture::calls;
  auto zoom=Run(input,IN_ATTACK2);Check(zoom.accepted&&zoom.state.client.fov==65&&zoom.state.weapondata[0].m_iClip==5,
   "secondary zoom uses original FOV without firing");
  Check(fixture::calls==beforeZoom,"client predictor leaves zoom sound to authoritative server event");
  auto held=Run(zoom.state,IN_ATTACK2);Check(held.accepted&&held.state.client.fov==65,"held secondary respects deadline");
  Ready(zoom.state);auto unzoom=Run(zoom.state,IN_ATTACK2);Check(unzoom.accepted&&unzoom.state.client.fov==90,"secondary toggles out of zoom");
  input=State(id,5,7);input.client.fov=65;auto reload=Run(input,IN_RELOAD);
  Check(lastReconcile.id==id&&lastReconcile.model==12&&lastReconcile.sequence==1&&lastReconcile.newAction,
   "reload reconciles the exact base or B identity");
  Check(reload.accepted&&reload.state.weapondata[0].m_fInReload&&reload.state.weapondata[0].m_iClip==5&&reload.state.client.vuser4[1]==7,
   "reload starts before ammunition transfer");
  Check(reload.state.client.fov==90&&Near(reload.state.client.m_flNextAttack,2.62f),"reload unzooms and retains original duration");
  reload.state.client.m_flNextAttack=0;auto finish=Run(reload.state,0);
  Check(finish.accepted&&!finish.state.weapondata[0].m_fInReload&&finish.state.weapondata[0].m_iClip==12&&finish.state.client.vuser4[1]==0,
   "real predictor completes partial reload once");
  auto again=Run(finish.state,0);Check(again.accepted&&again.state.weapondata[0].m_iClip==12,"reload completion is not replayed twice");
  module->reset();input=State(id);input.client.weaponanim=3;input.weapondata[0].m_flTimeWeaponIdle=1.f;
  const auto restoreCalls=reconciles;auto restore=Run(input,0);
  Check(restore.accepted&&reconciles==restoreCalls+1&&lastReconcile.id==id&&lastReconcile.model==12&&
   lastReconcile.sequence==3&&!lastReconcile.newAction,"kick recovery retains the actual weapon identity and current action");
  input=State(id);auto both=Run(input,IN_ATTACK|IN_ATTACK2);Check(both.accepted&&both.state.weapondata[0].m_iClip==5&&both.state.client.fov==65,
   "secondary has original simultaneous-button priority");
  for(int gate=0;gate<4;++gate){input=State(id);if(gate==0)input.client.health=0;else if(gate==1)input.client.iuser3=0;else if(gate==2)input.client.iuser3=3;else input.client.m_flNextAttack=.5f;
   auto stop=Run(input,IN_ATTACK);Check(stop.accepted&&stop.state.weapondata[0].m_iClip==5,"death/round/deploy gates retain loaded ammunition");}
  localPrediction=0;auto serverOnly=Run(State(id),IN_ATTACK);Check(serverOnly.accepted&&serverOnly.state.weapondata[0].m_iClip==5,
   "cl_lw0 leaves authoritative ammunition intact");localPrediction=1;
  Select(29);fixture::anim=-1;auto late=Run(State(id),IN_ATTACK);
  Check(late.accepted&&late.state.weapondata[0].m_iClip==4&&fixture::anim==-1,
   "late old-weapon prediction simulates without animating selected knife");
  event_args_t event{};event.entindex=1;event.fparam1=.01f;event.fparam2=.02f;
  const int lateSounds=fixture::calls;const auto lateShells=shellCalls;fixture::vm.curstate.effects=0;
  fixture::hooks.at("events/balrog3.sc")(&event);Check(fixture::anim==-1&&fixture::vm.curstate.effects==0,"late local server event cannot animate or flash selected knife");
  Check(fixture::calls==lateSounds+1&&shellCalls==lateShells+1,"late local event preserves one spatial sound and shell");
  event.entindex=2;const int remoteSounds=fixture::calls;fixture::hooks.at("events/balrog3.sc")(&event);
  Check(fixture::calls==remoteSounds+1&&fixture::anim==-1,"remote B3 event remains audible without local weapon animation");
  Select(id);module->reset();Check(module->predictedClip()==-1&&module->predictedReserve()==-1,"reset clears prior prediction HUD state");
 }
 const int malformedSounds=fixture::calls;
 for(int index:{-1,0,33}){event_args_t bad{};bad.entindex=index;fixture::hooks.at("events/balrog3.sc")(&bad);}
 fixture::hooks.at("events/balrog3.sc")(nullptr);
 Check(fixture::calls==malformedSounds,"malformed late events produce no SDK effects");
 auto wrong=State(195);wrong.weapondata[0].m_iId=245;const auto oldCalls=stockCalls;
 Check(!Run(wrong,IN_ATTACK).accepted&&stockCalls==oldCalls,"mismatched packed identity never enters stock prediction");
 blueB3.name="weapon_wrong";Check(!Run(State(245),IN_ATTACK).accepted,"incorrect exact classname is rejected");blueB3.name="weapon_balrog3b";
 Check(!Run(State(29),IN_ATTACK).accepted,"ordinary knife remains outside predictor");
}
}
int main()
{
 using namespace b3_fixture;try{Setup();Tests();ShutdownSharedRandom();}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}
 std::cout<<"{\"checks\":"<<checks<<",\"failures\":"<<failures<<",\"stockCalls\":"<<stockCalls<<",\"nativeRandomCalls\":"<<nativeRandomCalls<<"}\n";
 return failures?1:0;
}
