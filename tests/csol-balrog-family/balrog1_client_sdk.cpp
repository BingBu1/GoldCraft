// SPDX-License-Identifier: GPL-3.0-or-later
// Actual B1 predictor; event sink records ordering until the original renderer
// adapter is included in a separate event regression.
#define PlayBalrog1FireEvent B1UncalledRenderedEventForFixture
#define SKULL3_CLIENT_EVENTS_NO_MAIN
#define presented Skull3PresentedForFixture
#define FireEvent Skull3FireEventForFixture
#define FindWeaponDefinition Skull3FixtureDefinition
#include "../csol-skull3/client_events.cpp"
#undef PlayBalrog1FireEvent
#undef FindWeaponDefinition
#undef FireEvent
#undef presented
namespace csol::client {const WeaponDefinition* FindWeaponDefinition(int);}
#include "../../native/csol/client/weapons/balrog1.cpp"
namespace b1_fixture {
unsigned checks{},failures{},stockCalls{},eventCalls{},reconciles{};
int __cdecl Crt(){return 0;}
int (__cdecl* crt)()=Crt;
float __cdecl Shared(unsigned,float low,float high){return (low+high)*.5f;}
float eventPunch{};int eventMode{};bool prediction=true;
void Check(bool v,const char* text){++checks;if(!v){++failures;std::cerr<<"FAIL "<<text<<'\n';}}
bool Near(float a,float b){return std::abs(a-b)<.00001f;}
}
namespace csol::client {
WeaponDefinition b1Base{},b1Blue{};WeaponCurrent b1Current{};
const WeaponDefinition* FindWeaponDefinition(int id)
{return id==191?&b1Base:id==244?&b1Blue:Skull3FixtureDefinition(id);}
const WeaponCurrent& CurrentExtendedWeapon(){return b1Current;}
void ReconcileWeaponAnimation(int,int,int sequence,int,bool)
{++b1_fixture::reconciles;fixture::anim=sequence;}
bool PlayBalrog1FireEvent(event_args_s* args)
{++b1_fixture::eventCalls;b1_fixture::eventPunch=float(args->iparam1)/100.f;b1_fixture::eventMode=args->bparam1;return true;}
}
namespace b1_fixture {
using namespace csol;using namespace csol::client;
const WeaponModule* module{};
void Select(int id){activeId=id;b1Current.id=id;b1Current.state=1;allow=true;}
void Setup()
{
 fixture::Setup();
 api->GetClientBase=[]()->void*{return reinterpret_cast<void*>(0x10000000);};
 api->ResolveGameSymbol=[](void*,const char* n,mh_gamesymbol_kind_t,void** out){
  if(!std::strcmp(n,"UTIL_SharedRandomFloat"))*out=reinterpret_cast<void*>(&Shared);
  else if(!std::strcmp(n,"CSOL_ClientCRTRand"))*out=&crt;else return MH_GAMESYMBOL_SYMBOL_NOT_FOUND;return MH_GAMESYMBOL_OK;};
 InitializeSharedRandom();b1Base.id=191;b1Base.name="weapon_balrog1";b1Blue.id=244;b1Blue.name="weapon_balrog1b";
 engine.pfnGetCvarFloat=[](const char* n){return std::strcmp(n,"cl_lw")?1.f:float(prediction);};
 downstream.HUD_PostRunCmd=[](local_state_t* f,local_state_t* t,usercmd_t*,int,double,unsigned){++stockCalls;Check(!f->client.m_iId,"retail receives ID0");*t=*f;t->client.weaponanim=99;t->client.viewmodel=99;};
 module=FindWeaponModule(191);Check(module&&module==FindWeaponModule(244),"single shared B1 registration");module->initialize();
 Check(fixture::hooks.count("events/balrog1.sc")==1,"one original event route");
}
local_state_t State(int id,double clock=123456.789)
{
 local_state_t s{};s.client.m_iId=id;s.client.health=100;s.client.iuser3=1;s.client.flags=FL_ONGROUND;
 s.client.viewmodel=12;s.client.weaponanim=5;s.client.fov=90;s.client.vuser4[1]=20;s.client.punchangle[0]=2;
 auto& w=s.weapondata[0];w.m_iId=id;w.m_iClip=5;w.iuser1=balrog::PackConditions({false,true});
 auto a=balrog::PackAccuracy(.9f);w.m_flPumpTime=a.low;w.m_fNextAimBonus=a.high;
 auto l=balrog::PackAccuracy(float(clock)-.2f);w.fuser1=l.low;w.m_flNextReload=l.high;
 auto c=balrog::PackCount(0);w.fuser2=c.low;w.fuser3=c.high;
 w.m_flNextPrimaryAttack=w.m_flNextSecondaryAttack=w.m_flTimeWeaponIdle=-.001f;
 gun::clock::Write(s.weapondata[31],id,clock);return s;
}
local_state_t Run(local_state_t s,int buttons,int run=1,double renderTime=100.,unsigned msec=10)
{
 local_state_t t{};usercmd_t cmd{};cmd.msec=byte(msec);cmd.buttons=short(buttons);
 Check(module->predict(&s,&t,&cmd,run,renderTime,123),"B1 prediction accepted");
 Check(s.client.m_iId==t.client.m_iId&&t.client.viewmodel==12,"identity/model restored after stock");return t;
}
float Accuracy(const local_state_t& s)
{return *balrog::UnpackAccuracy({s.weapondata[0].m_flPumpTime,s.weapondata[0].m_fNextAimBonus});}
void Ready(local_state_t& s){s.client.m_flNextAttack=0;s.weapondata[0].m_flNextPrimaryAttack=s.weapondata[0].m_flNextSecondaryAttack=-.001f;}
void Tests()
{
 for(int id:{191,244})for(double anchor:{.0,999.,123456.789,3456789.125})
 {
  Select(id);module->reset();auto s=State(id,anchor);auto& w=s.weapondata[0];
  const auto clock=gun::clock::Advance(anchor,10);balrog::gun1::State oracle{0,*balrog::UnpackAccuracy({w.fuser1,w.m_flNextReload}),.9f,false};oracle.BeginTrigger(float(*clock));
  const auto e=eventCalls;auto t=Run(s,IN_ATTACK);
  Check(t.weapondata[0].m_iClip==4&&eventCalls==e+1,"normal spends one clip and one event");
  Check(Accuracy(t)==oracle.accuracy,"late-join precision uses authoritative command end");
  Check(*gun::clock::Read(t.weapondata[31],id)==*clock&&t.weapondata[31].m_iId==0,"double command clock exact and ID0");
  Check(eventPunch==2&&t.client.punchangle[0]==2-balrog::Balrog1Base.kickBack[0],"event uses pre-recoil punch");
  auto changed=Run(s,IN_ATTACK,0,9999999.);Check(Accuracy(changed)==Accuracy(t)&&eventCalls==e+1,"replay independent of render clock and no duplicate event");
  Ready(t);auto held=Run(t,IN_ATTACK);Check(held.weapondata[0].m_iClip==4,"held pistol cannot fire second time");
  auto released=Run(held,0);Ready(released);auto again=Run(released,IN_ATTACK);Check(again.weapondata[0].m_iClip==3,"release resets pistol shot gate");
 }
 for(int id:{191,244})
 {
  Select(id);auto s=State(id);auto bcs=Run(s,IN_ATTACK2);
  Check((bcs.weapondata[0].m_iWeaponState&2)&&fixture::anim==6&&Near(bcs.weapondata[0].m_flNextPrimaryAttack,1.99f),"BCS toggle original action and deadline");
  Ready(bcs);auto fired=Run(bcs,IN_ATTACK);
  Check(eventMode==1&&!(fired.weapondata[0].m_iWeaponState&2)&&Near(fired.weapondata[0].m_flNextPrimaryAttack,2.49f),"BCS event before clear and special cycle");
  s=State(id);s.weapondata[0].m_iWeaponState=2;auto reload=Run(s,IN_RELOAD);
  Check(fixture::anim==8&&reload.weapondata[0].m_fInReload&&!reload.weapondata[0].m_iWeaponState,"BCS reload action then reset");
  Check(Accuracy(reload)==balrog::Balrog1Base.accuracyMax&&reload.weapondata[0].fuser1==s.weapondata[0].fuser1&&reload.weapondata[0].m_flNextReload==s.weapondata[0].m_flNextReload,"reload accuracy reset preserves lastFire");
  Ready(reload);auto finish=Run(reload,0);Check(finish.weapondata[0].m_iClip==10&&finish.client.vuser4[1]==15&&!finish.weapondata[0].m_fInReload,"reload transfers once");
  s=State(id);s.weapondata[0].m_iClip=10;s.weapondata[0].m_iWeaponState=2;auto full=Run(s,IN_RELOAD);Check(full.weapondata[0].m_iWeaponState==2&&!full.weapondata[0].m_fInReload,"failed full reload preserves BCS");
  s=State(id);s.weapondata[0].m_iClip=0;s.client.vuser4[1]=0;auto dry=Run(s,IN_ATTACK);Check(dry.weapondata[0].m_iClip==0&&Near(dry.weapondata[0].m_flNextPrimaryAttack,.19f),"empty shot keeps original primary deadline");
  s=State(id);s.weapondata[31].iuser1=id==191?244:191;auto malformed=Run(s,IN_ATTACK);Check(malformed.weapondata[0].m_iClip==5&&malformed.weapondata[31].iuser1==0,"wrong-identity anchor disables prediction");
  s=State(id);s.client.health=0;auto dead=Run(s,IN_ATTACK);Check(dead.weapondata[31].iuser1==0&&dead.weapondata[0].m_iClip==5,"death clears command baseline");
  for(unsigned tier:{1u,2u,3u})
  {
   masteryPolicyReceived=true;masteryTiming={.8f,.6f,.7f};s=State(id);s.weapondata[0].m_fReloadTime=scenario::custom::MasteryTierField(tier);
   auto ms=Run(s,IN_ATTACK);Check(ms.weapondata[0].m_fReloadTime==s.weapondata[0].m_fReloadTime,"fire preserves nonzero mastery field");
   Check(Near(ms.weapondata[0].m_flNextPrimaryAttack,balrog::Balrog1Base.cycleTime*(tier==3?.7f:1.f)-.01f),"mastery shot factor coexists with clock");
   auto mr=Run(s,IN_RELOAD);Check(Near(mr.client.m_flNextAttack,balrog::Balrog1Base.reloadTime*(tier==1?.8f:.6f)-.01f),"mastery reload factor coexists with clock");
   Check(mr.weapondata[0].m_fReloadTime==s.weapondata[0].m_fReloadTime,"reload preserves nonzero mastery field");
  }
  masteryPolicyReceived=false;masteryTiming={};
  prediction=false;auto disabled=Run(State(id),IN_ATTACK);Check(disabled.weapondata[0].m_iClip==5,"cl_lw0 no local firing");prediction=true;
 }
}
}
int main(){using namespace b1_fixture;try{Setup();Tests();ShutdownSharedRandom();}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}std::cout<<"{\"checks\":"<<checks<<",\"failures\":"<<failures<<"}\n";return failures?1:0;}
