// SPDX-License-Identifier: GPL-3.0-or-later
// Actual production module, event and command callbacks; no engine process.
#define SKULL3_CLIENT_EVENTS_NO_MAIN
#define presented Skull3PresentedForFixture
#define FireEvent Skull3FireEventForFixture
#define FindWeaponDefinition Skull3FixtureDefinition
#include "../csol-skull3/client_events.cpp"
#undef FindWeaponDefinition
#undef FireEvent
#undef presented
namespace csol::client { const WeaponDefinition* FindWeaponDefinition(int); }
#include "../../native/csol/client/weapons/balrog5.cpp"
#include "../../native/csol/client/weapons/balrog7.cpp"
namespace csol::client {
std::array<WeaponDefinition,4> definitions;
WeaponCurrent extended;
const WeaponDefinition* FindWeaponDefinition(int id)
{for(const auto& item:definitions)if(item.id==id)return &item;return Skull3FixtureDefinition(id);}
const WeaponCurrent& CurrentExtendedWeapon(){return extended;}
struct Reconciled { int id{}, sequence{}; bool fresh{}; };
Reconciled reconciled;
void ReconcileWeaponAnimation(int id,int,int sequence,int,bool fresh)
{reconciled={id,sequence,fresh};fixture::anim=sequence;}
}
namespace {
using namespace csol;using namespace csol::client;
unsigned checks{}, failures{}, stockCalls{};
float localPrediction=1;
int __cdecl NativeCrtRandom(){return 0;}
int (__cdecl* nativeCrtRandom)()=NativeCrtRandom;
float __cdecl NativeRandom(unsigned,float low,float high){return (low+high)*.5f;}
void Check(bool result,const char* name){++checks;if(!result){++failures;std::cerr<<"FAIL "<<name<<'\n';}}
bool Near(float a,float b){return std::abs(a-b)<.00001f;}
void Select(int id){activeId=id;extended={};extended.id=id;extended.state=1;allow=true;}
local_state_t State(int id,int clip=5,int reserve=10)
{
 local_state_t s{};s.client.m_iId=id;s.client.health=100;s.client.iuser3=1;s.client.flags=FL_ONGROUND;
 s.client.viewmodel=12;s.client.weaponanim=5;s.client.fov=90;s.client.vuser4[1]=float(reserve);
 auto& w=s.weapondata[ActiveWeaponSlot];w.m_iId=id;w.m_iClip=clip;
 const auto count=balrog::PackCount(0);w.fuser2=count.low;w.fuser3=count.high;
 const auto accuracy=balrog::PackAccuracy(.35f);w.m_flPumpTime=accuracy.low;w.m_fNextAimBonus=accuracy.high;
 w.iuser1=balrog::PackConditions({false,true});w.m_flNextPrimaryAttack=w.m_flNextSecondaryAttack=w.m_flTimeWeaponIdle=-.001f;
 return s;
}
local_state_t Run(const WeaponModule& module,local_state_t input,int buttons,int run=1)
{
 local_state_t output{};usercmd_t cmd{};cmd.msec=10;cmd.buttons=short(buttons);
 Check(module.predict(&input,&output,&cmd,run,100.,123),"identity reaches real module");
 Check(input.client.m_iId==output.client.m_iId&&output.client.viewmodel==12,"downstream identity and authoritative viewmodel restored");
 return output;
}
void Setup()
{
 fixture::Setup();
 int index{};for(const auto& item:balrog::gun5::Identities){definitions[index].id=item.id;definitions[index++].name=item.classname;}
 for(const auto& item:balrog::gun7::Identities){definitions[index].id=item.id;definitions[index++].name=item.classname;}
 engine.pfnGetCvarFloat=[](const char* key){return std::strcmp(key,"cl_lw")?1.f:localPrediction;};
 api->GetClientBase=[]()->void*{return reinterpret_cast<void*>(0x10000000);};
 api->ResolveGameSymbol=[](void*,const char* name,mh_gamesymbol_kind_t,void** value){
  if(!std::strcmp(name,"UTIL_SharedRandomFloat"))*value=reinterpret_cast<void*>(&NativeRandom);
  else if(!std::strcmp(name,"CSOL_ClientCRTRand"))*value=&nativeCrtRandom;else return MH_GAMESYMBOL_SYMBOL_NOT_FOUND;
  return MH_GAMESYMBOL_OK;};
 InitializeSharedRandom();
 downstream.HUD_PostRunCmd=[](local_state_t* from,local_state_t* to,usercmd_t*,int,double,unsigned){
  ++stockCalls;Check(!from->client.m_iId,"extended identity hidden from stock");*to=*from;
  to->client.viewmodel=99;to->client.weaponanim=99;to->client.vuser4[1]=99;};
}
void Tests()
{
 for(int id:{177,243,172,242})
 {
  const bool five=id==177||id==243;Select(id);const auto* module=FindWeaponModule(id);
  Check(module&&module==FindWeaponModule(five?177:172),"base and B use exact registered family");if(!module)continue;
  module->initialize();Check(fixture::hooks.contains(five?"events/balrog5.sc":"events/balrog7.sc"),"original event is hooked");
  Check(module->crosshair.gap==(five?4:6)&&module->crosshair.shotDelta==3&&module->crosshair.speed==(five?140:195),"SHA-pinned HW crosshair fields");
  for(int ammunition:{1,5,five?40:120})
  {
   module->reset();fixture::anim=-1;const int sounds=fixture::calls;
   auto input=State(id,ammunition);auto output=Run(*module,input,IN_ATTACK);
   const auto& w=output.weapondata[ActiveWeaponSlot];
   Check(w.m_iClip==ammunition-1&&output.client.vuser4[1]==10,"one round spent without stock ammo contamination");
   Check(balrog::UnpackCount({w.fuser2,w.fuser3})==1,"one exact source shot ordinal");
   Check(Near(w.m_flNextPrimaryAttack,(five?.125f:.115f)-.01f),"distinct original primary interval");
   Check(fixture::calls==sounds+1&&fixture::anim==1,"one local fire action and sound");
   Check(fixture::sound==(five?"weapons/balrog5-2.wav":"weapons/balrog7-1.wav"),"family-specific original fire sound");
   const int replay=fixture::calls;fixture::anim=-1;output=Run(*module,input,IN_ATTACK,0);
   Check(output.weapondata[0].m_iClip==ammunition-1&&fixture::calls==replay&&fixture::anim==-1,"replayed command has no repeated audiovisual calls");
  }
  auto input=State(id);input.weapondata[0].m_iWeaponState=2;Run(*module,input,IN_ATTACK);
  Check(fixture::anim==3&&fixture::sound==(five?"weapons/balrog5-3.wav":"weapons/balrog7-2.wav"),"authoritative special bit drives the original local event");
  input=State(id);auto zoom=Run(*module,input,IN_ATTACK2);
  Check(zoom.client.fov==65&&zoom.weapondata[0].m_iClip==5,"original zoom has no round cost");
  if(five)Check(Near(zoom.weapondata[0].m_flTimeWeaponIdle,9.39f)&&reconciled.sequence==0,"B5 zoom immediately presents original idle0");
  auto held=Run(*module,zoom,IN_ATTACK2);Check(held.client.fov==65,"held secondary respects .3 clock");
  input=State(id);input.client.fov=65;auto reloaded=Run(*module,input,IN_RELOAD);
  Check(reloaded.weapondata[0].m_fInReload&&Near(reloaded.client.m_flNextAttack,(five?2.7f:3.8f)-.01f),"family reload interval");
  Check(reloaded.client.fov==90&&reconciled.id==id&&reconciled.sequence==4&&reconciled.fresh,"B model exact identity and reload action4");
  reloaded.client.m_flNextAttack=0;auto done=Run(*module,reloaded,0);
  Check(done.weapondata[0].m_iClip==15&&done.client.vuser4[1]==0&&!done.weapondata[0].m_fInReload,"partial reload transfer once");
  auto again=Run(*module,done,0);Check(again.weapondata[0].m_iClip==15,"completed reload does not transfer twice");
  input=State(id);input.weapondata[0].m_iWeaponState=6;input.weapondata[0].m_flTimeWeaponIdle=1;
  auto released=Run(*module,input,0);Check(balrog::UnpackCount({released.weapondata[0].fuser2,released.weapondata[0].fuser3})==4,"original release delay adjustment before idle");
  Check((released.weapondata[0].m_iWeaponState&2)==(five?2:0),"B7 idle clears armed bit while B5 preserves trace result");
  for(int bad=0;bad<5;++bad)
  {
   input=State(id);if(bad==0)input.weapondata[0].iuser1=0;else if(bad==1)input.weapondata[0].fuser2=0;
   else if(bad==2)input.weapondata[0].m_flPumpTime=-1;else if(bad==3)input.client.health=0;else input.client.m_flNextAttack=.5f;
   const int before=fixture::calls;auto out=Run(*module,input,IN_ATTACK);
   Check(out.weapondata[0].m_iClip==5&&fixture::calls==before,"unready mode, malformed snapshot, death and owner delay cannot fire");
  }
  input=State(id);localPrediction=0;const int before=fixture::calls;auto authoritative=Run(*module,input,IN_ATTACK);
  Check(authoritative.weapondata[0].m_iClip==5&&fixture::calls==before&&module->predictedClip()==-1,"cl_lw0 keeps authoritative HUD and ammunition");localPrediction=1;
  Select(29);fixture::anim=-1;event_args_t late{};late.entindex=1;
  fixture::hooks.at(five?"events/balrog5.sc":"events/balrog7.sc")(&late);
  Check(fixture::anim==-1&&fixture::calls==before+1,"late fire retains space sound without animating current knife");
  module->reset();Check(module->predictedClip()==-1&&module->predictedReserve()==-1&&!module->crosshairShot(),"map/death reset clears presentation");
 }
}
}
int main(){try{Setup();Tests();std::cout<<R"({"checks":)"<<checks<<R"(,"failures":)"<<failures<<R"(,"stockCalls":)"<<stockCalls<<"}\n";return failures?1:0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}}
