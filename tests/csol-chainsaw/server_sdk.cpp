// SPDX-License-Identifier: GPL-3.0-or-later
// Actual production weapon and native ItemPostFrame with bounded SDK callbacks.
// Damage/trace and default-deploy/reload acceptance below are explicit fixtures.
#include "../csol-scenario-rules-session/sdk_engine.hpp"
#include "../../native/csol/server/weapons/wpn_chainsaw.cpp"
#include <functional>
#include "bot_observer.hpp"

namespace chainsaw_fixture {
using sdk_test::Engine;
unsigned checks{},failures{},animations{},events{},playerAnimations{},reloads{};
int lastAnimation=-1,first=-1,second=-1;
bool reloadAccepted{},deployAccepted{},cancelAnimation{},cancelPlayerAnimation{},nativeReload{};
int messageType{},messageBytes{};
std::function<void()> messageHook;
CBasePlayer* owner{};
void Check(bool value,const char* label)
{++checks;if(!value){++failures;std::cerr<<"FAIL "<<label<<'\n';}}
BOOL Reload(IReGameHook_CBasePlayerWeapon_DefaultReload* next,CBasePlayerWeapon* w,int clip,int animation,float delay)
{++reloads;Check(clip==200&&animation==6&&delay==3.f,"original reload arguments");
 return nativeReload?next->callNext(w,clip,animation,delay):reloadAccepted;}
BOOL Deploy(IReGameHook_CBasePlayerWeapon_DefaultDeploy*,CBasePlayerWeapon*,char* view,char* player,int animation,char* pose,int)
{
    Check(!std::strcmp(view,saw::ViewModel)&&!std::strcmp(player,saw::PlayerModel)&&
        !std::strcmp(pose,"chainsaw")&&(animation==1||animation==2),"original deployment identity");
    return deployAccepted;
}
void PlayerAnimation(IReGameHook_CBasePlayer_SetAnimation*,CBasePlayer*,PLAYER_ANIM)
{++playerAnimations;if(cancelPlayerAnimation)owner->m_pActiveItem=nullptr;}
weapon_data_t State(const CChainsaw& weapon){weapon_data_t state{};weapon.Pack(state);return state;}
int Phase(const CChainsaw& weapon){return State(weapon).m_iWeaponState&3;}
void Run(Engine& e)
{
    e.Prepare("0");g_pGameRules=InstallGameRules();
    Check(g_pGameRules&&!CSOL_RulesRejected(),"real native SDK rules");
    auto* pe=e.Reserve(1,"player");
    auto* p=GetClassPtr<CCSPlayer>(reinterpret_cast<CBasePlayer*>(&pe->v));owner=p;
    p->pev->flags=FL_CLIENT|FL_ONGROUND;p->pev->health=100;p->pev->deadflag=DEAD_NO;
    p->m_iTeam=CT;p->m_iJoiningState=JOINED;p->m_iNumSpawns=1;p->has_disconnected=false;
    p->m_iFOV=90;p->pev->fov=90;p->m_bCanShoot=true;
    auto* entity=e.Reserve(48,saw::Classname);
    auto* w=GetClassPtr<CCSPlayerWeapon>(reinterpret_cast<CChainsaw*>(&entity->v));
    w->m_iId=saw::Id;w->m_pPlayer=p;w->pev->owner=pe;w->m_iPrimaryAmmoType=1;
    p->m_pActiveItem=w;p->m_rgpPlayerItems[PRIMARY_WEAPON_SLOT]=w;
    p->m_rgAmmo[1]=100;w->m_iClip=10;
    g_engfuncs.pfnMessageBegin=[](int,int id,const float*,edict_t*)
    {messageType=id;messageBytes=0;if(messageHook)messageHook();};
    g_engfuncs.pfnMessageEnd=[](){
        if(messageType==SVC_WEAPONANIM&&cancelAnimation)owner->m_pActiveItem=nullptr;};
    g_engfuncs.pfnWriteByte=[](int value){
        if(messageType==SVC_WEAPONANIM&&!messageBytes++){++animations;lastAnimation=value;}};
    g_engfuncs.pfnMakeVectors=[](const float*){
        gpGlobals->v_forward=Vector(1,0,0);gpGlobals->v_right=Vector(0,1,0);gpGlobals->v_up=Vector(0,0,1);};
    g_engfuncs.pfnCanSkipPlayer=[](const edict_t*){return 0;};
    g_engfuncs.pfnPlaybackEvent=[](int,const edict_t*,unsigned short,float,float*,float*,float,float,int,int,int a,int b)
    {++events;first=a;second=b;};
    g_engfuncs.pfnTraceLine=[](const float*,const float* end,int,edict_t*,TraceResult* tr)
    {*tr={};tr->flFraction=1;tr->vecEndPos=Vector(end);};
    g_engfuncs.pfnTraceHull=[](const float*,const float* end,int,int hull,edict_t*,TraceResult* tr)
    {Check(hull==head_hull,"original primary fallback hull");*tr={};tr->flFraction=1;tr->vecEndPos=Vector(end);};
    g_engfuncs.pfnFindEntityInSphere=[](edict_t*,const float*,float range)->edict_t*
    {Check(range==125.f,"original secondary radius");return &Engine::self->edicts[0];};
    g_ReGameHookchains.m_CBasePlayerWeapon_DefaultReload.registerHook(Reload,192);
    g_ReGameHookchains.m_CBasePlayerWeapon_DefaultDeploy.registerHook(Deploy,192);
    g_ReGameHookchains.m_CBasePlayer_SetAnimation.registerHook(PlayerAnimation,192);
    w->Precache();stopMessage=REG_USER_MSG(saw::StopMessage,1);
    ItemInfo info{};Check(w->GetItemInfo(&info)&&info.iId==193&&info.iMaxClip==200&&
        info.iMaxAmmo1==200&&info.iSlot==0&&info.iPosition==1&&!std::strcmp(info.pszAmmo1,"chainsaw"),"original ItemInfo");
    Check(CSOL_RegisterItemInfo(info)&&CSOL_IsChainsaw(*w),"actual extended registry/type");
    CBasePlayerWeapon foreign;foreign.pev=w->pev;foreign.m_iId=saw::Id;
    Check(!CSOL_IsChainsaw(foreign),"numeric ID/classname cannot impersonate compiled type");
    Check(dynamic_cast<CSOLWeaponDamageSource*>(w)->DamageWeaponId()==193,"actual source provider");
    std::array<float,7> melee{};
    Check(w->MonsterMeleeType()==0&&w->MonsterMeleeParameters(melee)==0&&
        melee==std::array<float,7>{1,1,1,1,1,1,.7f},"actual false predicate and default parameter writes");
    // Deploy acceptance is explicit; the actual weapon must only mark completion on success.
    deployAccepted=false;Check(!w->Deploy()&&!w->DeploymentComplete(),"rejected deployment stays incomplete");
    deployAccepted=true;Check(w->Deploy()&&w->DeploymentComplete()&&Phase(*w)==0&&
        p->m_flNextAttack==saw::DeployTime&&w->m_flTimeWeaponIdle==saw::DeployIdle,"accepted original deploy clocks");
    ChainsawBotObserver bot;auto* previousBots=TheBots;TheBots=&bot;
    w->m_iClip=0;const auto emptyDeadline=w->m_flNextPrimaryAttack;w->PrimaryAttack();TheBots=previousBots;
    Check(bot.calls==1&&bot.event==EVENT_WEAPON_FIRED_ON_EMPTY&&bot.actor==p&&!bot.other,
        "normal empty attempt dispatches original Bot event2 with owner and null other");
    Check(w->m_flNextPrimaryAttack==emptyDeadline&&Phase(*w)==0,"empty idle attempt adds no invented attack delay");
    w->m_iClip=10;
    w->PrimaryAttack();Check(Phase(*w)==1&&w->m_iClip==10&&lastAnimation==3&&first==0&&second==0&&
        w->m_flNextPrimaryAttack==.5f,"startup is not a fuel-consuming trace");
    w->PrimaryAttack();Check(w->m_iClip==9&&lastAnimation==4&&first==0&&second==1&&
        w->m_flNextPrimaryAttack==saw::CycleTime,"running saw consumes one fuel and emits original event");
    for(int fuel:{9,0}) {
        w->m_iClip=fuel;const auto count=events;w->SecondaryAttack();
        Check(w->m_iClip==fuel&&Phase(*w)==2&&first==1&&second==0&&events==count+1,
            "right click works empty and never spends fuel");
        Check(w->m_flNextPrimaryAttack==saw::SwingDelay&&w->m_flNextSecondaryAttack==saw::SwingDelay,
            "original secondary clocks");
    }
    w->m_iClip=4;w->m_iShotsFired=17;w->m_bDelayFire=true;
    reloadAccepted=false;w->Reload();Check(w->m_iShotsFired==17&&w->m_bDelayFire&&Phase(*w)==2,"rejected reload preserves direct state");
    reloadAccepted=true;w->Reload();Check(w->m_iShotsFired==0&&!w->m_bDelayFire&&Phase(*w)==0&&
        w->m_flTimeWeaponIdle==3,"accepted reload direct state");
    const auto state=State(*w);
    Check(csol::balrog::UnpackCount({state.fuser2,state.fuser3})==0&&state.iuser1==saw::PredictionTag,
        "prediction wire validity and full count");
    w->m_flNextPrimaryAttack=w->m_flNextSecondaryAttack=0;p->m_flNextAttack=0;p->pev->button=IN_ATTACK2;
    cancelPlayerAnimation=true;const auto priorEvents=events;
    w->ItemPostFrame();
    Check(p->m_pActiveItem==nullptr&&(p->pev->button&IN_ATTACK2)&&events==priorEvents,
        "actual ItemPostFrame cancels before clearing right click after callback switches weapon");
    cancelPlayerAnimation=false;p->m_pActiveItem=w;
    w->m_flNextPrimaryAttack=0;w->m_iClip=4;
    cancelAnimation=true;const auto priorClip=w->m_iClip;w->PrimaryAttack();
    Check(p->m_pActiveItem==nullptr&&w->m_iClip==priorClip,"startup animation cancellation stops before fuel mutation");
    cancelAnimation=false;p->m_pActiveItem=w;
    messageHook=[&]{p->m_pActiveItem=nullptr;};const auto phase=Phase(*w);w->SecondaryAttack();
    Check(Phase(*w)==phase,"reliable stop-message cancellation precedes secondary state writes");
    messageHook={};p->m_pActiveItem=w;
    // Exercise real DefaultReload and its original per-client audio branch.
    e.globals.maxClients=10;
    e.Reserve(2,"player");
    const auto player=[&](int index,float x,int flags=FL_CLIENT)->CBasePlayer* {
        auto* ed=e.Reserve(index,"player");
        auto* result=GetClassPtr<CCSPlayer>(reinterpret_cast<CBasePlayer*>(&ed->v));
        result->pev->flags=flags;result->pev->origin=Vector(x,0,0);return result;};
    player(3,1.9f);player(4,0,FL_DORMANT);player(5,2.1f,FL_DORMANT|FL_CLIENT);
    player(6,512);player(7,512.01f);e.Reserve(8,"player")->free=TRUE;
    player(9,0);player(10,511.99f);player(11,0);
    struct Message {int destination,id,recipient;std::vector<int> bytes;};
    std::vector<Message> messages;std::vector<int> indices;unsigned searches{};
    e.onFind=[&](auto*,const char*,const char*){++searches;};
    e.onIndexLookup=[&](int index,auto*){indices.push_back(index);};
    // Engine callbacks are raw function pointers; bounded records use static storage.
    static std::vector<Message>* capture;capture=&messages;
    g_engfuncs.pfnMessageBegin=[](int destination,int id,const float*,edict_t* recipient){
        capture->push_back({destination,id,Engine::Index(recipient),{}});};
    g_engfuncs.pfnWriteByte=[](int value){capture->back().bytes.push_back(value&255);};
    g_engfuncs.pfnMessageEnd=[]{};
    nativeReload=true;w->m_iClip=4;p->m_rgAmmo[1]=100;w->Reload();nativeReload=false;
    e.onFind={};e.onIndexLookup={};
    Check(w->m_fInReload&&w->m_flTimeWeaponIdle==3.f&&p->m_flNextAttack==3.f,
        "actual DefaultReload accepts original clocks and pending state");
    std::vector<int> audienceIndices;for(int index:indices)if(index>=1&&index<=10)audienceIndices.push_back(index);
    Check(audienceIndices==std::vector<int>({1,2,3,4,5,6,7,8,9,10})&&searches==0,
        "actual reload scans player slots once without classname search");
    std::map<int,int> audience;
    for(const auto& message:messages)if(message.id==gmsgReloadSound){
        Check(message.destination==MSG_ONE&&message.bytes.size()==2&&message.bytes[1]==1,
            "actual reload sends original two wire bytes");
        if(message.bytes.size()==2)Check(audience.emplace(message.recipient,message.bytes[0]).second,
            "each reload recipient receives one message");}
    Check(audience==std::map<int,int>{{3,255},{5,254},{6,255},{9,255},{10,0}},
        "reload owner/dormant/free filters and 512-unit wire boundary match original");
    g_ReGameHookchains.m_CBasePlayerWeapon_DefaultReload.unregisterHook(Reload);
    g_ReGameHookchains.m_CBasePlayerWeapon_DefaultDeploy.unregisterHook(Deploy);
    g_ReGameHookchains.m_CBasePlayer_SetAnimation.unregisterHook(PlayerAnimation);
}
}
int main()
{
    try {auto engine=std::make_unique<sdk_test::Engine>();chainsaw_fixture::Run(*engine);
        std::cout<<"{\"checks\":"<<chainsaw_fixture::checks<<",\"failures\":"<<chainsaw_fixture::failures<<"}\n";
        return chainsaw_fixture::failures?1:0;
    } catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}
}
