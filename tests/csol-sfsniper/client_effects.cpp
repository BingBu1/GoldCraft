// SPDX-License-Identifier: GPL-3.0-or-later
#define SKULL3_CLIENT_EVENTS_NO_MAIN
#include "../csol-skull3/client_events.cpp"
#include <beamdef.h>
namespace csol::client {
const WeaponCurrent& CurrentExtendedWeapon(){static WeaponCurrent current;return current;}
void ReconcileWeaponAnimation(int,int,int sequence,int body,bool){if(engine.pfnWeaponAnim)engine.pfnWeaponAnim(sequence,body);}
}
namespace rail_effect_fixture {
unsigned checks{},failures{},beams{},traces{},pushes{},pops{};BEAM beam{};
std::array<float,3> start{},end{},traceStart{},traceEnd{};
void Check(bool v,const char* label){++checks;if(!v){++failures;std::cerr<<"FAIL "<<label<<'\n';}}
void Run(){using namespace csol::client;fixture::Setup();activeId=181;
 fixture::fx.R_BeamPoints=[](float* a,float* b,int model,float life,float width,float amplitude,float brightness,float speed,int first,float rate,float r,float g,float blue)->BEAM*{
  ++beams;std::copy_n(a,3,start.begin());std::copy_n(b,3,end.begin());beam={};
  Check(model>0&&fixture::models.at(model)=="sprites/laserbeam.spr","original laser sprite");
  Check(life==1&&width==3&&amplitude==0&&brightness==128&&speed==0&&first==0&&rate==0,"original beam parameters");
  Check(r==0&&g==0&&blue==1,"unenhanced beam is blue");return &beam;};
 fixture::ev.EV_SetUpPlayerPrediction=[](int,int){};fixture::ev.EV_PushPMStates=[](){++pushes;};
 fixture::ev.EV_PopPMStates=[](){++pops;};fixture::ev.EV_SetSolidPlayers=[](int){};fixture::ev.EV_SetTraceHull=[](int){};
 fixture::ev.EV_GetPhysent=[](int)->physent_t*{return nullptr;};
 fixture::ev.EV_PlayerTrace=[](float* a,float* b,int flags,int ignored,pmtrace_t* tr){++traces;Check(flags==16&&ignored==-1,"common trace flags");
  std::copy_n(a,3,traceStart.begin());std::copy_n(b,3,traceEnd.begin());*tr={};tr->fraction=1;std::copy_n(b,3,tr->endpos);};
 event_args_t event{};event.entindex=1;event.origin[0]=100;event.origin[1]=200;event.origin[2]=300;
 event.angles[0]=10;event.angles[1]=20;event.iparam1=125;event.iparam2=125;event.fparam1=.02f;event.fparam2=.03f;
 Check(PlaySfsniperFireEvent(&event),"local event owns view");
 Check(start==std::array<float,3>{10,20,30},"local beam starts at attachment0");
 Check(end==std::array<float,3>{8292,200.f-.02f*8192,328.f+.03f*8192},"local endpoint retains original spread");
 Check(fixture::angle[0]==11.25f&&fixture::angle[1]==21.25f,"pitch fields map independently to original angles");
 Check(beam.flags==0x4c&&fixture::anim==-1&&!(fixture::vm.curstate.effects&EF_MUZZLEFLASH)&&fixture::sprites.empty(),"no invented local animation muzzle or shell");
 Check(fixture::sound=="weapons/sfsniper-1.wav"&&fixture::channel==CHAN_WEAPON&&fixture::volume==1&&
  fixture::attenuation==std::bit_cast<float>(0x3f051eb8u)&&fixture::pitch==94,"original sound and randomized pitch range");
 for(int duck:{0,1}){event.entindex=2;event.ducking=duck;Check(!PlaySfsniperFireEvent(&event),"remote does not own view");
  Check(start==std::array<float,3>{140,200,300.f+(duck?12.f:17.f)-(duck?3.f:9.f)},"remote beam original forward and vertical offset");
  Check(end[0]==start[0]+8192&&end[1]==start[1]&&end[2]==start[2],"remote beam endpoint uses forward only");}
 Check(pushes==pops&&traces>0,"trace state is balanced");
 const auto n=beams;event.fparam1=NAN;Check(!PlaySfsniperFireEvent(&event)&&beams==n,"nonfinite packet cannot draw");
 event.fparam1=0;event.entindex=33;Check(!PlaySfsniperFireEvent(&event)&&beams==n,"invalid owner cannot draw");
}
}
int main(){rail_effect_fixture::Run();std::cout<<"{\"checks\":"<<rail_effect_fixture::checks<<",\"failures\":"<<rail_effect_fixture::failures<<"}\n";return rail_effect_fixture::failures?1:0;}
