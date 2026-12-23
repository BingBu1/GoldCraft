// SPDX-License-Identifier: GPL-3.0-or-later
// Link the complete production predictors and actual BeamWeaponState against
// matching SDK structures. Engine animation requests and render commits are
// deliberately separate, as in matched HW pfnWeaponAnim at 0x101963e0.
#include "../../native/csol/client/weapons/cannon.hpp"
#include "../../native/csol/client/weapons/beamgun.hpp"
#include "../../native/csol/client/weapons/weapon_inventory.hpp"
#include "../../native/csol/client/weapons/weapon_module.hpp"
#include "../../native/csol/weapons/cannon.hpp"
#include "../../native/csol/weapons/beamgun_prediction.hpp"
#include <event_api.h>
#include <r_efx.h>
#include <in_buttons.h>
#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

namespace csol::client {
cl_enginefunc_t engine{};
cl_exportfuncs_t downstream{};
ref_params_t view{};
metahook_api_t* api{};
bool HumanKickActive(){return false;}
int activeId{};
int ActiveWeaponHudId(){return activeId;}
bool registered=true;
const WeaponDefinition* FindWeaponDefinition(int id)
{
    static const WeaponDefinition cannonDef{144,0,1,0,-1,20,-1,20,0,"weapon_cannon"};
    static const WeaponDefinition beamDef{725,0,1,0,-1,200,-1,80,0,"weapon_beamgun"};
    static const WeaponDefinition beamLEDef{726,0,1,0,-1,200,-1,80,0,"weapon_beamgunle"};
    if(!registered)return nullptr;
    return id==144?&cannonDef:id==725?&beamDef:id==726?&beamLEDef:nullptr;
}
int CameraIsThirdPerson(){return 0;}
void ForgetSceneEntity(const cl_entity_t*){}
void ResetBeamScope(){}
void DrawBeamScope(int,int,int,float){}
bool CharacterSkillInfiniteAmmoFor(int){return false;}
bool DrawCharacterSkillInfiniteAmmo(int,int,int,int,int,int){return false;}
}

namespace {
using namespace csol;
using namespace csol::client;
int checks{},failures{},sounds{},downstreamCalls{},requested=-1;
std::string caseName;
std::vector<int> requests;
cl_entity_t model{},local{};
event_api_t events{};
efx_api_t effects{};
bool haveViewmodel=true;
void Check(bool condition,const char* message)
{
    ++checks;
    if(!condition){++failures;std::cerr<<"FAIL "<<caseName<<": "<<message<<'\n';}
}
bool Near(float first,float second){return std::abs(first-second)<.0001f;}
void DeferredAnimate(int sequence,int body)
{
    Check(body==(haveViewmodel?7:0),"animation preserves selected body");
    requested=sequence;requests.push_back(sequence);
    // Never acknowledge the request through model.curstate.sequence here.
}
void RenderCommit(){if(requested>=0)model.curstate.sequence=requested;}
void Downstream(local_state_t* from,local_state_t* to,usercmd_t*,int,double,unsigned)
{
    Check(from->client.m_iId==0,"extended ID masked for stock prediction");
    ++downstreamCalls;*to=*from;
    to->client.viewmodel=99;to->client.weaponanim=99;
    to->client.m_flNextAttack=99;to->client.iuser3=99;to->client.vuser4[1]=99;
}
struct Weapon {
    int id,draw,idle,shoot,capacity;
    bool(*predict)(local_state_t*,local_state_t*,usercmd_t*,int,double,unsigned);
    void(*reset)();
};
constexpr Weapon weapons[]{
    {144,2,0,1,20,PredictCannon,ResetCannon},
    {725,BeamDraw,BeamIdle,BeamShoot,80,PredictBeamgun,ResetBeamgun},
    {726,BeamDraw,BeamIdle,BeamShoot,80,PredictBeamgun,ResetBeamgun}};
void Begin(const Weapon& weapon,const char* name,int rendered=-1)
{
    caseName=std::to_string(weapon.id)+"/"+name;
    activeId=weapon.id;
    const auto* module=FindWeaponModule(activeId);
    Check(module&&module->predict==weapon.predict,"production weapon registration");
    weapon.reset();registered=true;requests.clear();requested=-1;sounds=0;
    haveViewmodel=true;model.curstate.sequence=rendered<0?weapon.draw:rendered;
}
local_state_t State(const Weapon& weapon,bool deploy=false)
{
    local_state_t state{};
    state.client.m_iId=weapon.id;state.client.health=100;state.client.iuser3=1;
    state.client.flags=FL_ONGROUND;state.client.viewmodel=12;
    state.client.weaponanim=weapon.draw;state.client.vuser4[1]=200;
    state.client.m_flNextAttack=deploy?.5f:0;
    auto& data=state.weapondata[ActiveWeaponSlot];
    data.m_iId=weapon.id;data.m_iClip=weapon.capacity;
    data.m_flNextPrimaryAttack=data.m_flNextSecondaryAttack=-.001f;
    data.m_flTimeWeaponIdle=20;return state;
}
local_state_t Predict(const Weapon& weapon,local_state_t state,int buttons=0,int run=1,int msec=10)
{
    local_state_t result{};usercmd_t command{};
    command.buttons=short(buttons);command.msec=byte(msec);
    const auto source=state.client;
    const int previous=downstreamCalls;
    Check(weapon.predict(&state,&result,&command,run,10,123),"production predictor accepts registered identity");
    Check(downstreamCalls==previous+1,"stock predictor called once");
    Check(state.client.m_iId==source.m_iId&&result.client.m_iId==source.m_iId,"identity restored");
    Check(result.client.viewmodel==source.viewmodel&&result.client.iuser3==source.iuser3,"viewmodel and authority flags restored");
    Check(result.playerstate.oldbuttons==buttons,"command buttons propagated");
    return result;
}
void Inactive(const Weapon& weapon,int run)
{
    local_state_t state{},output{};usercmd_t command{};state.client.m_iId=28;
    const int old=downstreamCalls;
    Check(!weapon.predict(&state,&output,&command,run,10,123),"stock identity rejected");
    Check(downstreamCalls==old,"rejected identity leaves downstream untouched");
}
void Trace(){std::cout<<caseName<<" requests=";for(int sequence:requests)std::cout<<sequence<<',';std::cout<<" rendered="<<model.curstate.sequence<<'\n';}

void Common(const Weapon& weapon)
{
    Begin(weapon,"deferred-deploy",weapon.idle);
    auto state=Predict(weapon,State(weapon,true),IN_ATTACK);
    for(int n=0;n<3;++n)state=Predict(weapon,state,IN_ATTACK);
    Check(requests.size()==1&&requested==weapon.draw,"draw requested once before render commit");
    Check(model.curstate.sequence==weapon.idle,"callback did not advance rendered sequence");
    Check(state.weapondata[0].m_iClip==weapon.capacity,"deploy blocks firing");
    RenderCommit();Check(model.curstate.sequence==weapon.draw,"explicit render commit applies request");Trace();

    Begin(weapon,"deferred-shot");
    state=Predict(weapon,State(weapon),IN_ATTACK);
    const int initialSounds=sounds;
    for(int n=0;n<3;++n)state=Predict(weapon,state,IN_ATTACK);
    Check(requests.size()==1&&requested==weapon.shoot,"attack requested once across pending render");
    Check(state.weapondata[0].m_iClip==weapon.capacity-1,"cooldown prevents duplicate shot");
    Check(model.curstate.sequence==weapon.draw&&sounds==initialSounds,"pending animation and sound remain unchanged");Trace();

    Begin(weapon,"replay-before-render");
    auto original=State(weapon);state=Predict(weapon,original,IN_ATTACK);
    const auto emitted=requests.size();const int audible=sounds;
    for(int n=0;n<3;++n){auto replay=Predict(weapon,original,IN_ATTACK,0);replay=Predict(weapon,replay,IN_ATTACK,0);Predict(weapon,replay,IN_ATTACK);}
    Check(requests.size()==emitted&&sounds==audible,"silent replay plus new command cannot restart pending shot");
    Check(model.curstate.sequence==weapon.draw,"render still has old Draw");
    auto replay=Predict(weapon,original,IN_ATTACK,0);
    Check(replay.weapondata[0].m_iClip==state.weapondata[0].m_iClip&&replay.client.weaponanim==state.client.weaponanim,"silent replay yields deterministic weapon state");Trace();

    Begin(weapon,"stale-authority");
    state=Predict(weapon,State(weapon),IN_ATTACK);RenderCommit();
    auto stale=State(weapon);stale.weapondata[0].m_flNextPrimaryAttack=.5f;stale.weapondata[0].m_flNextSecondaryAttack=.5f;
    for(int n=0;n<3;++n)stale=Predict(weapon,stale,IN_ATTACK);
    Check(requests.size()==1&&requested==weapon.shoot,"old server Draw cannot overwrite visible shot during cooldown");Trace();

    Begin(weapon,"silent-first-entry",weapon.idle);
    replay=Predict(weapon,State(weapon,true),IN_ATTACK,0);
    Check(requests.empty(),"silent replay emits no deploy");
    Predict(weapon,replay,IN_ATTACK);
    Check(requests.size()==1&&requested==weapon.draw,"real pass still presents after silent replay");

    Begin(weapon,"repeat-genuine-shot");
    state=Predict(weapon,State(weapon),IN_ATTACK);RenderCommit();
    state.weapondata[0].m_flNextPrimaryAttack=-.001f;state.weapondata[0].m_flNextSecondaryAttack=-.001f;
    state=Predict(weapon,state,IN_ATTACK);
    Check(requests.size()==2&&requested==weapon.shoot&&state.weapondata[0].m_iClip==weapon.capacity-2,"same-sequence genuine second shot is emitted");
    if(weapon.id==cannon::Id)Check(sounds==2,"genuine cannon shots each play sound");

    Begin(weapon,"deferred-idle");
    state=State(weapon);state.weapondata[0].m_flTimeWeaponIdle=-.001f;state=Predict(weapon,state);
    for(int n=0;n<3;++n)state=Predict(weapon,state);
    Check(requests.size()==1&&requested==weapon.idle,"idle transition emitted once before render");

    Begin(weapon,"switch-model-lifecycle",weapon.idle);
    state=Predict(weapon,State(weapon,true));
    Inactive(weapon,0);Predict(weapon,state);
    Check(requests.size()==1,"silent inactive replay does not clear live presentation");
    Inactive(weapon,1);Predict(weapon,state);
    Check(requests.size()==2,"switch back presents same Draw again");
    state.client.viewmodel=13;state=Predict(weapon,state);
    for(int n=0;n<3;++n)state=Predict(weapon,state);
    Check(requests.size()==3,"new model identity presents once without render acknowledgement");
    state.client.health=0;state=Predict(weapon,state);
    Check(requests.size()==3,"dead prediction emits no animation");
    state.client.health=100;state=Predict(weapon,state);
    Check(requests.size()==4,"respawn presents again");
    weapon.reset();Predict(weapon,state);
    Check(requests.size()==5,"session reset permits fresh presentation");

    Begin(weapon,"missing-viewmodel");haveViewmodel=false;
    state=Predict(weapon,State(weapon,true));Predict(weapon,state);
    Check(requests.size()==1&&requested==weapon.draw,"missing render model uses body zero and emits once");

    Begin(weapon,"registration-gate");
    state=State(weapon,true);local_state_t output{};usercmd_t command{};
    registered=false;
    Check(!weapon.predict(&state,&output,&command,1,0,123)&&requests.empty(),"missing definition refuses prediction");
    registered=true;Predict(weapon,state);
    Check(requests.size()==1,"registered entry presents");
}

void BeamHeldButtons(const Weapon& weapon)
{
    constexpr int both=IN_ATTACK|IN_ATTACK2;
    for(int first:{IN_ATTACK,IN_ATTACK2})
    {
        Begin(weapon,first==IN_ATTACK?"left-then-right":"right-then-left");
        auto source=State(weapon);source.weapondata[ActiveWeaponSlot].iuser1=100;
        for(int n=0;n<10;++n)source=Predict(weapon,source,first);
        const auto held=ReadBeamPrediction(source.weapondata[ActiveWeaponSlot]);
        Check(held.energy==100&&!held.Charged()&&held.nextPrimary>0&&held.nextSecondary>0,"single hold with cooldown");
        Check(first==IN_ATTACK?held.clip==79:held.pending==BeamPending::First,"normal action before second button");
        auto released=Predict(weapon,source,both^first,0);
        Check(released.weapondata[ActiveWeaponSlot].iuser1==100,"no overlap means no activation");
        auto state=Predict(weapon,source,both|IN_FORWARD);
        const auto active=ReadBeamPrediction(state.weapondata[ActiveWeaponSlot]);
        Check(active.charge==BeamCharge::Beta&&active.energy==0&&active.clip==held.clip,"overlap enters beta during attack cooldown");
        Check(active.pending==BeamPending::None&&active.delayedTime<=0&&Near(active.chargeTime,6.99f),"cancel queued attack and start seven seconds");
        Check(requests.size()==2&&requested==BeamChargeEnter,"one activation after ordinary shot");
        auto replay=Predict(weapon,source,both|IN_FORWARD,0);
        const auto again=ReadBeamPrediction(replay.weapondata[ActiveWeaponSlot]);
        Check(again.charge==active.charge&&again.energy==active.energy&&again.chargeTime==active.chargeTime,"replay state agrees");
        for(int n=0;n<23;++n)state=Predict(weapon,state,both);
        Check(requests.size()==2&&requested==BeamChargeEnter&&state.weapondata[ActiveWeaponSlot].iuser1==0,"held and replayed commands never restart activation");
        Trace();

        Begin(weapon,first==IN_ATTACK?"sustained-left":"sustained-right");
        source=State(weapon);source.weapondata[ActiveWeaponSlot].iuser1=100;
        for(int n=0;n<(first==IN_ATTACK?20:8);++n)source=Predict(weapon,source,first,1,100);
        state=Predict(weapon,source,both);
        const auto late=ReadBeamPrediction(state.weapondata[ActiveWeaponSlot]);
        Check(late.charge==BeamCharge::Beta&&late.energy==0&&requested==BeamChargeEnter,"no time window on overlap");
        Trace();
    }
    Begin(weapon,"both-held-at-threshold");
    auto waiting=State(weapon);waiting.weapondata[ActiveWeaponSlot].iuser1=95;
    waiting=Predict(weapon,waiting,both);
    waiting.weapondata[ActiveWeaponSlot].iuser1=100; // authoritative recharge
    auto ready=Predict(weapon,waiting,both);
    Check(ready.weapondata[ActiveWeaponSlot].iuser1==0&&requested==BeamChargeEnter,"held through energy threshold");

    Begin(weapon,"full-charge-gates");
    auto source=State(weapon);auto& data=source.weapondata[ActiveWeaponSlot];
    data.iuser1=99;Check(Predict(weapon,source,both).weapondata[ActiveWeaponSlot].iuser1==99,"insufficient energy");
    data.iuser1=100;
    for(int permission:{0,3})
    {
        source.client.iuser3=permission;
        Check(Predict(weapon,source,both).weapondata[ActiveWeaponSlot].iuser1==100,"firing permission gate");
    }
    source.client.iuser3=1;source.client.health=0;
    Check(Predict(weapon,source,both).weapondata[ActiveWeaponSlot].iuser1==100,"dead gate");
    source.client.health=100;
    for(auto charge:{BeamCharge::Alpha,BeamCharge::Beta})
    {
        data.m_iWeaponState=int(charge);data.fuser1=2;
        Check(Predict(weapon,source,both).weapondata[ActiveWeaponSlot].iuser1==100,"no second charge");
        data.fuser1=0;
        auto expired=Predict(weapon,source);
        Check(expired.weapondata[ActiveWeaponSlot].m_iWeaponState==int(charge),"zero is not expired");
        auto next=Predict(weapon,expired,both);
        const auto resumed=ReadBeamPrediction(next.weapondata[ActiveWeaponSlot]);
        Check(resumed.charge==BeamCharge::Beta&&resumed.energy==0&&Near(resumed.chargeTime,6.99f)&&
            requested==BeamChargeEnter,"first command past expiry accepts overlap");
        auto& diving=expired.weapondata[ActiveWeaponSlot];
        diving.m_iWeaponState|=int(BeamDive::Start)<<2;
        Check(Predict(weapon,expired,both,0).weapondata[ActiveWeaponSlot].iuser1==100,"expiry waits for dive");
    }
    data.m_iWeaponState=0;data.fuser1=0;data.m_fInReload=1;data.m_iClip=70;
    auto state=Predict(weapon,source,both);
    auto transfer=ReadBeamPrediction(state.weapondata[ActiveWeaponSlot]);
    Check(!transfer.reloading&&transfer.clip==80&&state.client.vuser4[1]==190&&transfer.energy==100,"reload transfer precedes eligibility on next command");
    state=Predict(weapon,state,both);
    const auto active=ReadBeamPrediction(state.weapondata[ActiveWeaponSlot]);
    Check(active.charge==BeamCharge::Beta&&active.energy==0,"both held when reload ends");
}

void BeamReloadAndCharge(const Weapon& weapon)
{
    for(bool charged:{false,true})
    {
        Begin(weapon,charged?"charged-reload":"reload");
        auto source=State(weapon);source.weapondata[0].m_iClip=40;
        if(charged){source.weapondata[0].m_iWeaponState=int(BeamCharge::Beta);source.weapondata[0].fuser1=7;}
        const int expected=charged?BeamChargeReload:BeamReload;
        auto state=Predict(weapon,source,IN_RELOAD);
        Check(state.weapondata[0].m_fInReload&&state.client.weaponanim==expected,"actual reload action selected");
        Check(Near(state.client.m_flNextAttack,2.29f)&&state.client.vuser4[1]==200,"reload duration and delayed ammo transfer");
        for(int n=0;n<3;++n)state=Predict(weapon,state);
        Check(requests.size()==1&&requested==expected,"unrendered reload starts once");
        auto replay=Predict(weapon,source,IN_RELOAD,0);
        Check(requests.size()==1&&replay.weapondata[0].m_fInReload,"reload replay silent");
        state.client.m_flNextAttack=0;state=Predict(weapon,state);
        Check(state.weapondata[0].m_iClip==80&&state.client.vuser4[1]==160&&!state.weapondata[0].m_fInReload,"real predictor completes ammo transfer");Trace();
    }

    Begin(weapon,"charged-deploy",BeamIdle);
    auto state=State(weapon,true);state.client.weaponanim=BeamChargeDraw;
    state.weapondata[0].m_iWeaponState=int(BeamCharge::Beta);state.weapondata[0].fuser1=7;
    state=Predict(weapon,state);for(int n=0;n<3;++n)state=Predict(weapon,state);
    Check(requests.size()==1&&requested==BeamChargeDraw,"charged switch-in emitted once");

    for(int buttons:{IN_ATTACK2,IN_ATTACK|IN_ATTACK2})
    {
        Begin(weapon,buttons==IN_ATTACK2?"secondary":"full-charge");
        auto source=State(weapon);source.weapondata[0].iuser1=100;
        state=Predict(weapon,source,buttons);
        const int expected=buttons==IN_ATTACK2?BeamShootB1:BeamChargeEnter;
        for(int n=0;n<3;++n)state=Predict(weapon,state,buttons);
        Check(requests.size()==1&&requested==expected,"secondary/charge starts once before render");
        Predict(weapon,source,buttons,0);Check(requests.size()==1,"secondary/charge replay silent");Trace();
    }
}
}

int main()
{
    using namespace csol::client;
    local.index=1;model.curstate.body=7;
    engine.GetViewModel=[]()->cl_entity_t*{return haveViewmodel?&model:nullptr;};
    engine.GetLocalPlayer=[](){return &local;};engine.pfnWeaponAnim=DeferredAnimate;
    engine.pfnRandomLong=[](int,int high){return high;};engine.pfnRandomFloat=[](float low,float){return low;};
    engine.pfnAngleVectors=[](const float*,float* f,float* r,float* u){f[0]=1;f[1]=f[2]=0;r[0]=r[2]=0;r[1]=1;u[0]=u[1]=0;u[2]=1;};
    engine.pEventAPI=&events;engine.pEfxAPI=&effects;downstream.HUD_PostRunCmd=Downstream;
    events.EV_FindModelIndex=[](const char*){return 15;};
    events.EV_PlaySound=[](int,float*,int,const char*,float,float,int,int){++sounds;};
    effects.R_DefaultSprite=[](float*,int,float)->TEMPENTITY*{return nullptr;};
    for(const auto& weapon:weapons){Common(weapon);if(weapon.id!=cannon::Id){BeamReloadAndCharge(weapon);BeamHeldButtons(weapon);}}
    const auto& cannonWeapon=weapons[0];Begin(cannonWeapon,"no-magazine-reload");
    auto state=Predict(cannonWeapon,State(cannonWeapon),IN_RELOAD);
    for(int n=0;n<3;++n)state=Predict(cannonWeapon,state,IN_RELOAD);
    Check(state.weapondata[0].m_iClip==20&&!state.weapondata[0].m_fInReload&&requests.size()==1,"cannon Reload does not fabricate magazine animation or ammo");
    Begin(weapons[1],"skin-identity-switch",BeamIdle);
    Predict(weapons[1],State(weapons[1],true));
    state=Predict(weapons[2],State(weapons[2],true));Predict(weapons[2],state);
    Check(requests.size()==2&&requested==BeamDraw,"beam skin identity change presents once even with same model index");
    std::cout<<"Weapon delayed-render prediction "<<checks<<" checks, "<<failures<<" failures\n";
    return failures?1:0;
}
