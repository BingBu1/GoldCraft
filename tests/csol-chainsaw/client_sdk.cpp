// SPDX-License-Identifier: GPL-3.0-or-later
// Actual production predictor, shared type41 effect and module registry.
#define SKULL3_CLIENT_EVENTS_NO_MAIN
#define presented Skull3PresentedForChainsaw
#define rejected Skull3RejectedForChainsaw
#define FireEvent Skull3EventForChainsaw
#define FindWeaponDefinition Skull3DefinitionForChainsaw
#include "../csol-skull3/client_events.cpp"
#undef FindWeaponDefinition
#undef FireEvent
#undef rejected
#undef presented
namespace csol::client {const WeaponDefinition* FindWeaponDefinition(int);}
#include "../../native/csol/client/weapons/chainsaw.cpp"

namespace chainsaw_client_fixture {
unsigned checks{},failures{},stock{},reconciles{},traces{},pushes{},pops{},stopCalls{},crtCalls{};
float clLw=1;
std::array<float,3> traceStart{},traceEnd{};
std::vector<std::pair<int,std::string>> stopped;
std::map<std::string,int(*)(const char*,int,void*)> messages;
csol::WeaponDefinition definition;
csol::WeaponCurrent current;
const csol::client::WeaponModule* module{};
void Check(bool value,const char* label)
{++checks;if(!value){++failures;std::cerr<<"FAIL "<<label<<'\n';}}
int __cdecl NativeCrt(){++crtCalls;return int(crtCalls%32768);}
int (__cdecl* crt)()=NativeCrt;
float __cdecl NativeFloat(unsigned,float a,float b){return (a+b)*.5f;}
}
namespace csol::client {
const WeaponDefinition* FindWeaponDefinition(int id)
{return id==193?&chainsaw_client_fixture::definition:Skull3DefinitionForChainsaw(id);}
const WeaponCurrent& CurrentExtendedWeapon(){return chainsaw_client_fixture::current;}
void ReconcileWeaponAnimation(int,int,int sequence,int body,bool)
{++chainsaw_client_fixture::reconciles;fixture::anim=sequence;fixture::body=body;}
}
namespace chainsaw_client_fixture {
using namespace csol;using namespace csol::client;
void Setup()
{
    fixture::Setup();
    definition.id=193;definition.name="weapon_chainsaw";definition.maxClip=200;definition.maxAmmo1=200;
    activeId=193;current.id=193;current.state=1;allow=true;
    engine.pfnGetCvarFloat=[](const char* name){return !std::strcmp(name,"cl_lw")?clLw:1.f;};
    engine.pfnHookUserMsg=[](const char* name,int(*fn)(const char*,int,void*)){messages[name]=fn;return 1;};
    fixture::ev.EV_StopSound=[](int entity,int channel,const char* sound){
        Check(entity==1&&channel==0,"stop uses original owner and CHAN_AUTO");
        stopped.emplace_back(channel,sound);++stopCalls;};
    fixture::ev.EV_SetUpPlayerPrediction=[](int,int){};
    fixture::ev.EV_PushPMStates=[](){++pushes;};fixture::ev.EV_PopPMStates=[](){++pops;};
    fixture::ev.EV_SetSolidPlayers=[](int){};fixture::ev.EV_SetTraceHull=[](int hull){Check(hull==2,"visual trace hull2");};
    fixture::ev.EV_PlayerTrace=[](float* start,float* end,int flags,int ignored,pmtrace_t* hit){
        Check(flags==16&&ignored==-1,"original visual trace flags");++traces;
        std::copy_n(start,3,traceStart.begin());std::copy_n(end,3,traceEnd.begin());
        *hit={};hit->fraction=1;std::copy_n(end,3,hit->endpos);};
    fixture::ev.EV_GetPhysent=[](int)->physent_t*{return nullptr;};
    api->GetClientBase=[]()->void*{return reinterpret_cast<void*>(0x10000000);};
    api->ResolveGameSymbol=[](void*,const char* name,mh_gamesymbol_kind_t,void** value){
        if(!std::strcmp(name,"UTIL_SharedRandomFloat"))*value=reinterpret_cast<void*>(&NativeFloat);
        else if(!std::strcmp(name,"CSOL_ClientCRTRand"))*value=&crt;
        else return MH_GAMESYMBOL_SYMBOL_NOT_FOUND;
        return MH_GAMESYMBOL_OK;};
    InitializeSharedRandom();
    downstream.HUD_PostRunCmd=[](local_state_t* from,local_state_t* to,usercmd_t*,int,double,unsigned){
        Check(from->client.m_iId==0,"stock predictor cannot see extended weapon ID");++stock;*to=*from;
        to->client.viewmodel=999;to->client.weaponanim=99;to->client.vuser4[1]=999;};
    module=FindWeaponModule(193);Check(module&&module->predict,"actual registered chainsaw module");module->initialize();
    Check(fixture::hooks.count("events/chainsaw.sc")==1&&messages.count("CSOChainStop")==1,"one fire and reliable stop handler");
    Check(module->ammoRect.left==0&&module->ammoRect.right==24&&module->ammoRect.top==226&&module->ammoRect.bottom==250,
        "original fuel HUD rectangle");
}
local_state_t State(int fuel=10,int ammunition=50)
{
    local_state_t state{};state.client.m_iId=193;state.client.health=100;state.client.iuser3=1;
    state.client.flags=FL_ONGROUND;state.client.viewmodel=12;state.client.weaponanim=1;state.client.fov=90;
    state.client.vuser4[1]=float(ammunition);
    auto& weapon=state.weapondata[ActiveWeaponSlot];weapon.m_iId=193;weapon.m_iClip=fuel;
    weapon.iuser1=chainsaw::PredictionTag;
    const auto count=balrog::PackCount(0);weapon.fuser2=count.low;weapon.fuser3=count.high;
    const auto clock=balrog::PackAccuracy(0.f);weapon.m_flPumpTime=clock.low;weapon.m_fNextAimBonus=clock.high;
    weapon.m_flNextPrimaryAttack=weapon.m_flNextSecondaryAttack=weapon.m_flTimeWeaponIdle=-.001f;
    return state;
}
local_state_t Predict(local_state_t input,int buttons,int run=1)
{
    local_state_t out{};usercmd_t command{};command.buttons=short(buttons);command.msec=10;
    Check(module->predict(&input,&out,&command,run,100.,123),"owned prediction accepted");
    Check(input.client.m_iId==193&&out.client.m_iId==193&&out.client.viewmodel==12,"native predictor identity/model restored");
    Check(command.buttons==buttons,"predictor preserves caller's command buttons");
    return out;
}
void Run()
{
    Setup();auto start=Predict(State(),IN_ATTACK);
    Check(start.weapondata[0].m_iClip==10&&(start.weapondata[0].m_iWeaponState&3)==1&&fixture::anim==3,
        "startup animates without consuming fuel");
    start.weapondata[0].m_flNextPrimaryAttack=-.001f;
    const auto priorCrt=crtCalls;auto loop=Predict(start,IN_ATTACK);
    Check(loop.weapondata[0].m_iClip==9&&fixture::anim==4&&crtCalls==priorCrt+4,
        "first running contact consumes fuel then original four CRT values");
    for(int fuel:{0,10}) {
        const auto before=stopCalls;auto swing=Predict(State(fuel),IN_ATTACK2);
        Check(swing.weapondata[0].m_iClip==fuel&&(swing.weapondata[0].m_iWeaponState&3)==2&&stopCalls==before+2,
            "secondary consumes no fuel and stops only original loops");
        Check(fixture::anim==(fuel?8:10)-chainsaw::SwingBit(123),"original seeded slash animation");
    }
    auto reload=Predict(State(20),IN_RELOAD);
    Check(reload.weapondata[0].m_fInReload&&fixture::anim==6&&reload.client.m_flNextAttack>2.98f&&reload.client.m_flNextAttack<3.f,
        "reload arms actual native transfer deadline");
    reload.client.m_flNextAttack=-.001f;reload=Predict(reload,0);
    Check(reload.weapondata[0].m_iClip==70&&reload.client.vuser4[1]==0&&!reload.weapondata[0].m_fInReload,
        "reload moves reserve into fuel exactly once");
    const auto before=stopCalls;start.weapondata[0].m_flTimeWeaponIdle=-.001f;
    auto idle=Predict(start,0);Check(fixture::anim==5&&stopCalls==before+2&&(idle.weapondata[0].m_iWeaponState&3)==0,
        "released running saw spins down and stops idle/loop once");
    unsigned char version=1;const auto stop=messages.at("CSOChainStop");
    const auto packets=stopCalls;stop("CSOChainStop",0,&version);version=2;stop("CSOChainStop",1,&version);
    Check(stopCalls==packets,"malformed and unknown stop packets cannot act");
    clLw=0;version=1;stop("CSOChainStop",1,&version);Check(stopCalls==packets+2,"server stop works with prediction disabled");
    const auto authoritative=Predict(State(10),IN_ATTACK);Check(authoritative.weapondata[0].m_iClip==10,"cl_lw0 leaves fuel authoritative");clLw=1;
    for(int phase:{0,1,2}) {
        event_args_t event{};event.entindex=2;event.bparam1=phase==2;event.bparam2=phase==1;
        const auto traceCount=traces;const auto sounds=fixture::calls;
        fixture::hooks.at("events/chainsaw.sc")(&event);
        Check(fixture::calls==sounds+1&&fixture::volume==1&&fixture::attenuation==.4f,
            "remote event owns one original spatial sound");
        Check(traces==traceCount+(phase?1:0),"remote startup returns before trace; loop/slash trace once");
        Check(fixture::sound==chainsaw::Sounds[phase==2?12:phase==1?4:3],"remote event sample chosen by flags");
    }
    activeId=193;event_args_t event{};event.entindex=1;const auto sounds=fixture::calls;
    fixture::hooks.at("events/chainsaw.sc")(&event);
    Check(fixture::calls==sounds,"local event does not duplicate model5004 sounds");
    Check(traceEnd[0]-traceStart[0]==85.f&&pushes==pops,"short trace range and PM stack balance");
    const auto animations=reconciles;activeId=142;const auto smoke=fixture::sprites.size();
    fixture::hooks.at("events/chainsaw.sc")(&event);
    Check(reconciles==animations&&fixture::sprites.size()==smoke,"late chainsaw event cannot replace another gun presentation");
    Check(stopped.size()>=2&&stopped[0].second==chainsaw::Sounds[0]&&stopped[1].second==chainsaw::Sounds[4],
        "only original idle and attack loop are stopped");
}
}
int main()
{
    try {chainsaw_client_fixture::Run();std::cout<<"{\"checks\":"<<chainsaw_client_fixture::checks
        <<",\"failures\":"<<chainsaw_client_fixture::failures<<"}\n";return chainsaw_client_fixture::failures?1:0;}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}
}
