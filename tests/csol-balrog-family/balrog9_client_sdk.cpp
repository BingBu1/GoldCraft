// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/client/weapons/weapon_module.cpp"
#include "../../native/csol/client/weapons/balrog9.cpp"
#include <iostream>
#include <cstring>
namespace b9_fixture {
unsigned checks{},failures{},calls{},randoms{},lights{},animations{};bool high{},allowed=true,lw=true;
int selected{},lastAnimation=-1;dlight_t light{};
void Check(bool value,const char* text){++checks;if(!value){++failures;std::cerr<<"FAIL "<<text<<'\n';}}
bool Near(float a,float b){return std::abs(a-b)<.00001f;}
}
namespace csol::client {
cl_enginefunc_t engine{};cl_exportfuncs_t downstream{};WeaponDefinition base9{},blue9{};
const WeaponDefinition* FindWeaponDefinition(int id){return id==1020?&base9:id==1021?&blue9:nullptr;}
bool WeaponPresentationAllowed(int id){return b9_fixture::allowed&&id==b9_fixture::selected;}
void ReconcileWeaponAnimation(int id,int,int sequence,int body,bool)
{if(WeaponPresentationAllowed(id)){++b9_fixture::animations;b9_fixture::lastAnimation=sequence;b9_fixture::Check(body==0,"original B9 animation body0");}}
}
namespace b9_fixture {
using namespace csol;using namespace csol::client;
const WeaponModule* module{};efx_api_t fx{};
void Setup()
{
 base9.id=1020;base9.name="weapon_balrog9";blue9.id=1021;blue9.name="weapon_balrog9b";
 engine.pfnGetCvarFloat=[](const char*){return float(lw);};
 engine.pfnRandomLong=[](int low,int highValue){++randoms;return high?highValue:low;};
 engine.pEfxAPI=&fx;engine.GetClientTime=[](){return 100.f;};
 fx.CL_AllocDlight=[](int key)->dlight_t*{Check(!key,"original full-charge light key0");++lights;light={};return &light;};
 downstream.HUD_PostRunCmd=[](local_state_t* f,local_state_t* t,usercmd_t*,int,double,unsigned){++calls;Check(!f->client.m_iId,"hide bridge identity from native predictor");*t=*f;t->client.weaponanim=99;t->client.viewmodel=99;};
 InitializeWeaponModules();module=FindWeaponModule(1020);Check(module&&module==FindWeaponModule(1021),"two B9 identities share only one lifecycle");
}
local_state_t State(int id,int phase=0,int ordinal=0)
{
 local_state_t s{};s.client.m_iId=id;s.client.health=100;s.client.iuser3=1;s.client.flags=FL_ONGROUND;
 s.client.viewmodel=12;s.client.weaponanim=6;s.client.fov=90;s.client.origin[0]=10;s.client.origin[1]=20;s.client.origin[2]=30;s.client.view_ofs[2]=28;
 auto& w=s.weapondata[0];w.m_iId=id;w.m_iClip=-1;w.m_iWeaponState=phase|(2<<3);w.m_fInZoom=ordinal;
 w.m_flNextPrimaryAttack=w.m_flNextSecondaryAttack=w.m_flTimeWeaponIdle=-.001f;return s;
}
local_state_t Run(local_state_t s,int buttons,int run=1)
{
 local_state_t t{};usercmd_t cmd{};cmd.msec=10;cmd.buttons=short(buttons);
 Check(module->predict(&s,&t,&cmd,run,123,123),"actual B9 predictor accepts identity");
 Check(t.client.m_iId==s.client.m_iId&&t.client.viewmodel==12,"restore identity and authoritative hand model");return t;
}
void Tests()
{
 for(int id:{1020,1021})
 {
  selected=id;module->reset();
  for(int ordinal:{0,1,254,255})for(bool chooseHigh:{false,true})
  {
   high=chooseHigh;auto s=State(id,0,ordinal);const auto l=lights;auto t=Run(s,IN_ATTACK);
   const int expected=(ordinal&1)?(high?3:1):(high?5:2);
   Check(lastAnimation==expected&&t.weapondata[0].m_fInZoom==((ordinal+1)&255),"native ordinal/parity and random swing action");
   Check(Near(t.weapondata[0].m_flNextPrimaryAttack,.49f)&&Near(t.weapondata[0].m_flTimeWeaponIdle,.49f),"client visual swing has no hit trace and .5 clocks");
   const auto a=animations;auto replay=Run(s,IN_ATTACK,0);Check(animations==a&&lights==l&&replay.weapondata[0].m_fInZoom==t.weapondata[0].m_fInZoom,"replay updates snapshot only");
  }
  for(int phase=0;phase<=4;++phase)
  {
   auto s=State(id,phase);const auto a=animations;auto t=Run(s,IN_ATTACK2);
   const int expected=phase==0?7:phase==1?9:phase==2?8:phase==3?10:-1;
   Check((t.weapondata[0].m_iWeaponState&7)==std::min(phase+1,4),"original secondary phase progression");
   Check(expected<0?animations==a:lastAnimation==expected,"original secondary animation");
   if(phase<3)Check(Near(t.weapondata[0].m_flNextPrimaryAttack,(phase==0?.73f:phase==1?1.35f-.73f:.3f)-.01f),"original charge timer mask");
  }
  for(int phase=0;phase<=4;++phase)
  {
   auto s=State(id,phase,255);const auto l=lights;auto t=Run(s,0);
   Check((t.weapondata[0].m_iWeaponState&7)==0&&lastAnimation==(phase==0?0:phase<=2?11:12),"idle releases exact charge action and clears phase");
   Check(Near(t.weapondata[0].m_flTimeWeaponIdle,(phase?1.64f:67.f)-.01f),"native release/idle duration");
   Check(lights==l+unsigned(phase>=3),"only full release allocates local original light");
   if(phase>=3)Check(light.origin[0]==10&&light.origin[1]==20&&light.origin[2]==58&&light.radius==50&&light.minlight==50&&light.color.r==225&&light.color.g==60&&light.color.b==60&&Near(light.die,100.1f),"original local charge light exact payload");
   if(phase)Check(t.weapondata[0].m_fInZoom==0&&Near(t.weapondata[0].m_flNextSecondaryAttack,.99f),"release carries modulo parity and resets secondary clock");
   const auto a=animations;Run(s,0,0);Check(animations==a&&lights==l+unsigned(phase>=3),"no repeated release light on replay");
  }
  auto s=State(id,0);auto both=Run(s,IN_ATTACK|IN_ATTACK2);Check((both.weapondata[0].m_iWeaponState&7)==1,"secondary has simultaneous-button priority");
  s=State(id,3);s.weapondata[0].m_flTimeWeaponIdle=.2f;auto early=Run(s,0);Check((early.weapondata[0].m_iWeaponState&7)==3,"release respects idle deadline");
  lw=false;auto disabled=Run(State(id),IN_ATTACK);Check(disabled.weapondata[0].m_fInZoom==0,"cl_lw0 stays authoritative");lw=true;
  s=State(id);s.client.health=0;auto dead=Run(s,IN_ATTACK);Check(dead.weapondata[0].m_fInZoom==0,"dead player cannot start swing");
  selected=29;const auto a=animations,l=lights;Run(State(id,3),0);Check(animations==a&&lights==l,"late snapshot cannot affect selected native knife");selected=id;
 }
}
}
int main(){using namespace b9_fixture;try{Setup();Tests();}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}std::cout<<"{\"checks\":"<<checks<<",\"failures\":"<<failures<<"}\n";return failures?1:0;}
