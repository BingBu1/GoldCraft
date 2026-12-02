// SPDX-License-Identifier: GPL-3.0-or-later
// Actual message receiver and engine callback; no game process or resource I/O.
#include "../../native/csol/client/weapons/balrog1_attachment.cpp"
#include <cstring>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>

namespace csol::client { cl_enginefunc_t engine{}; }
namespace attachment_fixture {
using namespace csol::client;
unsigned checks{},failures{},allocations{},finds{},models{},diskReads{};
float clockValue{100}; bool missingOwner{},failedAllocation{},missingSprite{};
int modelIndex{19};
cl_entity_t owner{},local{}; model_t spriteModel{},ownerModel{};
efx_api_t effects{};event_api_t events{};
std::array<TEMPENTITY,520> temps;
std::array<float,3> allocatedPosition{};
std::function<void()> onFind,onModel,onOwner,onLocal,onClock,onAllocate;

void Check(bool value,const char* text)
{++checks;if(!value){++failures;std::cerr<<"FAIL "<<text<<'\n';}}
bool Near(float a,float b){return std::abs(a-b)<.00001f;}
void Once(std::function<void()>& hook)
{auto action=std::move(hook);hook={};if(action)action();}
void Foreign(TEMPENTITY*,float,float){}
void Setup()
{
 ResetBalrog1Attachments();std::fill(temps.begin(),temps.end(),TEMPENTITY{});owner={};local={};engine={};events={};effects={};
 allocations=finds=models=diskReads=0;clockValue=100;modelIndex=19;
 missingOwner=failedAllocation=missingSprite=false;
 onFind=onModel=onOwner=onLocal=onClock=onAllocate={};
 spriteModel={};spriteModel.type=mod_sprite;spriteModel.numframes=12;
 owner.model=&ownerModel;owner.index=77;owner.curstate.solid=SOLID_SLIDEBOX;
 owner.curstate.movetype=MOVETYPE_STEP;owner.curstate.messagenum=9;
 owner.origin[0]=100;owner.origin[1]=-200;owner.origin[2]=300;local.curstate.messagenum=9;
 engine.pEventAPI=&events;engine.pEfxAPI=&effects;
 events.EV_FindModelIndex=[](const char* path){++finds;Check(!std::strcmp(path,"sprites/flame_burn01.spr"),"original table34 sprite path");Once(onFind);return modelIndex;};
 engine.hudGetModelByIndex=[](int index)->model_t*{++models;Check(index==modelIndex,"resolved existing model index");Once(onModel);return missingSprite?nullptr:&spriteModel;};
 engine.GetEntityByIndex=[](int index)->cl_entity_t*{Check(index==owner.index,"signed target entity index");Once(onOwner);return missingOwner?nullptr:&owner;};
 engine.GetLocalPlayer=[]()->cl_entity_t*{Once(onLocal);return &local;};
 engine.GetClientTime=[](){Once(onClock);return clockValue;};
 engine.CL_LoadModel=[](const char*,int*)->model_t*{++diskReads;return nullptr;};
 effects.CL_TempEntAllocHigh=[](float* position,model_t* model)->TEMPENTITY*{
  Check(model==&spriteModel,"high priority allocator gets original precached model");
  std::copy_n(position,3,allocatedPosition.begin());
  if(failedAllocation)return nullptr;
  auto& result=temps.at(allocations++);result={};result.entity.model=model;
  std::copy_n(position,3,result.entity.origin);Once(onAllocate);return &result;
 };
}
std::array<unsigned char,15> Packet(int entity=77,int x=24,int y=-40,int z=56,int duration=100,int tag=-2)
{
 std::array<unsigned char,15> p{};p[0]=42;
 const auto word=[&](unsigned at,int value){p[at]=static_cast<unsigned char>(value);p[at+1]=static_cast<unsigned char>(unsigned(value)>>8);};
 word(1,entity);word(3,34);word(5,x);word(7,y);word(9,z);word(11,duration);word(13,tag);return p;
}
TEMPENTITY& Create(const std::array<unsigned char,15>& p=Packet())
{const auto count=allocations;Check(ConsumeBalrog1Attachment(int(p.size()),p.data()),"effect34 message consumed");Check(allocations==count+1,"one message allocates one independent effect");return temps.at(count);}
void Advance(TEMPENTITY& t){if(t.callback)t.callback(&t,.01f,clockValue);}
void Tests()
{
 Setup();PrepareBalrog1Attachments();Check(finds==1&&models==1&&!diskReads,"cold prepare only resolves cached resource");
 auto& t=Create();
 Check(finds==1&&models==1&&!diskReads,"hot message reuses model without load or file read");
 Check(t.clientIndex==77&&t.entity.curstate.iuser3==-2,"target and signed original tag retained");
 Check(t.entity.origin[0]==103&&t.entity.origin[1]==-205&&t.entity.origin[2]==307,"original initial origin is unrotated local offset");
 Check(t.tentOffset[0]==3&&t.tentOffset[1]==-5&&t.tentOffset[2]==7,"COORD decodes exact eighth units");
 Check(t.callback&&t.flags==(FTENT_PERSIST|FTENT_FADEOUT|FTENT_SPRANIMATE|FTENT_SPRANIMATELOOP|FTENT_CLIENTCUSTOM),"native animation/fade and custom arbitrary entity follow");
 Check(t.die==110&&t.fadeSpeed==1&&t.frameMax==12&&t.entity.curstate.frame==0&&t.entity.curstate.framerate==10,"original duration, animation and fade parameters");
 Check(t.entity.curstate.rendermode==kRenderTransAdd&&t.entity.curstate.renderfx==14&&t.entity.curstate.renderamt==254&&t.entity.baseline.renderamt==254&&t.entity.curstate.scale==.3f,"original additive fx14 alpha254 scale.3");
 owner.angles[1]=90;Advance(t);Check(Near(t.entity.origin[0],105)&&Near(t.entity.origin[1],-197)&&t.entity.origin[2]==307,"yaw90 rotates both local axes around owner");
 owner.origin[0]+=40;owner.origin[1]+=50;owner.origin[2]+=60;Advance(t);Check(Near(t.entity.origin[0],145)&&Near(t.entity.origin[1],-147)&&t.entity.origin[2]==367,"moving target carries the local attachment");
 const int firstToken=t.entity.curstate.iuser4;auto& second=Create(Packet(77,-64,16,32,8,32767));
 Check(t.die==110&&t.entity.curstate.iuser4==firstToken&&second.entity.curstate.iuser3==32767&&Near(second.die,100.8f),"new hit never clears preceding independent attachment");
 owner.player=1;owner.curstate.messagenum=8;const float x=t.entity.origin[0];Advance(t);
 Check((t.flags&FTENT_NOMODEL)&&t.entity.origin[0]==x&&t.die==110,"stale player packet hides without terminating");
 owner.curstate.messagenum=local.curstate.messagenum;Advance(t);Check(!(t.flags&FTENT_NOMODEL),"fresh player packet resumes original attachment");
 owner.player=0;owner.curstate.messagenum=1;Advance(t);Check(!(t.flags&FTENT_NOMODEL),"original flags2 zero does not gate nonplayers by packet number");
 auto& vertical=Create(Packet(77,0,0,80));owner.angles[1]=33.375f;Advance(vertical);
 Check(vertical.entity.origin[0]==owner.origin[0]&&vertical.entity.origin[1]==owner.origin[1]&&vertical.entity.origin[2]==owner.origin[2]+10,"zero horizontal offset preserves the original forced yaw calculation");
 Check(!diskReads&&finds==1&&models==1,"follow does no resource lookup or disk access");
 for(int mode=0;mode<5;++mode)
 {
  Setup();auto& a=Create();if(mode==0)missingOwner=true;if(mode==1)owner.model=nullptr;
  if(mode==2)owner.curstate.solid=SOLID_NOT;if(mode==3)owner.curstate.effects=EF_NODRAW;if(mode==4)owner.curstate.spectator=1;
  Advance(a);Check(a.die==-1&&(a.flags&FTENT_NOMODEL)&&!(a.flags&FTENT_FADEOUT),"retired or dead host target clears instead of fading onto another lease");
 }
 Setup();auto& owned=Create();auto& recycled=Create();recycled.callback=Foreign;recycled.entity.curstate.iuser4=987;recycled.die=345;
 ResetBalrog1Attachments();Check(owned.die==-1&&(owned.flags&FTENT_NOMODEL),"session reset retires owned attachment");
 Check(recycled.callback==Foreign&&recycled.die==345&&recycled.entity.curstate.iuser4==987,"session reset never mutates a recycled foreign temp slot");
 for(int stage=0;stage<6;++stage)
 {
  Setup();const auto reset=[](){ResetBalrog1Attachments();};
  if(stage==0)onFind=reset;if(stage==1)onModel=reset;if(stage==2)onOwner=reset;if(stage==3)onClock=reset;
  if(stage==4)onAllocate=reset;
  if(stage==5)onAllocate=[](){ResetBalrog1Attachments();temps[0].callback=Foreign;temps[0].entity.curstate.iuser4=99;temps[0].die=321;};
  auto p=Packet();ConsumeBalrog1Attachment(15,p.data());
  if(stage<4)Check(allocations==0,"reset during engine resolution aborts before allocation");
  if(stage==4)Check(temps[0].die==-1&&(temps[0].flags&FTENT_NOMODEL)&&!temps[0].callback,"reset during allocation retires only unclaimed return");
  if(stage==5)Check(temps[0].die==321&&temps[0].callback==Foreign&&temps[0].entity.curstate.iuser4==99,"nested allocation reuse preserves foreign owner");
 }
 Setup();auto& resetFollow=Create();owner.player=1;onLocal=[](){ResetBalrog1Attachments();};Advance(resetFollow);
 Check(resetFollow.die==-1&&(resetFollow.flags&FTENT_NOMODEL),"reset inside follow cannot resurrect cleared effect");
 Setup();onAllocate=[](){Create(Packet(77,1,2,3,4,5));};auto nested=Packet();ConsumeBalrog1Attachment(15,nested.data());auto& outer=temps[0];
 Check(allocations==2&&outer.callback&&temps[1].callback&&outer.entity.curstate.iuser4!=temps[1].entity.curstate.iuser4,"nested message allocations retain independent ownership");
 ResetBalrog1Attachments();Check(temps[0].die==-1&&temps[1].die==-1,"reset visits both nested allocations");
 Setup();failedAllocation=true;auto p=Packet();ConsumeBalrog1Attachment(15,p.data());Check(!allocations,"engine pool exhaustion creates no record");
 for(int mode=0;mode<4;++mode)
 {
  Setup();if(mode==0)modelIndex=0;if(mode==1)missingSprite=true;if(mode==2)spriteModel.type=mod_studio;if(mode==3)spriteModel.numframes=0;
  ConsumeBalrog1Attachment(15,p.data());Check(!allocations&&!diskReads,"missing or invalid precached sprite creates no effect and performs no I/O");
 }
 Setup();auto bad=Packet();bad[0]=4;Check(!ConsumeBalrog1Attachment(15,bad.data()),"unrelated subtype remains in user message chain");
 bad=Packet();bad[3]=78;Check(!ConsumeBalrog1Attachment(15,bad.data()),"another attachment resource is not claimed");
 Check(!ConsumeBalrog1Attachment(15,nullptr),"null buffer ignored safely");
 bad=Packet();for(int size=5;size<=16;++size)if(size!=15)Check(ConsumeBalrog1Attachment(size,bad.data()),"malformed recognized payload consumed without read past extent");
 for(int index:{0,-1}){bad=Packet(index);ConsumeBalrog1Attachment(15,bad.data());}
 bad=Packet(77,1,2,3,-1);ConsumeBalrog1Attachment(15,bad.data());
 clockValue=std::numeric_limits<float>::infinity();ConsumeBalrog1Attachment(15,p.data());
 Check(!allocations,"invalid owner, duration or time never allocates");
 Setup();for(unsigned i=0;i<512;++i)Create();ConsumeBalrog1Attachment(15,p.data());Check(allocations==512,"ownership pool has a fixed bounded capacity");
 ResetBalrog1Attachments();Check(std::all_of(temps.begin(),temps.begin()+512,[](const auto& a){return a.die==-1&&(a.flags&FTENT_NOMODEL);}),"reset retires the complete bounded pool");
}
void Original(const char* path)
{
 std::ifstream input(path);Check(bool(input),"original instruction replay fixture exists");
 float yaw{},ox{},oy{},oz{};int x{},y{},z{};std::uint32_t ex{},ey{},ez{};unsigned rows{};
 while(input>>yaw>>ox>>oy>>oz>>x>>y>>z>>ex>>ey>>ez)
 {
  Setup();owner.angles[1]=yaw;owner.origin[0]=ox;owner.origin[1]=oy;owner.origin[2]=oz;
  auto& a=Create(Packet(77,x,y,z));Advance(a);
  Check(std::bit_cast<std::uint32_t>(a.entity.origin[0])==ex&&std::bit_cast<std::uint32_t>(a.entity.origin[1])==ey&&std::bit_cast<std::uint32_t>(a.entity.origin[2])==ez,"all coordinate bits match original x86 follow instructions");++rows;
 }
 Check(rows>0,"original replay rows actually consumed");
}
}
int main(int argc,char** argv)
{
 using namespace attachment_fixture;
 try{Tests();if(argc>1)Original(argv[1]);}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}
 std::cout<<"{\"checks\":"<<checks<<",\"failures\":"<<failures<<"}\n";return failures?1:0;
}
