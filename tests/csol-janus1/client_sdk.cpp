// SPDX-License-Identifier: GPL-3.0-or-later
#define main JanusEffectBaseMain
#define FindWeaponDefinition Skull3DefinitionForJanus
#define presentedModel Skull3ModelForJanus
#define presented Skull3PresentedForJanus
#define rejected Skull3RejectedForJanus
#define FireEvent Skull3EventForJanus
#include "../csol-sfsniper/client_effects.cpp"
#undef FireEvent
#undef rejected
#undef presented
#undef presentedModel
#undef FindWeaponDefinition
#undef main
namespace csol::client {const WeaponDefinition* FindWeaponDefinition(int);}
#include "../../native/csol/client/weapons/janus1.cpp"
namespace janus_client_fixture {
unsigned checks{},failures{},reticles{},loads{},clears{},sounds{},stock{};float lw=1;csol::WeaponDefinition definition;
void Check(bool v,const char* label){++checks;if(!v){++failures;std::cerr<<"FAIL "<<label<<'\n';}}
float __cdecl NativeFloat(unsigned,float a,float b){return (a+b)*.5f;}
int __cdecl NativeCrt(){return 123;}int (__cdecl* crt)()=NativeCrt;
}
namespace csol::client {const WeaponDefinition* FindWeaponDefinition(int id){return id==228?&janus_client_fixture::definition:Skull3DefinitionForJanus(id);}}
namespace janus_client_fixture {
using namespace csol;using namespace csol::client;const WeaponModule* module{};
local_state_t State(int clip=5){local_state_t s{};s.client.m_iId=228;s.client.health=100;s.client.iuser3=1;s.client.flags=FL_ONGROUND;s.client.viewmodel=12;s.client.weaponanim=1;s.client.fov=90;s.client.vuser4[1]=3;auto& w=s.weapondata[0];w.m_iId=w.iuser1=228;w.m_iClip=clip;w.m_iWeaponState=1;w.m_flNextPrimaryAttack=w.m_flNextSecondaryAttack=w.m_flTimeWeaponIdle=-.001f;return s;}
local_state_t Step(local_state_t s,int keys,int run=1){local_state_t to{};usercmd_t cmd{};cmd.buttons=short(keys);cmd.msec=10;Check(module->predict(&s,&to,&cmd,run,100,123),"production predictor owns id228");Check(s.client.m_iId==228&&to.client.m_iId==228&&to.client.viewmodel==12,"identity/model survive stock downstream");Check(cmd.buttons==keys,"prediction preserves input");return to;}
void Run(){fixture::Setup();definition.id=228;definition.name="weapon_janus1";definition.maxClip=definition.maxAmmo1=5;activeId=228;
 engine.pfnGetCvarFloat=[](const char* n){return !std::strcmp(n,"cl_lw")?lw:1.f;};engine.pfnSPR_Load=[](const char* n){++loads;Check(!std::strcmp(n,"sprites/scope_vip_grenade.spr"),"original native crosshair");return 19;};
 engine.pfnSetCrosshair=[](int id,wrect_t rect,int r,int g,int b){if(id){++reticles;Check(id==19&&rect.left==0&&rect.right==256&&rect.top==0&&rect.bottom==256&&r==255&&g==255&&b==255,"native reticle pixels and colors");}else ++clears;};
 fixture::ev.EV_PlaySound=[](int,float*,int channel,const char* sound,float vol,float att,int,int pitch){++sounds;Check(channel==CHAN_WEAPON&&vol==1&&att==.8f&&pitch==100&&(!std::strcmp(sound,janus1::FireSounds[0])||!std::strcmp(sound,janus1::FireSounds[1])),"approved local/remote fire audio");};
 api->GetClientBase=[]()->void*{return reinterpret_cast<void*>(0x10000000);};api->ResolveGameSymbol=[](void*,const char* n,mh_gamesymbol_kind_t,void** p){if(!std::strcmp(n,"UTIL_SharedRandomFloat")){*p=reinterpret_cast<void*>(&NativeFloat);return MH_GAMESYMBOL_OK;}if(!std::strcmp(n,"CSOL_ClientCRTRand")){*p=&crt;return MH_GAMESYMBOL_OK;}return MH_GAMESYMBOL_SYMBOL_NOT_FOUND;};InitializeSharedRandom();
 downstream.HUD_PostRunCmd=[](local_state_t* from,local_state_t* to,usercmd_t*,int,double,unsigned){Check(from->client.m_iId==0,"extended ID hidden from stock predictor");++stock;*to=*from;to->client.viewmodel=99;to->client.weaponanim=99;};
 module=FindWeaponModule(228);Check(module&&module->predict,"static weapon module registered");module->initialize();module->videoInit();Check(loads==0,"video init ahead of the resource mount must not open the JANUS reticle");Check(fixture::hooks.count("events/janus1.sc")==1,"original event registered once");
 Check(module->ammoKind==hud_style::AmmoKind::Total&&std::string(module->ammoSprite)=="sprites/csol/640hud7.spr"&&module->ammoRect.left==192&&module->ammoRect.right==216&&module->ammoRect.top==124&&module->ammoRect.bottom==148&&!module->dynamicCrosshair,"original single grenade ammo icon");
 auto out=Step(State(),IN_ATTACK);Check(out.weapondata[0].m_iClip==4&&out.client.weaponanim==2&&out.weapondata[0].m_flNextPrimaryAttack==2.83f-.01f,"normal shot and deadline");Check(out.client.vuser4[1]==3,"reserve not transferred into fake reload");
 Check(loads==1,"first equipped update obtains the mounted reticle once");
 auto last=Step(State(1),IN_ATTACK);Check(last.weapondata[0].m_iClip==0&&last.client.weaponanim==3&&last.weapondata[0].m_flNextPrimaryAttack==1.03f-.01f,"last shot sequence and clock");
 auto wait=Step(out,IN_ATTACK);Check(wait.weapondata[0].m_iClip==4,"held attack observes deadline");
 auto s=State(0);s.weapondata[0].m_iWeaponState=7;s.weapondata[0].fuser1=5;out=Step(s,IN_ATTACK);Check(out.weapondata[0].m_iClip==0&&(out.client.weaponanim==8||out.client.weaponanim==9)&&out.weapondata[0].m_flNextPrimaryAttack==.33f-.01f,"crazy infinite fast fire");
 s=State();s.weapondata[0].m_iWeaponState=12;out=Step(s,IN_ATTACK2);Check(out.weapondata[0].m_iWeaponState==12,"secondary awaits original authoritative server state");
 s=State();s.weapondata[0].m_flTimeWeaponIdle=10;out=Step(s,IN_RELOAD);Check(out.weapondata[0].m_iClip==5&&!out.weapondata[0].m_fInReload,"empty original Reload leaf");
 auto idle=Step(State(),0);Check(idle.client.weaponanim==0&&idle.weapondata[0].m_flTimeWeaponIdle==20.f-.01f,"original idle sequence20");
 auto before=sounds;lw=0;out=Step(State(),IN_ATTACK);Check(out.weapondata[0].m_iClip==5&&sounds==before,"cl_lw0 retains server ammo and events");lw=1;out=Step(State(),IN_ATTACK,0);Check(out.weapondata[0].m_iClip==4&&sounds==before,"resimulation has no presentation side effects");
 s=State();s.client.health=0;out=Step(s,IN_ATTACK);Check(out.weapondata[0].m_iClip==5&&clears>0,"death clears native reticle");module->reset();Check(reticles>0,"crosshair became visible");
}
}
int main(){try{janus_client_fixture::Run();std::cout<<"{\"checks\":"<<janus_client_fixture::checks<<",\"failures\":"<<janus_client_fixture::failures<<"}\n";return janus_client_fixture::failures?1:0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}}
