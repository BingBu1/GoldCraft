// SPDX-License-Identifier: GPL-3.0-or-later
#define SKULL3_CLIENT_EVENTS_NO_MAIN
#define FindWeaponDefinition Skull3FixtureDefinition
#include "../csol-skull3/client_events.cpp"
#undef FindWeaponDefinition
#include <limits>
namespace csol::client {
WeaponCurrent current1{};
const WeaponCurrent& CurrentExtendedWeapon(){return current1;}
void ReconcileWeaponAnimation(int id,int,int sequence,int body,bool)
{if(WeaponPresentationAllowed(id)&&engine.pfnWeaponAnim)engine.pfnWeaponAnim(sequence,body);}
}
namespace b1_event_fixture {
unsigned checks{},failures{};
void Check(bool value,const char* text){++checks;if(!value){++failures;std::cerr<<"FAIL "<<text<<'\n';}}
bool Near(float a,float b){return std::abs(a-b)<.0001f;}
void Tests()
{
 using namespace csol;using namespace csol::client;using namespace fixture;Setup();
 for(int id:{191,244})for(bool localEvent:{false,true})for(bool bcs:{false,true})for(bool right:{false,true})for(bool smoke:{false,true})
 {
  current1.id=activeId=id;current1.state=1;allow=true;hand=right;choice=0;
  if(GunSmokeEnabled()!=smoke)commands.at("gunsmoke")();
  anim=-1;vm.curstate.effects=0;sprites.clear();rng.clear();rngKinds.clear();paths.clear();models.clear();const int old=calls;
  event_args_t a{};a.entindex=localEvent?1:2;a.origin[0]=100;a.origin[1]=200;a.origin[2]=300;
  a.velocity[0]=4;a.velocity[1]=8;a.velocity[2]=12;a.angles[0]=10;a.angles[1]=20;a.angles[2]=30;
  a.iparam1=125;a.iparam2=-250;a.fparam1=.01f;a.fparam2=.02f;a.bparam1=bcs;
  const bool visible=PlayBalrog1FireEvent(&a);
  Check(visible==localEvent,"only current local B1 presents event");
  Check(anim==(localEvent?(bcs?3:2):-1)&&(!localEvent||body==2),"original base/BCS animation2/3 body2");
  Check(Near(angle[0],11.25f)&&Near(angle[1],17.5f),"original integer punch added before vectors");
  Check(calls==old+1&&sound==(bcs?"weapons/balrog1-2.wav":"weapons/balrog1-1.wav")&&channel==CHAN_WEAPON&&volume==1&&Near(attenuation,.6f)&&pitch==94,"exact original spatial sound");
  Check(shellModel>0&&models[shellModel]=="models/pshell.mdl"&&life==2&&bounce==1,"original pistol shell model and callback lifetime");
  Check(shell.entity.baseline.angles[0]==10&&shell.entity.baseline.angles[1]==15&&shell.entity.baseline.angles[2]==20,"original spin5");
  Check(Near(velocity[0],localEvent?67.125f:89.5f)&&Near(velocity[1],localEvent?(right?55.5f:-49.5f):74.f)&&Near(velocity[2],localEvent?123.25f:131.f),"B1 shell speed factor and local Z offset");
  if(localEvent)Check(origin[0]==110&&origin[1]==120&&origin[2]==130,"original B1 shell attachment1");
  Check(sprites.size()==unsigned(localEvent&&smoke)*3,"exact three smoke layers only for enabled local view");
  if(localEvent&&smoke)
  {
   Check(sprites[0].path=="sprites/pistol_smoke2.spr"&&sprites[1].path=="sprites/wall_puff1.spr"&&sprites[2].path=="sprites/wall_puff1.spr","original separate smoke types3/2/2");
   for(unsigned i=0;i<3;++i)
   {
    const auto& t=sprites[i].temp;const int shade=i==0?10:i==1?15:25;
    Check(sprites[i].fps==35&&t.entity.curstate.renderamt==150&&t.entity.curstate.rendercolor.r==shade&&t.entity.curstate.rendercolor.g==shade&&t.entity.curstate.rendercolor.b==shade,"original layer color, alpha and framerate");
    Check(Near(t.entity.curstate.scale,i==0?.3125f:i==1?.375f:.25f)&&t.callback&&t.hitcallback,"original layer scale and update/collision callbacks");
    Check(Near(t.entity.baseline.origin[0],(i==0?0.f:i==1?25.f:50.f)+3.6f)&&Near(t.entity.baseline.origin[1],7.2f)&&Near(t.entity.baseline.origin[2],6.f),"original distinct smoke initial speed and inherited velocity");
   }
  }
  current1.id=activeId=29;anim=-1;vm.curstate.effects=0;const int before=calls;const auto beforeSprites=sprites.size();
  PlayBalrog1FireEvent(&a);
  Check(anim==-1&&vm.curstate.effects==0&&sprites.size()==beforeSprites&&calls==before+1,"late event preserves spatial sound without touching selected knife");
 }
 const int old=calls;event_args_t bad{};bad.entindex=33;PlayBalrog1FireEvent(&bad);bad.entindex=1;bad.fparam1=std::numeric_limits<float>::quiet_NaN();PlayBalrog1FireEvent(&bad);PlayBalrog1FireEvent(nullptr);
 Check(calls==old,"invalid B1 event never calls native sound");
}
}
int main(){using namespace b1_event_fixture;try{Tests();}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}std::cout<<"{\"checks\":"<<checks<<",\"failures\":"<<failures<<"}\n";return failures?1:0;}
