// SPDX-License-Identifier: GPL-3.0-or-later
#define main SfsniperEffectFixtureMain
#define FindWeaponDefinition Skull3DefinitionForRail
#define presentedModel Skull3ModelForRail
#define presented Skull3PresentedForRail
#define rejected Skull3RejectedForRail
#define FireEvent Skull3EventForRail
#include "client_effects.cpp"
#undef FireEvent
#undef rejected
#undef presented
#undef presentedModel
#undef FindWeaponDefinition
#undef main
namespace csol::client {
const WeaponDefinition* FindWeaponDefinition(int);
ref_params_t view{};
int ActiveWeaponHudId(){return activeId;}
int WeaponFieldOfView(){return 90;}
unsigned scopeLoads{};
bool PrepareSfsniperScope(){++scopeLoads;return true;}
void ResetSfsniperScope(){}
void AdvanceSfsniperScope(float){}
void HideSfsniperScope(){}
bool DrawSfsniperScope(int,int,bool,float){return true;}
}
#include "../../native/csol/client/weapons/sfsniper.cpp"
namespace rail_client_fixture {
unsigned checks{},failures{},stock{},stops{},forwarded{};float lw=1;csol::WeaponDefinition definition;
std::map<std::string,pfnUserMsgHook> messages;
void Check(bool v,const char* label){++checks;if(!v){++failures;std::cerr<<"FAIL "<<label<<'\n';}}
int Forward(const char*,int,void*){++forwarded;return 7;}
}
namespace csol::client {
const WeaponDefinition* FindWeaponDefinition(int id){return id==181?&rail_client_fixture::definition:Skull3DefinitionForRail(id);}
}
namespace rail_client_fixture {
using namespace csol;using namespace csol::client;
const WeaponModule* module{};
float __cdecl NativeFloat(unsigned,float a,float b){return (a+b)*.5f;}
int __cdecl NativeCrt(){return 123;}
int (__cdecl* nativeCrt)()=NativeCrt;
local_state_t State(int ammo=5){local_state_t s{};s.client.m_iId=181;s.client.health=100;s.client.iuser3=1;
 s.client.flags=FL_ONGROUND;s.client.viewmodel=12;s.client.weaponanim=2;s.client.fov=90;s.client.vuser4[1]=3;
 auto& w=s.weapondata[ActiveWeaponSlot];w.m_iId=181;w.m_iClip=ammo;w.iuser1=181;
 w.m_flNextPrimaryAttack=w.m_flNextSecondaryAttack=w.m_flTimeWeaponIdle=-.001f;return s;}
local_state_t Predict(local_state_t s,int keys,int run=1){local_state_t to{};usercmd_t cmd{};cmd.buttons=short(keys);cmd.msec=10;
 Check(module->predict(&s,&to,&cmd,run,100,123),"owned native predictor accepted");
 Check(s.client.m_iId==181&&to.client.m_iId==181&&to.client.viewmodel==12,"downstream identity restored");
 Check(cmd.buttons==keys,"caller input unchanged");return to;}
void Run(){fixture::Setup();definition.id=181;definition.name="weapon_sfsniper";definition.maxClip=definition.maxAmmo1=20;activeId=181;
 engine.pfnGetCvarFloat=[](const char* n){return !std::strcmp(n,"cl_lw")?lw:1.f;};
 api->HookUserMsg=[](const char* n,pfnUserMsgHook fn)->pfnUserMsgHook{messages[n]=fn;return Forward;};
 fixture::ev.EV_StopSound=[](int owner,int channel,const char* sample){Check(owner>=1&&owner<=32&&(channel==0||channel==1)&&
 (!std::strcmp(sample,sfsniper::IdleSound)||!std::strcmp(sample,sfsniper::InsightSound)),"original stop owner/channel/sample");++stops;};
 api->GetClientBase=[]()->void*{return reinterpret_cast<void*>(0x10000000);};
 api->ResolveGameSymbol=[](void*,const char* n,mh_gamesymbol_kind_t,void** value){
 if(!std::strcmp(n,"UTIL_SharedRandomFloat"))*value=reinterpret_cast<void*>(&NativeFloat);
 else if(!std::strcmp(n,"CSOL_ClientCRTRand"))*value=&nativeCrt;else return MH_GAMESYMBOL_SYMBOL_NOT_FOUND;
 return MH_GAMESYMBOL_OK;};InitializeSharedRandom();
 downstream.HUD_PostRunCmd=[](local_state_t* from,local_state_t* to,usercmd_t*,int,double,unsigned){
 Check(from->client.m_iId==0,"stock predictor isolated from extended ID");++stock;*to=*from;to->client.viewmodel=99;to->client.weaponanim=99;to->client.vuser4[1]=99;};
 module=FindWeaponModule(181);Check(module&&module->predict,"actual production module registered");module->initialize();
 Check(messages.count("MPToCL")==1&&fixture::hooks.count("events/sfsniper.sc")==1,"one chained message and original event");
 Check(module->ammoKind==hud_style::AmmoKind::Total&&!std::strcmp(module->ammoSprite,"sprites/csol/640hud2.spr")&&module->ammoRect.left==221&&module->ammoRect.right==245&&
 module->ammoRect.top==72&&module->ammoRect.bottom==96&&!module->dynamicCrosshair,"original single-count railbeam HUD and hidden dynamic crosshair");
 activeId=0;
 module->videoInit();
 Check(scopeLoads==0,"unmounted video initialization does not open scope textures");
 WeaponCurrent received{};received.id=181;received.state=1;module->receive(received);module->receive(received);
 Check(scopeLoads==1,"receiving the equipped railgun prepares the mounted atlas once");
 activeId=181;module->videoInit();
 Check(scopeLoads==2,"video change restores the equipped scope");
 auto s=State();for(int fov:{90,35,15}){s.client.fov=float(fov);s=Predict(s,IN_ATTACK2);
 Check(s.client.fov==sfsniper::NextFov(fov)&&s.weapondata[0].m_flNextSecondaryAttack==float(.3)-.01f,"original zoom cycle and predicted clock");s.weapondata[0].m_flNextSecondaryAttack=-.001f;}
 s=State();s.client.fov=35;s.client.punchangle[0]=1.25f;auto shot=Predict(s,IN_ATTACK);
 Check(shot.weapondata[0].m_iClip==4&&shot.client.vuser4[1]==3&&shot.client.weaponanim==1,"fire consumes only clip and uses native sequence1");
 Check(shot.client.fov==90&&shot.weapondata[0].m_fInZoom&&shot.weapondata[0].m_iWeaponState==35,"fire preserves original zoom resume state");
 Check(shot.client.punchangle[0]==-.75f&&shot.weapondata[0].m_flNextPrimaryAttack==2.6f-.01f&&
 shot.weapondata[0].m_flNextSecondaryAttack==2.6f-.01f&&shot.weapondata[0].m_flTimeWeaponIdle==2.6f-.01f,"original three fire clocks and recoil");
 auto waiting=Predict(shot,IN_ATTACK);Check(waiting.weapondata[0].m_iClip==4,"held fire waits for original deadline");
 shot.weapondata[0].m_flNextPrimaryAttack=0;auto resumed=Predict(shot,0);Check(resumed.client.fov==35&&!resumed.weapondata[0].m_fInZoom,"base frame restores zoom before input");
 auto empty=Predict(State(0),IN_ATTACK);Check(empty.weapondata[0].m_iClip==0&&empty.weapondata[0].m_flNextPrimaryAttack==float(.4)-.01f,"empty fire uses .4 deadline");
 s=State(2);s.weapondata[0].m_flTimeWeaponIdle=4;auto reloaded=Predict(s,IN_RELOAD);
 Check(reloaded.weapondata[0].m_iClip==2&&reloaded.client.vuser4[1]==3&&!reloaded.weapondata[0].m_fInReload,"Reload remains empty; no fabricated reserve transfer");
 auto idle=Predict(State(),0);Check(idle.client.weaponanim==0&&idle.weapondata[0].m_flTimeWeaponIdle==60.f-.01f,"original idle sequence/time");
 lw=0;auto auth=Predict(State(),IN_ATTACK);Check(auth.weapondata[0].m_iClip==5,"cl_lw0 keeps authoritative clip");lw=1;
 auto noEffects=Predict(State(),IN_ATTACK,0);Check(noEffects.weapondata[0].m_iClip==4,"resimulation preserves deterministic prediction");
 const auto before=stops;unsigned char packet[]{79,1,0,0,0};std::vector<unsigned char> stop(packet,packet+5);
 for(const char* p=sfsniper::IdleSound;*p;++p)stop.push_back(*p);stop.push_back(0);
 Check(messages.at("MPToCL")("MPToCL",int(stop.size()),stop.data())==1&&stops==before+1,"original MPToCL79 stops exact sound");
 unsigned char unrelated[]{42};Check(messages.at("MPToCL")("MPToCL",1,unrelated)==7&&forwarded==1,"unrelated messages retain previous consumer");
 unsigned char hint[]{85,1};messages.at("MPToCL")("MPToCL",2,hint);Check(targetHint,"MPToCL85 target bool received");
 hint[1]=2;messages.at("MPToCL")("MPToCL",2,hint);Check(targetHint,"malformed bool cannot alter target state");
}
}
#ifndef CSOL_SFSNIPER_CLIENT_NO_MAIN
int main(){try {rail_client_fixture::Run();std::cout<<"{\"checks\":"<<rail_client_fixture::checks<<",\"failures\":"<<rail_client_fixture::failures<<"}\n";return rail_client_fixture::failures?1:0;} catch(const std::exception& error){std::cerr<<error.what()<<'\n';std::cout<<"{\"checks\":0,\"failures\":1}\n";return 2;}}

#endif
