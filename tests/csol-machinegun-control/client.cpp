// SPDX-License-Identifier: GPL-3.0-or-later
// Run the production registration, prediction and event code at the HLSDK boundary.
#include "../../native/csol/client/weapons/weapon_module.cpp"
#include "../../native/csol/client/weapons/machineguns.cpp"
#include "../../native/csol/client/weapons/m249ex.cpp"
#include <cstdio>
#include <cstring>
#include <limits>
#include <iostream>

namespace fixture
{
using namespace csol;
using namespace csol::client;
using FireEvent = void(*)(event_args_t*);
using Message = int(*)(const char*,int,void*);
FireEvent mg3Fire{}, m134Fire{}, stop{}, m249Fire{};
physent_t obstacle{};
unsigned pushes{},pops{},particles{},tracePass{};
float hitFraction=1.f,secondStart{},secondLength{};
int hitGroup{};
Message spin{};
unsigned checks{}, failures{}, nativeCalls{}, animations{}, soundCalls{}, impacts{}, tempCalls{};
int selected{}, lastSequence{}, lastBody{}, lastShell{}, lastOwner{}, lastPitch{};
float clockTime{}, lastVolume{}, lastAttenuation{}, lastShellX{}, lastShellY{}, lastSoundX{};
float xSpread{}, ySpread{};
unsigned predictionSeed=123, expectedShotSeed=123;
bool kickActive{};
unsigned spreadCalls{};
bool localImpact{};
const char* lastSound{};
int id{};
cl_entity_t owner{}, other{}, view{};
model_t model{};
event_api_t events{};
efx_api_t effects{};
TEMPENTITY temporary{};
cvar_t prediction{}, hand{};
WeaponDefinition definition{};
WeaponCurrent current{};
void Check(bool ok,const char* label)
{
    ++checks;
    if (!ok) { ++failures; std::cerr << "FAIL id=" << id << " " << label << '\n'; }
}
bool Near(float x,float y) { return std::abs(x-y) < 0.00001f; }
void Sound(int index,float* origin,int channel,const char* name,float volume,float attenuation,int flags,int pitch)
{
    Check(channel==CHAN_WEAPON && flags==0,"weapon sound channel and flags");
    ++soundCalls;
    lastSound=name;lastOwner=index;lastPitch=pitch;lastVolume=volume;lastAttenuation=attenuation;lastSoundX=origin[0];
}
TEMPENTITY* Shell(float* origin,float*,float*,float life,int index,int bounce)
{
    Check(life==2.f && bounce==TE_BOUNCE_SHELL && index>=10 && index<=12,"shell lifetime, model and bounce");
    ++tempCalls;lastShell=index;lastShellX=origin[0];lastShellY=origin[1];
    return &temporary;
}
void Setup()
{
    owner.index=1;other.index=2;other.origin[0]=91;
    view.index=8;view.model=&model;view.curstate.body=7;
    for (int i=0;i<3;++i) view.attachment[i][0]=float(10+i);
    prediction.value=hand.value=1;
    engine.GetViewModel=[](){return &view;};
    engine.GetLocalPlayer=[](){return &owner;};
    engine.GetEntityByIndex=[](int n){return n==1 ? &owner : n==2 ? &other : nullptr;};
    engine.GetClientTime=[](){return clockTime;};
    engine.pfnGetCvarPointer=[](const char* n){return !std::strcmp(n,"cl_lw") ? &prediction : &hand;};
    engine.pfnHookEvent=[](const char* path, FireEvent callback){
        if (!std::strcmp(path,"events/mg3.sc")) mg3Fire=callback;
        else if (!std::strcmp(path,"events/m134.sc")) m134Fire=callback;
        else if (!std::strcmp(path,"events/m134fa.sc")) stop=callback;
        else if (!std::strcmp(path,"events/m249ex.sc")) m249Fire=callback;
        else Check(false,"unexpected event");
    };
    engine.pfnHookUserMsg=[](const char* name,Message fn){
        Check(!std::strcmp(name,"CSOLMGSpin"),"spin message registration");spin=fn;return 1;
    };
    engine.pfnRandomFloat=[](float low,float){return low;};
    engine.pfnRandomLong=[](int low,int){return low;};
    engine.pfnAngleVectors=[](const float*,float* f,float* r,float* u){
        f[0]=1;f[1]=f[2]=0;r[1]=-1;r[0]=r[2]=0;u[0]=u[1]=0;u[2]=1;
    };
    engine.pfnWeaponAnim=[](int sequence,int body){
        ++animations;lastSequence=sequence;lastBody=body;view.curstate.sequence=sequence;
    };
    engine.pEfxAPI=&effects;engine.pEventAPI=&events;
    events.EV_IsLocal=[](int index){return int(index==0);};
    events.EV_PlaySound=Sound;
    events.EV_FindModelIndex=[](const char* name){
        if (!std::strcmp(name,"models/shell762.mdl")) return 10;
        if (!std::strcmp(name,"models/shell762_m134.mdl")) return 11;
        if (!std::strcmp(name,"models/shell762_m134_01.mdl")) return 12;
        return -1;
    };
    effects.R_TempModel=Shell;
    events.EV_SetUpPlayerPrediction=[](int a,int b){Check(a==0 && b==1,"player prediction flags");};
    events.EV_PushPMStates=[](){++pushes;tracePass=0;};
    events.EV_PopPMStates=[](){++pops;};
    events.EV_SetSolidPlayers=[](int index){Check(index==0 || index==1,"exclude shooter");};
    events.EV_SetTraceHull=[](int n){Check(n==2,"point hull");};
    events.EV_LocalPlayerViewheight=[](float* height){height[2]=30;};
    events.EV_GetPhysent=[](int){return &obstacle;};
    events.EV_PlayerTrace=[](float* start,float* end,int flags,int ignore,pmtrace_t* trace){
        Check(flags==PM_NORMAL && ignore==-1,"standard impact trace flags");
        ++tracePass;
        if (tracePass==1)
        {
            ++impacts;localImpact=start[2]==30;
            Check(end[0]-start[0]==8192.f,"original trace distance");
            xSpread=(start[1]-end[1])/8192.f;ySpread=(end[2]-start[2])/8192.f;
        }
        else {secondStart=start[0];secondLength=end[0]-start[0];}
        trace->fraction=hitFraction;trace->hitgroup=hitGroup;
        for (int i=0;i<3;++i) trace->endpos[i]=start[i]+(end[i]-start[i])*hitFraction;
    };
    effects.R_BulletImpactParticles=[](float*){++particles;};
    downstream.HUD_PostRunCmd=[](local_state_t* from,local_state_t* to,usercmd_t*,int,double,unsigned){
        ++nativeCalls;Check(!from->client.m_iId,"mask extended id while calling stock prediction");
        *to=*from;
        to->client.viewmodel=99;to->client.weaponanim=97;to->client.vuser4[1]=98;
    };
    InitializeWeaponModules();
    Check(mg3Fire && m134Fire && stop && spin && m249Fire,"all hooks installed");
    Check(WeaponModules().size()==3 && !FindWeaponModule(28),"three independent module registrations");
}

struct Gun
{
    int number;
    const char* classname;
    const char* path;
    bool rotary, seasonal;
};
constexpr Gun types[]{
    {45,"weapon_mg3","models/v_mg3.mdl",false,false},
    {77,"weapon_mg3xmas","models/v_mg3_xmas.mdl",false,true},
    {59,"weapon_m134","models/v_m134.mdl",true,false},
    {76,"weapon_m134xmas","models/v_m134_xmas.mdl",true,true}
};
local_state_t State(const Gun& g,int clip=200,int reserve=500)
{
    local_state_t s{};
    auto& c=s.client;
    c.m_iId=g.number;c.health=100;c.iuser3=1;c.viewmodel=g.number+100;
    c.flags=FL_ONGROUND;c.fov=90;c.vuser4[1]=float(reserve);
    auto& w=s.weapondata[0];
    w.m_iId=g.number;w.m_iClip=clip;w.fuser1=g.rotary ? 0.f : .2f;
    w.m_flNextPrimaryAttack=w.m_flNextSecondaryAttack=-.001f;w.m_flTimeWeaponIdle=1.f;
    return s;
}
bool Dispatch(local_state_t& from,local_state_t& to,int buttons,int ms,int run)
{
    usercmd_t cmd{};cmd.buttons=buttons;cmd.msec=static_cast<unsigned char>(ms);
    for (const auto* module:WeaponModules())
        if (module->predict && module->predict(&from,&to,&cmd,run,clockTime,predictionSeed)) return true;
    return false;
}
local_state_t Step(local_state_t from,int buttons,int ms=0,int run=1)
{
    local_state_t to{};
    const auto calls=nativeCalls;
    Check(Dispatch(from,to,buttons,ms,run),"selected registered predictor");
    Check(nativeCalls==calls+1 && from.client.m_iId==id && to.client.m_iId==id,"restore id, stock runs once");
    Check(to.client.viewmodel==from.client.viewmodel && to.client.fov==90 && to.client.iuser3==from.client.iuser3,
        "preserve server viewmodel and flags");
    Check(to.playerstate.oldbuttons==buttons && to.weapondata[0].m_iId==id,"active slot and old buttons");
    return to;
}
void Select(const Gun& g)
{
    ResetWeaponModules();
    prediction.value=1;clockTime=10;selected=id=g.number;
    predictionSeed=expectedShotSeed=123;kickActive=false;
    definition.id=id;definition.name=g.classname;
    current={id,1};
    std::snprintf(model.name,sizeof(model.name),"%s",g.path);
    view.curstate.modelindex=id+100;view.curstate.sequence=0;view.curstate.effects=0;
}
void MovementSpread(const Gun& g)
{
    // At vx=140 the two neighbouring squared speeds round to 140 and
    // its next float respectively in the original movement check.
    struct Pose { float vx, vy; bool ground, fast; };
    constexpr Pose poses[]{{0,0,true,false},{140,.04f,true,false},{140,.05f,true,false},
        {140,.054f,true,false},{140,.055f,true,true},
        {141,0,true,true},{0,0,false,false},{141,0,false,true}};
    for (const auto& pose : poses)
    {
        Select(g);
        int clip=200;
        // An unmarked correction must override a marked prediction and vice versa.
        for (int flags : {16,0,20,4})
        {
            auto s=State(g,clip--);
            s.client.flags=pose.ground ? FL_ONGROUND : 0;
            s.client.velocity[0]=pose.vx;
            s.client.velocity[1]=pose.vy;
            auto& w=s.weapondata[0];
            w.iuser1=g.rotary ? 4 : 0;
            w.fuser1=.2f;
            w.m_iWeaponState=flags;
            if (flags&4) machineguns::PackPrimary(w,w.m_flNextPrimaryAttack);
            const float expected=g.rotary ? (!pose.ground ? .07f : pose.vx>0 ? .044f : .027f)
                : (flags&16) ? .008f : !pose.ground ? .215f : pose.fast ? .064f : .008f;
            const auto before=impacts;
            const auto replay=Step(s,IN_ATTACK,10,0);
            Check(impacts==before && replay.weapondata[0].m_iClip==clip,"silent spread replay");
            const auto live=Step(s,IN_ATTACK,10);
            Check(live.weapondata[0].m_iClip==clip && impacts==before+1 && localImpact,
                "one predicted shot for the selected variant");
            Check(Near(xSpread,expected*.5f) && Near(ySpread,-expected*.5f),
                "movement rule, airborne override and rounded ground speed");
            for (const auto* result : {&replay,&live})
                Check((result->weapondata[0].m_iWeaponState&20)==flags,
                    "preserve movement and timer bits in predicted descendants");
        }
        if (!g.rotary)
        {
            auto s=State(g,191);
            s.weapondata[0].m_iWeaponState=17;
            const auto reloading=Step(s,IN_RELOAD);
            Check(reloading.weapondata[0].m_fInReload && reloading.weapondata[0].m_iWeaponState==16,
                "reload clears delayed fire independently of the movement flag");
        }
    }
}
void WireAccuracy(const Gun& g)
{
    // Original single-precision results including the rounded intermediate
    // quotient. The counter is independent once the trigger has been released.
    constexpr float belt[]{.2f, .40588236f, .44705883f, .55882353f, .7764706f, 1.f};
    constexpr float rotary[]{0.f, .4f, .40625f, .45000002f, .56875002f, .8f, 1.18125f, 1.75f, 2.5f};
    const auto shot = [&](float received, float exact, bool air, int shots)
    {
        Select(g);
        auto state = State(g, 197);
        state.client.flags = air ? 0 : FL_ONGROUND;
        state.client.velocity[0] = 190.f;
        auto& w = state.weapondata[0];
        w.fuser1 = received;
        w.m_fInZoom = shots;
        w.iuser1 = g.rotary ? 4 : 0;
        w.m_iWeaponState = g.rotary ? 0 : 16;
        machineguns::PackTimers(w, w.m_flNextPrimaryAttack, 0.f, g.rotary);
        const auto before = impacts;
        const auto replay = Step(state, IN_ATTACK, 10, 0);
        Check(impacts == before && replay.weapondata[0].m_iClip == 196, "silent wire accuracy replay");
        const auto live = Step(state, IN_ATTACK, 10);
        const float spread = g.rotary ? (air ? .05f + .1f * exact : .04f + .02f * exact) : .04f * exact;
        const float expectedY = ((30.f - .5f * spread * 8192.f) - 30.f) / 8192.f;
        Check(impacts == before + 1 && xSpread == .5f * spread && ySpread == expectedY,
            "pre-shot accuracy from wire, exact event ray");
        Check(w.fuser1 == received && live.weapondata[0].fuser1 == replay.weapondata[0].fuser1 &&
            live.weapondata[0].m_fInZoom == std::min(255, shots + 1) &&
            live.weapondata[0].m_iClip == 196, "counter and successor independent of old accuracy");
    };
    const auto verify = [&](float original)
    {
        const auto received = float(int(double(original) * 1000.) / 1000.);
        for (bool air : {false, true})
        {
            shot(original, original, air, 1);
            shot(received, original, air, 0);
            shot(received, original, air, 255);
            if (received != original)
                for (float adjacent : {std::nextafter(received, 0.f), std::nextafter(received, 3.f)})
                    shot(adjacent, adjacent, air, 0);
        }
    };
    if (g.rotary)
    {
        for (float a : rotary) verify(a);
        shot(.405f, .405f, true, 1);
    }
    else
    {
        for (float a : belt) verify(a);
        shot(.406f, .406f, true, 1);
    }
}
void Prediction(const Gun& g)
{
    Select(g);
    const auto* module=FindWeaponModule(id);
    Check(module && module->order==(g.rotary ? 52 : 51) && module->predictedClip && module->predictedReserve,
        "distinct registered metadata and ammunition providers");
    if (!module) return;
    auto s=State(g);
    local_state_t out{};
    auto wrong=s;wrong.weapondata[0].m_iId=28;
    const auto calls=nativeCalls;
    Check(!Dispatch(wrong,out,IN_ATTACK,0,1),"reject mismatched slot");
    definition.name="weapon_other";
    Check(!Dispatch(s,out,IN_ATTACK,0,1) && calls==nativeCalls,"reject mismatched definition before stock");
    definition.name=g.classname;
    const auto before=soundCalls;
    for (int flags:{0,2,3})
    {
        s.client.iuser3=flags;
        const auto frozen=Step(s,IN_ATTACK);
        Check(frozen.weapondata[0].m_iClip==200 && frozen.weapondata[0].iuser1==0,"freeze or no shooting permission");
    }
    s.client.iuser3=1;
    s.client.m_flNextAttack=.25f;
    s=Step(s,IN_ATTACK,250);
    Check(s.weapondata[0].m_iClip==200 && s.client.m_flNextAttack==0 && !s.weapondata[0].iuser1,"draw lock boundary");
    if (g.rotary)
    {
        auto rise=Step(s,IN_ATTACK);
        Check(rise.weapondata[0].iuser1==3 && rise.weapondata[0].fuser3==1.f && lastSequence==3,"initial one second spin");
        auto abort=Step(rise,0);
        Check(abort.weapondata[0].iuser1==7 && abort.weapondata[0].m_iClip==200 && abort.weapondata[0].fuser3==1.f,
            "early release does not fire");
        s=Step(abort,IN_ATTACK);
        Check(s.weapondata[0].iuser1==3 && s.weapondata[0].fuser3==1.f,"restart after early release");
        for (int i=0;i<4;++i)
        {
            s=Step(s,IN_ATTACK,250);
            Check(s.weapondata[0].iuser1==3 && s.weapondata[0].m_iClip==200,"no shot before windup completes");
        }
    }
    Check(soundCalls==before && !module->crosshairShot(),"windup and draw do not emit fire or recoil");
    const auto temp=tempCalls, impact=impacts, anim=animations;
    const auto replay=Step(s,IN_ATTACK,0,0);
    Check(replay.weapondata[0].m_iClip==199 && soundCalls==before && tempCalls==temp && impacts==impact &&
        animations==anim && module->predictedClip()==200,"command replay changes only predicted state");
    s=Step(s,IN_ATTACK);
    const auto& w=s.weapondata[0];
    Check(w.m_iClip==199 && w.m_fInZoom==1 && w.m_iWeaponState&1,"one round and delay marker");
    Check(w.m_flNextPrimaryAttack==(g.rotary?.06f:.09f) && w.m_flNextSecondaryAttack==w.m_flNextPrimaryAttack,
        "unmodified shot interval");
    Check(Near(w.fuser1,g.rotary?.4f:.4f+1.f/170.f),"first shot accuracy");
    Check(impacts==impact+1 && localImpact && Near(xSpread,g.rotary?.0125f:.004f) && Near(ySpread,-xSpread),
        "old accuracy and seeded spread passed to effects");
    Check(soundCalls==before+1 && lastOwner==1 && lastPitch==94 && lastVolume==1.f && lastAttenuation==.52f &&
        !std::strcmp(lastSound,g.rotary ? "weapons/m134-1.wav" : "weapons/mg3-1.wav"),"fire sound contract");
    Check(tempCalls==temp+(g.rotary?2:1) && lastShell==(g.rotary?12:10) && lastShellX==(g.rotary?12:11),
        "viewmodel shell count, attachment and model");
    Check(animations==anim+1 && lastBody==7 && lastSequence==(g.rotary?4:2) && (view.curstate.effects&EF_MUZZLEFLASH),
        "first person animation and muzzle effect");
    Check(module->predictedClip()==199 && module->predictedReserve()==500 &&
        module->crosshairShot() && !module->crosshairShot(),"clip, scenario reserve and consume-once crosshair");
    auto limit=Step(s,IN_ATTACK,5);
    Check(limit.weapondata[0].m_iClip==199 && soundCalls==before+1,"cycle time prevents second shot");
    auto released=Step(s,0,100);
    Check(released.weapondata[0].m_iClip==199 && !(released.weapondata[0].m_iWeaponState&1) &&
        Near(released.weapondata[0].fuser2,.3f),"release only starts accuracy recovery");
    if (g.rotary)
    {
        Check(released.weapondata[0].iuser1==5 && Near(released.weapondata[0].fuser3,.9f),"stopping state");
        auto denied=Step(released,IN_RELOAD);
        Check(!denied.weapondata[0].m_fInReload && denied.weapondata[0].m_flNextPrimaryAttack==1.f,
            "reload during spin-down rejected");
        auto restart=Step(released,IN_ATTACK);
        Check(restart.weapondata[0].iuser1==6 && restart.weapondata[0].fuser3==.75f,"short restart");
        for (int i=0;i<3;++i) restart=Step(restart,IN_ATTACK,250);
        Check(restart.weapondata[0].m_iClip==199,"short restart boundary");
        restart=Step(restart,IN_ATTACK);
        Check(restart.weapondata[0].m_iClip==198 && restart.weapondata[0].iuser1==4,"shot on completed restart");
        released.weapondata[0].fuser3=0;
    }
    auto reload=Step(released,IN_RELOAD);
    Check(reload.weapondata[0].m_fInReload && reload.client.m_flNextAttack==(g.rotary?5.f:4.7f) &&
        lastSequence==(g.rotary?2:3),"reload duration and animation");
    reload=Step(reload,IN_ATTACK,250);
    Check(reload.weapondata[0].m_iClip==199 && reload.client.vuser4[1]==500 && reload.weapondata[0].m_fInReload,
        "no ammo transfer while locked");
    reload.client.m_flNextAttack=reload.weapondata[0].fuser3=0;
    auto filled=Step(reload,0);
    Check(filled.weapondata[0].m_iClip==200 && !filled.weapondata[0].m_fInReload && filled.client.vuser4[1]==499 &&
        filled.weapondata[0].iuser1==0,"transfer once and exit reload");
    Check(Step(filled,IN_RELOAD).client.vuser4[1]==499,"full magazine cannot consume reserve");
    auto empty=Step(State(g,0,7),0);
    Check(empty.weapondata[0].m_fInReload,"empty idle starts reload");
    empty.weapondata[0].fuser3=empty.client.m_flNextAttack=0;
    const auto partial=Step(empty,0);
    Check(partial.weapondata[0].m_iClip==7 && partial.client.vuser4[1]==0,"partial supply cannot overfill");
    // The reserve ran out with two spaces still free in a nonempty magazine.
    auto shortSupply=State(g,189,9);
    for (int pass=0;pass<2;++pass)
    {
        if (pass) shortSupply.client.vuser4[1]=30;
        const int clip=pass ? 198 : 189, reserve=pass ? 30 : 9;
        const int amount=pass ? 2 : 9;
        const auto pending=Step(shortSupply,IN_RELOAD);
        Check(pending.weapondata[0].m_fInReload && pending.weapondata[0].m_iClip==clip &&
            pending.client.vuser4[1]==reserve,"nonempty reload waits for transfer");
        const auto locked=Step(pending,0,20);
        Check(locked.weapondata[0].m_iClip==clip && locked.client.vuser4[1]==reserve,
            "no premature transfer during reload");
        auto ready=locked;
        ready.client.m_flNextAttack=ready.weapondata[0].fuser3=0;
        ready.weapondata[0].m_flNextPrimaryAttack=ready.weapondata[0].m_flNextSecondaryAttack=-.001f;
        const auto replayed=Step(ready,0,10,0);
        shortSupply=Step(ready,0,10);
        Check(!shortSupply.weapondata[0].m_fInReload && shortSupply.weapondata[0].m_iClip==clip+amount &&
            shortSupply.client.vuser4[1]==reserve-amount && module->predictedClip()==clip+amount &&
            module->predictedReserve()==reserve-amount,"limited reserve followed by a second top-up");
        Check(replayed.weapondata[0].m_iClip==clip+amount && replayed.client.vuser4[1]==reserve-amount,
            "reload replay yields the same transfer");
        shortSupply=Step(shortSupply,0,10);
        Check(shortSupply.weapondata[0].m_iClip==clip+amount && shortSupply.client.vuser4[1]==reserve-amount,
            "completed reload cannot transfer twice");
    }
    const auto noAmmo=Step(State(g,0,0),IN_ATTACK);
    Check(!noAmmo.weapondata[0].m_iClip && !noAmmo.weapondata[0].m_fInReload && !noAmmo.weapondata[0].iuser1,
        "empty gun with no reserve");
    prediction.value=0;
    const auto silent=soundCalls;
    const auto auth=Step(State(g),IN_ATTACK);
    Check(module->predictedClip()==-1 && module->predictedReserve()==-1 && auth.weapondata[0].m_iClip==200 &&
        soundCalls==silent,"cl_lw off defers to authority");
    prediction.value=1;
    auto dead=State(g);dead.client.health=0;
    Check(Step(dead,IN_ATTACK).weapondata[0].m_iClip==200 && module->predictedClip()==-1 &&
        !module->crosshairShot(),"death clears prediction");
    Step(State(g),0);
    for (const auto* m:WeaponModules()) if (m->receive) m->receive({id,1,199,500,0});
    Check(module->predictedClip()==-1 && module->predictedReserve()==-1,"authority invalidates predicted ammo");
    Step(State(g),0);
    for (const auto* m:WeaponModules()) if (m->nativeWeaponChanged) m->nativeWeaponChanged(28);
    Check(module->predictedClip()==-1 && !module->crosshairShot(),"native switch clears prediction");
    Step(State(g),0);
    WeaponModulesVideoInit();
    Check(module->predictedClip()==-1 && module->predictedReserve()==-1,"video reset clears prediction");
}
void ReloadClock(const Gun& g)
{
    namespace mg = csol::machineguns;
    Select(g);
    const auto& variant = *mg::Find(g.number);
    float residual = mg::ReloadTime(variant);
    for (int i = 0; i < (g.rotary ? 250 : 235); ++i) residual -= mg::StepSeconds(20);
    Check(residual > 0 && residual < .001f,"real reload leaves less than a millisecond");
    auto locked = [&](float remaining)
    {
        auto s = State(g,189,9);
        auto& w = s.weapondata[0];
        w.m_fInReload = 1;
        w.iuser1 = g.rotary ? 2 : 0;
        w.m_fReloadTime = 3;
        w.m_iWeaponState = mg::WeaponStateDirection;
        const float primary = g.rotary ? remaining : -.001f;
        mg::PackTimers(w,primary,remaining,g.rotary,remaining);
        auto wire = [](float x) { return float(int(double(x)*1000.)/1000.); };
        w.m_flNextPrimaryAttack = wire(primary);
        w.m_flNextReload = wire(w.m_flNextReload);
        w.m_flPumpTime = wire(w.m_flPumpTime);
        w.m_fNextAimBonus = wire(w.m_fNextAimBonus);
        s.client.m_flNextAttack = wire(remaining);
        return s;
    };
    const auto s = locked(residual);
    const auto before = soundCalls;
    for (int run : {0,1})
    {
        auto same = Step(s,IN_ATTACK,0,run);
        Check(same.client.m_flNextAttack==residual && same.weapondata[0].m_fInReload &&
              same.weapondata[0].m_iClip==189 && same.client.vuser4[1]==9 && soundCalls==before,
              "held attack cannot bypass the reload lock at zero msec");
        auto last = Step(same,0,20,run);
        Check(last.client.m_flNextAttack<=0 && last.weapondata[0].m_fInReload &&
              last.weapondata[0].m_iClip==189 && last.client.vuser4[1]==9,
              "test the lock before advancing this command");
        auto due = Step(last,0,20,run);
        Check(!due.weapondata[0].m_fInReload && due.weapondata[0].m_iClip==198 &&
              due.client.vuser4[1]==0 && !(due.weapondata[0].m_iWeaponState & mg::PreciseReload) &&
              due.weapondata[0].m_fReloadTime==3 && (due.weapondata[0].m_iWeaponState & mg::WeaponStateDirection),
              "transfer once on the first unlocked command and retire the lock");
        auto longer = Step(locked(.02075f),0,20,run);
        auto tail = Step(longer,0,20,run);
        Check(longer.client.m_flNextAttack==.02075f-mg::StepSeconds(20) &&
              tail.weapondata[0].m_fInReload && tail.weapondata[0].m_iClip==189,
              "descendant keeps the true remaining time");
    }
    auto legacy = s;
    legacy.weapondata[0].m_iWeaponState &= ~mg::PreciseReload;
    Check(Step(legacy,0,20).weapondata[0].m_iClip==198,"unmarked legacy packet keeps legacy behavior");
    auto stale = s;
    stale.weapondata[0].m_fInReload = 0;
    Check(Step(stale,0,0).client.m_flNextAttack==0,"a stale marker cannot create a reload");
    for (float invalid : {-1.f,1024.f,std::numeric_limits<float>::quiet_NaN()})
    {
        auto bad = s;
        bad.weapondata[0].m_fNextAimBonus = invalid;
        Check(Step(bad,0,20).weapondata[0].m_iClip==198,"invalid halves fall back to the received clock");
    }
    auto unrelated = locked(.3f);
    unrelated.client.m_flNextAttack = 0;
    Check(Step(unrelated,0,20).weapondata[0].m_iClip==198,"a mismatched precise clock cannot block transfer");
    auto noPrediction = s;
    prediction.value = 0;
    const auto auth = Step(noPrediction,0,20);
    Check(auth.client.m_flNextAttack==0 && auth.weapondata[0].m_iClip==189 &&
          auth.client.vuser4[1]==9,"disabled prediction preserves the authoritative snapshot");
    prediction.value = 1;
}

// Model the cstrike weapon_data_t wire factors and the previous-command
// snapshot received between a first prediction and its replay.
void Replay(const Gun& g)
{
    namespace mg = csol::machineguns;
    Select(g);
    const auto snapshot = [&](float primary,float spin)
    {
        auto s=State(g);
        auto& w=s.weapondata[0];
        w.iuser1=g.rotary ? 3 : 0;
        mg::PackTimers(w,primary,spin,g.rotary);
        const auto truncate=[](float& field) { field=int(field*1000.f)/1000.f; };
        w.m_flNextPrimaryAttack=primary;
        truncate(w.m_flNextPrimaryAttack);
        truncate(w.m_flPumpTime);
        truncate(w.m_fNextAimBonus);
        truncate(w.m_flNextReload);
        w.fuser3=.015625f;
        return s;
    };
    const auto atBoundary=snapshot(0,.010f);
    const auto before=soundCalls;
    if (!g.rotary)
    {
        auto p=Step(snapshot(1.49011612e-8f,0),IN_ATTACK,10);
        Check(p.weapondata[0].m_iClip==200 && soundCalls==before,"6349 positive cooldown below one wire tick");
        Check(Step(p,IN_ATTACK,10,0).weapondata[0].m_iClip==199,"6350 replay uses advanced cooldown");
        p=Step(snapshot(.09f,0),IN_ATTACK,10);
        for(int i=1;i<9;++i)p=Step(p,IN_ATTACK,10);
        Check(p.weapondata[0].m_flNextPrimaryAttack>0 && p.weapondata[0].m_iClip==200,
            "nine 10ms commands match the authoritative residual");
    }
    else
    {
        auto p=Step(snapshot(0,.0105f),IN_ATTACK,10);
        Check(p.weapondata[0].m_iClip==200 && p.weapondata[0].fuser3>0,"spin before the deadline");
        p=Step(snapshot(0,0),0,10);
        Check(p.weapondata[0].iuser1==7 && p.weapondata[0].fuser3==1,"release starts at command end");
    }
    // A delta may change the timer without repeating the state word.
    // Check descendants as well as a fresh, independently replayed root.
    {
        auto root=snapshot(.026f,.08473047f);
        auto& w=root.weapondata[0];
        w.m_fReloadTime=3;
        w.m_iWeaponState|=mg::WeaponStateDirection;
        auto s=Step(root,IN_ATTACK,13,0);
        auto next=s.weapondata[0];
        const float primary=next.m_flNextPrimaryAttack;
        const float remaining=next.fuser3;
        Check((next.m_iWeaponState & mg::PrecisePrimary) && (next.m_iWeaponState & mg::WeaponStateDirection) &&
            next.m_fReloadTime==3,"preserve primary capability, direction and mastery");
        Check(mg::UnpackTimers(next) && next.m_flNextPrimaryAttack==primary &&
            next.fuser3==remaining,"precision fields describe the predicted descendant");
        auto t=Step(s,IN_ATTACK,13,0);
        Check(t.weapondata[0].m_flNextPrimaryAttack==.026f-.013f-.013f && t.weapondata[0].m_iClip==200,
            "successor consumes advanced primary time");
        Check(Step(t,IN_ATTACK,1,0).weapondata[0].m_iClip==(g.rotary ? 200 : 199),
            "elapsed primary and rotary clocks remain independent");
    }
    if (g.rotary)
    {
        // live-wire1, ordinary M134. From 3185 to 3190 the 74 ms of input
        // exceeds the coarse field but not the command-end deadline.
        auto start=snapshot(-.001f,.084732f);
        auto& w=start.weapondata[0];
        w.m_iWeaponState&=~mg::PrecisePrimary;
        w.fuser3=.0703125f;
        const float anchored=w.m_flNextReload / 256.f;
        for(int pass=0;pass<2;++pass)
        {
            auto s=start;
            float remaining=anchored;
            for(int step:{23,15,11,13,12})
            {
                s=Step(s,IN_ATTACK,step,0);
                remaining-=mg::StepSeconds(step);
                const auto& z=s.weapondata[0];
                Check(z.m_iClip==200 && z.iuser1==3 && z.fuser3==remaining &&
                    z.m_flNextReload==remaining*256.f,"3186-3190 consume command-end time exactly once");
            }
            s=Step(s,IN_ATTACK,36,0);
            Check(s.weapondata[0].m_iClip==199 && s.weapondata[0].iuser1==4,
                "3191 first half reaches firing");
            s=Step(s,IN_ATTACK,36,0);
            Check(s.weapondata[0].m_iClip==199 && s.weapondata[0].m_flNextPrimaryAttack<0,
                "3191 second half advances the primary timer");
            Check(Step(s,IN_ATTACK,17,0).weapondata[0].m_iClip==198,"3192 next real round");
        }
        const auto cancelled=Step(start,0,10,0);
        const auto restart=Step(cancelled,IN_ATTACK,10,0);
        Check(cancelled.weapondata[0].iuser1==7 && cancelled.weapondata[0].fuser3==1.f &&
            restart.weapondata[0].iuser1==3 && restart.weapondata[0].fuser3==1.f,
            "abort and restart set new end-of-command deadlines");
        const auto down=Step(Step(atBoundary,IN_ATTACK,10,0),0,50,0);
        auto again=Step(down,IN_ATTACK,10,0);
        Check(down.weapondata[0].iuser1==5 && again.weapondata[0].iuser1==6 &&
            again.weapondata[0].fuser3==.75f,"restarting after a full shot has its own deadline");
        auto legacy=start;
        legacy.weapondata[0].m_iWeaponState=0;
        legacy.weapondata[0].fuser3=.011f;
        Check(Step(legacy,IN_ATTACK,12,0).weapondata[0].m_iClip==200,
            "legacy clock still compares before decrement");
        for(float invalid:{-1.f,1537.f,std::numeric_limits<float>::quiet_NaN()})
        {
            auto bad=start;
            bad.weapondata[0].m_flNextReload=invalid;
            const auto z=Step(bad,IN_ATTACK,10,0).weapondata[0];
            Check(z.m_iClip==200 && !(z.m_iWeaponState & mg::CommandEndSpin) &&
                z.fuser3==w.fuser3-mg::StepSeconds(10),"invalid independent spin timer falls back safely");
        }
        Check(soundCalls==before,"silent replays have no firing effects");
    }
    const auto first=Step(atBoundary,IN_ATTACK,10);
    const auto rerun=Step(atBoundary,IN_ATTACK,10,0);
    const auto next=Step(rerun,IN_ATTACK,10);
    Check(first.weapondata[0].m_iClip==199 && rerun.weapondata[0].m_iClip==199 &&
        next.weapondata[0].m_iClip==199 && soundCalls==before+1,"9401 replay and 9402 have one discharge");
    // A late correction which moves the discharge to another command must
    // advance the simulation, but must not duplicate effects.
    const auto shells=tempCalls;
    const auto repeated=Step(atBoundary,IN_ATTACK,10);
    Check(repeated.weapondata[0].m_iClip==199 && tempCalls==shells && soundCalls==before+1,
        "a repeated round in a held burst is presented once");
    const auto confirm=[](int clip,int reserve) {
        for(const auto* m:WeaponModules())if(m->receive)m->receive({id,1,clip,reserve,0});
    };
    confirm(192,500);
    Check(Step(State(g),0,10).weapondata[0].m_iClip==192,"released burst cannot resurrect spent rounds");
    auto reload=State(g,192,500);
    reload.weapondata[0].m_fInReload=1;
    Check(Step(reload,0,10).weapondata[0].m_iClip==200,"reload transfer overrides previous confirmation");
    Check(Step(State(g,200,492),0,10).weapondata[0].m_iClip==200,"new reserve is not a stale burst");
    confirm(200,500);
    Check(Step(State(g),0,10).weapondata[0].m_iClip==200,"legitimate refill");
    confirm(190,500);
    auto dead=State(g);dead.client.health=0;
    Step(dead,0);
    Check(Step(State(g),0).weapondata[0].m_iClip==200,"new life forgets the last magazine");
    Step(atBoundary,IN_ATTACK,10);
    Check(soundCalls==before+2,"first shot of next life has effects");
}
// The first prediction of 4653 missed the deadline. Its replay consumed
// one round. Only its live successor may present that corrected discharge.
void CorrectedSpin(const Gun& g)
{
    if (!g.rotary) return;
    namespace mg = csol::machineguns;
    const auto start=[&](float before)
    {
        auto s=State(g,154,20);
        s.client.origin[0]=73;
        auto& w=s.weapondata[0];
        w.iuser1=3;
        w.fuser3=.0078125f;
        mg::PackTimers(w,-.001f,before,true);
        return s;
    };
    enum class Case { Present, Cancel, Release, Gap, OtherModel, Reload, Death, Freeze, NoReplay,
                      OtherClip, DifferentTime, OtherWeapon, Kick, NoPrediction, Refill, Last };
    for(int i=0;i<static_cast<int>(Case::Last);++i)
    {
        Select(g);
        predictionSeed=expectedShotSeed=4653;
        const auto test=static_cast<Case>(i);
        const auto snd=soundCalls, shells=tempCalls, traces=impacts, random=spreadCalls;
        const auto early=Step(start(.01843f),IN_ATTACK,17);
        Check(early.weapondata[0].m_iClip==154 && early.weapondata[0].iuser1==3,"4653 initial windup");
        auto s=start(.016031f);
        if (test==Case::NoReplay)
        {
            s.weapondata[0].iuser1=4;
            s.weapondata[0].m_iClip=153;
            s.weapondata[0].m_flNextPrimaryAttack=.043f;
            mg::PackTimers(s.weapondata[0],.043f,0,true);
        }
        else
        {
            if (test==Case::OtherModel) ++s.client.viewmodel;
            if (test==Case::OtherWeapon) selected=28;
            if (test==Case::Kick) kickActive=true;
            const auto corrected=Step(s,IN_ATTACK,17,0);
            s=Step(s,IN_ATTACK,17,0);
            Check(corrected.weapondata[0].m_iClip==153 && s.weapondata[0].m_iClip==153 &&
                s.weapondata[0].iuser1==4,"4653 replay revises one round");
            selected=id;kickActive=false;
        }
        if (test==Case::Cancel) Step(start(.01843f),IN_ATTACK,17,0);
        if (test==Case::OtherModel) --s.client.viewmodel;
        if (test==Case::Reload) { s.weapondata[0].m_fInReload=1; s.client.m_flNextAttack=.5f; }
        if (test==Case::Death) s.client.health=0;
        if (test==Case::Freeze) s.client.iuser3=2;
        if (test==Case::OtherClip) --s.weapondata[0].m_iClip;
        if (test==Case::DifferentTime)
        {
            s.weapondata[0].m_flNextPrimaryAttack=.025f;
            mg::PackTimers(s.weapondata[0],.025f,0,true);
        }
        if (test==Case::NoPrediction) prediction.value=0;
        if (test==Case::Refill)
            for (const auto* m:WeaponModules()) if(m->receive)
            {
                m->receive({id,1,153,20,0});
                m->receive({id,1,200,20,0});
            }
        Check(soundCalls==snd && tempCalls==shells && impacts==traces && spreadCalls==random,
            "replay itself cannot draw or consume spread");
        predictionSeed=test==Case::Gap ? 4655 : 4654;
        s.client.origin[0]=19;
        const auto next=Step(s,test==Case::Release ? 0 : IN_ATTACK,13);
        const unsigned presented=test==Case::Present;
        Check(soundCalls==snd+presented && tempCalls==shells+2*presented &&
            impacts==traces+presented && spreadCalls==random+4*presented,
            "only the matching live continuation presents the corrected shot");
        if (presented)
        {
            Check(lastSoundX==73 && Near(xSpread,.0125f) && Near(ySpread,-.0125f) &&
                next.weapondata[0].m_iClip==153 && Near(next.weapondata[0].m_flNextPrimaryAttack,.030f),
                "preserve the shot origin, seed, spread and advanced cooldown");
            predictionSeed=4655;
            Step(next,IN_ATTACK,11);
            Check(soundCalls==snd+1 && tempCalls==shells+2,"corrected round presents once");
        }
    }
    Select(g);
}
// With cl_lw off the host can provide no active prediction slot at all.
// Current-weapon messages still carry changing ammunition between events.
void AuthoritativeBurst(const Gun& g)
{
    Select(g);
    prediction.value=0;
    const auto* module=FindWeaponModule(id);
    const auto receive=[](WeaponCurrent state)
    {
        current=state;
        selected=state.state ? state.id : 0;
        for (const auto* m:WeaponModules()) if (m->receive) m->receive(state);
    };
    event_args_t e{};
    e.entindex=1;
    const auto fire=g.rotary ? m134Fire : mg3Fire;
    receive({id,1,200});
    const auto anim=animations, sounds=soundCalls, shells=tempCalls, calls=nativeCalls;
    const int rounds=g.rotary ? 12 : 5;
    bool recoil=true;
    for (int i=0;i<rounds;++i)
    {
        clockTime=10.f+i*(g.rotary ? .06f : .09f);
        fire(&e);
        receive({id,1,199-i});
        recoil &= module->crosshairShot() && !module->crosshairShot();
    }
    Check(animations==anim+(g.rotary ? 1 : rounds),"clip updates preserve the firing animation clock");
    Check(recoil,"same-weapon ammunition cannot discard an unconsumed shot");
    Check(soundCalls==sounds+rounds && tempCalls==shells+rounds*(g.rotary ? 2 : 1),
        "every authoritative event retains its sound and brass");
    Check(nativeCalls==calls && module->predictedClip()==-1 && module->predictedReserve()==-1,
        "event processing does not invent predicted ammunition");
    if (!g.rotary) return;

    e.entindex=2;
    stop(&e);
    e.entindex=1;
    receive({id,1,188,30});
    const auto before=animations;
    clockTime=11;
    fire(&e);
    Check(animations==before,"reserve update and remote stop preserve the exact one-second boundary");
    clockTime=11.125f;
    fire(&e);
    Check(animations==before+1,"long burst renews after the boundary");
    stop(&e);
    fire(&e);
    Check(animations==before+2,"local stop opens a new firing sequence");

    const int other=g.seasonal ? 59 : 76;
    for (WeaponCurrent change : {WeaponCurrent{other,1,200}, WeaponCurrent{}})
    {
        const auto previous=animations;
        receive(change);
        Check(!module->crosshairShot(),"switch or inactive state clears pending recoil");
        receive({id,1,200});
        fire(&e);
        Check(animations==previous+1,"new selection cannot inherit the previous firing clock");
    }
    for (const auto* m:WeaponModules()) if (m->nativeWeaponChanged) m->nativeWeaponChanged(28);
    receive({id,1,200});
    const auto switched=animations;
    fire(&e);
    Check(animations==switched+1,"native selection clears the event-only clock");
    prediction.value=1;
    auto s=State(g);
    s.weapondata[0].iuser1=4;
    const auto resumed=Step(s,IN_ATTACK);
    Check(animations==switched+2 && resumed.weapondata[0].m_iClip==199 && module->predictedClip()==199,
        "prediction resumes with an independent firing clock");
}
void Events(const Gun& g)
{
    Select(g);
    event_args_t e{};
    auto fire=g.rotary ? m134Fire : mg3Fire;
    e.entindex=2; // Both original event booleans are zero for all four variants.
    const auto temp=tempCalls, snd=soundCalls, anim=animations, hits=impacts;
    fire(&e);
    Check(tempCalls==temp+(g.rotary?0:1) && soundCalls==snd+1 && lastOwner==2 &&
        animations==anim && impacts==hits+1 && !localImpact && !view.curstate.effects,"remote event isolation");
    if (!g.rotary) Check(lastShellX==20 && lastShellY==-4 && lastShell==10,"remote MG3 shell offset");
    fire(nullptr);
    e.entindex=0;fire(&e);
    e.entindex=33;fire(&e);
    e.entindex=2;e.fparam1=std::numeric_limits<float>::quiet_NaN();fire(&e);
    e.fparam1=0;e.origin[1]=std::numeric_limits<float>::infinity();fire(&e);
    e.origin[1]=0;
    if (g.rotary) { e.bparam2=1;fire(&e);e.bparam2=0; }
    Check(soundCalls==snd+1 && impacts==hits+1,"ignore invalid and unrelated events");
    e.entindex=1;
    fire(&e);
    Check(animations==anim+1 && lastSequence==(g.rotary ? 4 : 1) && localImpact,"local event mapped to correct variant");
    if (g.rotary)
    {
        clockTime=11;
        fire(&e);
        Check(animations==anim+1,"one-second firing animation boundary");
        clockTime=11.125f;fire(&e);
        Check(animations==anim+2,"renew firing animation after one second");
        e.entindex=2;stop(&e);e.entindex=1;fire(&e);
        Check(animations==anim+2,"remote stop cannot clear local firing clock");
        stop(&e);fire(&e);
        Check(animations==anim+3,"local stop resets firing clock");
    }
    // With client prediction off, an arriving server event can be
    // the only presentation of the shot. The kick owns the view first.
    Select(g);
    prediction.value=0;
    Step(State(g),IN_ATTACK,12);
    const auto* module=FindWeaponModule(id);
    const auto beforeKick=animations, beforeSound=soundCalls, beforeTrace=impacts;
    kickActive=true;
    fire(&e);
    Check(animations==beforeKick && !view.curstate.effects && !module->crosshairShot() && !localImpact &&
        soundCalls==beforeSound+1 && impacts==beforeTrace+1,
        "late server shot during kick leaves the foot alone and preserves world effects");
    kickActive=false;
    const auto resumed=animations;
    fire(&e);
    Check(animations==resumed+1 && localImpact && (view.curstate.effects&EF_MUZZLEFLASH) &&
        soundCalls==beforeSound+2 && impacts==beforeTrace+2 && module->crosshairShot() &&
        !module->crosshairShot() && module->predictedClip()==-1,
        "server shot after the kick owns the view once with prediction disabled");
    // A marked event from an old server belongs only to the Christmas gun.
    Select(g);
    prediction.value=0;
    const auto beforeLegacy=animations;
    e.bparam1=1;
    fire(&e);
    Check(animations==beforeLegacy+unsigned(g.seasonal) && localImpact==g.seasonal &&
        bool(view.curstate.effects&EF_MUZZLEFLASH)==g.seasonal,
        "old seasonal host flag cannot animate a switched standard gun");
    e.bparam1=0;
    Select(g);
    const auto beforeSwitch=animations;
    auto otherFamily=g.rotary ? mg3Fire : m134Fire;
    otherFamily(&e);
    Check(animations==beforeSwitch && !localImpact && !view.curstate.effects,
        "unmarked event from a different family does not animate this viewmodel");
    mstudioevent_t ev{};
    ev.event=5007;
    const auto prior=soundCalls;
    for (const char* path:{"weapons/m134_spinup.wav","weapons/m134_spindown.wav","weapons/m134_clipoff.wav",
        "weapons/m134_clipon.wav","weapons/m134_pinpull.wav"})
    {
        std::snprintf(ev.options,sizeof(ev.options),"%s",path);
        Check(!MachinegunStudioEvent(&ev,&other),"wrong model owner");
        Check(MachinegunStudioEvent(&ev,&view)==g.rotary,"5007 routed only for M134 view models");
        if (g.rotary)
            Check(lastOwner==8 && lastVolume==1.f && lastAttenuation==.8f && lastPitch==100 &&
                lastSoundX==10 && !std::strcmp(lastSound,path),"model sound at attachment zero");
    }
    ev.event=5004;
    Check(!MachinegunStudioEvent(&ev,&view),"unrelated event not consumed");
    ev.event=5007;std::memset(ev.options,'x',sizeof(ev.options));
    Check(!MachinegunStudioEvent(&ev,&view) && soundCalls==prior+(g.rotary?5:0),"bounded model sound selection");
}
void FlashEvents(const Gun& g)
{
    Select(g);
    const auto lookup=events.EV_FindModelIndex;
    const auto rng=engine.pfnRandomLong;
    const auto studioModel=studio.GetModelByIndex;
    const auto alloc=effects.CL_TempEntAlloc;
    static model_t sprite;
    static TEMPENTITY flash;
    static int allocations,randomCalls,highest;
    events.EV_FindModelIndex=[](const char* name){return std::strcmp(name,sprite.name)?-1:71;};
    studio.GetModelByIndex=[](int index)->model_t*{return index==71?&sprite:nullptr;};
    effects.CL_TempEntAlloc=[](float* origin,model_t* resource)->TEMPENTITY*{
        ++allocations;
        Check(resource==&sprite && !std::memcmp(origin,view.attachment[0],sizeof(float)*3),
            "flash sprite and first attachment");
        flash={};flash.flags=-1;
        return &flash;
    };
    engine.pfnRandomLong=[](int low,int high){
        Check(low==0 && high==(randomCalls?359:highest),"random frame before optional roll");
        ++randomCalls;
        return high;
    };
    mstudioevent_t ev{};ev.event=5001;
    struct Layer {const char* option;int number,frames;float scale;bool roll;};
    for(const auto layer:{Layer{"31",2,2,.3f,true},Layer{"21",2,2,.2f,true},
                          Layer{"125",5,4,.2f,false},Layer{"136",6,3,.3f,false}})
    {
        const bool matches=(layer.number==6)==g.rotary;
        std::snprintf(ev.options,sizeof(ev.options),"%s",layer.option);
        std::snprintf(sprite.name,sizeof(sprite.name),"sprites/csol/mg/muzzleflash%d.spr",layer.number);
        sprite.type=mod_sprite;sprite.numframes=layer.frames;
        highest=layer.frames-1;
        allocations=randomCalls=0;
        Check(!MachinegunStudioEvent(&ev,&other),"other owner preserves original event path");
        Check(MachinegunStudioEvent(&ev,&view)==matches,"only matching family consumes flash code");
        Check(allocations==int(matches),"one temporary entity per matching layer");
        if(!matches)continue;
        const auto& state=flash.entity.curstate;
        Check(state.scale==layer.scale && state.frame==float(highest) && state.framerate==0 &&
              flash.frameMax==float(layer.frames) && flash.flags==0 && Near(flash.die,clockTime+.01f),
              "CSO flash scale, frames and lifetime");
        Check(state.rendermode==kRenderTransAdd && state.renderamt==255 && state.renderfx==kRenderFxNone &&
              state.rendercolor.r==255 && state.rendercolor.g==255 && state.rendercolor.b==255 &&
              flash.entity.angles[2]==(layer.roll?359.f:0.f) && randomCalls==1+int(layer.roll),
              "CSO additive colour and sprite-specific roll");
        ++sprite.numframes;
        Check(MachinegunStudioEvent(&ev,&view) && allocations==1,"wrong frame count cannot draw a stock oversized flash");
        sprite.name[0]='?';
        Check(MachinegunStudioEvent(&ev,&view) && allocations==1,"unmounted flash cannot fall through to stock handling");
    }
    std::memset(ev.options,'1',sizeof(ev.options));
    Check(!MachinegunStudioEvent(&ev,&view),"malformed event is bounded and untouched");
    std::snprintf(ev.options,sizeof(ev.options),"%s",g.rotary?"136":"31");
    std::snprintf(model.name,sizeof(model.name),"models/v_m249.mdl");
    Check(!MachinegunStudioEvent(&ev,&view),"stock weapon retains stock flash handling");
    events.EV_FindModelIndex=lookup;engine.pfnRandomLong=rng;
    studio.GetModelByIndex=studioModel;effects.CL_TempEntAlloc=alloc;
    Select(g);
}
void BulletEffects()
{
    Select(types[1]);
    event_args_t e{};
    e.entindex=2;e.bparam1=1;
    auto observed=[](int gun,unsigned expected){
        std::ostringstream stream;
        FindWeaponModule(gun)->diagnostics(stream);
        const auto text=stream.str();
        const auto at=text.find("\"impacts\":");
        return at!=std::string::npos && std::stoul(text.substr(at+10))==expected;
    };
    const auto prior=particles;
    obstacle.solid=SOLID_BSP;
    hitFraction=.25f;
    mg3Fire(&e);
    Check(tracePass==2 && particles==prior+2 && secondStart==2048+8 && secondLength==3072,
        "two brush hits with power 35, concrete and half remaining distance");
    Check(observed(96,0),"MG3 brush impacts do not appear in M249EX diagnostics");
    Check(observed(45,2),"MG3 brush impacts belong to machine gun diagnostics");
    hitFraction=4000.f/8192.f;
    m134Fire(&e);
    Check(tracePass==2 && particles==prior+4,"M134 inclusive 4000 threshold");
    hitFraction=4001.f/8192.f;
    m134Fire(&e);
    Check(tracePass==1 && particles==prior+5,"M134 stops beyond 4000");
    hitFraction=.25f;hitGroup=8;
    mg3Fire(&e);
    Check(tracePass==1 && particles==prior+6,"shield stops trace");
    hitGroup=0;obstacle.solid=SOLID_BBOX;obstacle.player=1;
    mg3Fire(&e);
    Check(tracePass==2 && particles==prior+6 && secondStart==2048+42 && secondLength==4608,
        "no wall sparks on players, non-brush continuation");
    Check(observed(96,0) && observed(45,6),"separate brush diagnostics across both new families");
    obstacle.player=0;obstacle.solid=SOLID_BSP;
    e.bparam1=0;
    m249Fire(&e);
    Check(tracePass==7 && particles==prior+13,"existing M249EX seven-hit trace preserved");
    Check(observed(96,7) && observed(45,6),"original weapon only counts its own hits");
    Check(pushes==pops && pushes==impacts,"balanced event prediction stack");
    hitFraction=1.f;
}
void SpinPackets()
{
    const auto n=soundCalls;
    unsigned char data[]{128,0,2};
    spin("",3,nullptr);spin("",2,data);spin("",4,data);
    for (unsigned char index:{0,1,3,33}) { data[2]=index;spin("",3,data); }
    data[2]=2;data[1]=2;spin("",3,data);
    data[1]=0;data[0]=0;spin("",3,data);
    Check(soundCalls==n,"reject invalid, own, zero and missing source packets");
    data[0]=128;
    for (int down=0;down<2;++down)
    {
        data[1]=static_cast<unsigned char>(down);
        spin("",3,data);
        Check(lastOwner==2 && lastSoundX==91 && lastPitch==100 && Near(lastVolume,128.f/255.f) &&
            !lastAttenuation && !std::strcmp(lastSound,down ? "weapons/m134_spindown.wav" : "weapons/m134_spinup.wav"),
            "remote spin volume, origin and sample");
    }
    Check(soundCalls==n+2,"one sound per valid packet");
}
}

namespace csol::client
{
cl_enginefunc_t engine{};
cl_exportfuncs_t downstream{};
engine_studio_api_t studio{};
const WeaponDefinition* FindWeaponDefinition(int id)
{
    return id==fixture::definition.id ? &fixture::definition : nullptr;
}
const WeaponCurrent& CurrentExtendedWeapon() { return fixture::current; }
bool WeaponPresentationAllowed(int id) { return fixture::selected==id; }
bool HumanKickWeaponPresentationAllowed(int,int) { return !fixture::kickActive; }
void ReconcileWeaponAnimation(int id,int model,int sequence,int body,bool)
{
    fixture::Check(id==fixture::selected && model==id+100,"selected weapon and viewmodel");
    engine.pfnWeaponAnim(sequence,body);
}
float SharedRandomFloat(unsigned seed,float low,float high)
{
    ++fixture::spreadCalls;
    const unsigned offset=seed-fixture::expectedShotSeed;
    fixture::Check(offset<=4 && low==-.5f && high==.5f,"seeded spread inputs");
    return offset==2 || offset==3 ? -.25f : .25f;
}

}
int main()
{
    fixture::Setup();
    if (fixture::failures) return 1;
    for (const auto& g:fixture::types)
    {
        const auto start=fixture::checks;
        fixture::Prediction(g);
        fixture::Replay(g);
        fixture::ReloadClock(g);
        fixture::CorrectedSpin(g);
        fixture::Events(g);
        fixture::FlashEvents(g);
        fixture::AuthoritativeBurst(g);
        fixture::MovementSpread(g);
        fixture::WireAccuracy(g);
        std::cout << g.classname << " checks=" << fixture::checks-start << '\n';
    }
    fixture::SpinPackets();
    fixture::BulletEffects();
    csol::client::ShutdownWeaponModules();
    std::cout << "checks=" << fixture::checks << " failures=" << fixture::failures << '\n';
    return fixture::failures ? 1 : 0;
}
