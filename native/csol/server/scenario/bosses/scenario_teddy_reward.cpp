// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "scenario_teddy_reward.h"
#include "../core/scenario_runtime.h"
#include "../core/scenario_session.h"
#include "../core/scenario_player_runtime.h"
#include "../core/game_rules_gate.h"
#include "../../buy_menu.h"
#include "../../weapons/weapon_slots.h"
#include "../../weapons/weapon_service.h"
#include "../../weapons/wpn_skull3.h"
#include "../../weapons/wpn_skull5.h"
#include "../../weapons/wpn_balrog11.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>

#pragma clang fp contract(off)
LINK_ENTITY_TO_CLASS(weaponbox3, CCSOLTeddyWeaponReward, CCSEntity)

namespace {
struct Record { int id,slot;const char* classname;const char* model;int paired;bool (*ready)(); };
// Original HW constructors, SHA c7bddf..ac7783: Janus1 37A821B9,
// JanusMK5 37A81E0D, Skull5 37A7CC3B, Skull3 37A7E25B,
// Balrog7 37A7F986, Balrog11 37A80F2B. Each writes manager.vector[id].
constexpr std::array<Record,6> records{{
    {228,PISTOL_SLOT,"weapon_janus1",CSOLTeddyWeaponRewardModels[1],0,nullptr},
    {223,PRIMARY_WEAPON_SLOT,"weapon_janusmk5",CSOLTeddyWeaponRewardModels[2],0,nullptr},
    {112,PRIMARY_WEAPON_SLOT,"weapon_skull5",CSOLTeddyWeaponRewardModels[3],0,CSOL_Skull5Ready},
    {142,PRIMARY_WEAPON_SLOT,"weapon_skull3",CSOLTeddyWeaponRewardModels[4],143,CSOL_Skull3Ready},
    {172,PRIMARY_WEAPON_SLOT,"weapon_balrog7",CSOLTeddyWeaponRewardModels[5],0,nullptr},
    {203,PRIMARY_WEAPON_SLOT,"weapon_balrog11",CSOLTeddyWeaponRewardModels[6],0,CSOL_Balrog11Ready}}};
// HW37A53616/23 ->37A53723/25 creates four words in SharedData+1954;
// HW37A37CE0 consumes CRT rand()%size before the Gift's engine RandomLong.
constexpr std::array defaultModels{CSOLTeddyWeaponRewardModels[7],CSOLTeddyWeaponRewardModels[8],
    CSOLTeddyWeaponRewardModels[9],CSOLTeddyWeaponRewardModels[10]};
constexpr const char* precacheModel=CSOLTeddyWeaponRewardModels[0]; // MP11546200
struct Resources {
    std::weak_ptr<const CSOLScenarioEntityAccess> access;
    std::array<int,6> rewards{};
    std::array<int,4> defaults{};
    int supply{},message{};
    std::uint64_t generation{};
};
Resources resources;
bool messageOpen{};
bool precacheBusy{};
std::uint64_t precacheGeneration{};
bool Ready(const std::shared_ptr<const CSOLScenarioEntityAccess>& access){
    return !precacheBusy&&access&&access->Allowed()&&resources.access.lock()==access&&
        resources.supply>0&&resources.message>=64&&resources.message<=255&&
        std::all_of(resources.rewards.begin(),resources.rewards.end(),[](int n){return n>0;})&&
        std::all_of(resources.defaults.begin(),resources.defaults.end(),[](int n){return n>0;});
}
const Record* Find(int id){for(const auto& r:records)if(r.id==id)return &r;return nullptr;}
bool Registered(const Record& record)
{
    if(!record.ready||!record.ready())return false;
    const auto* info=CSOL_ItemInfo(record.id);
    if(!info||!info->pszName||std::strcmp(info->pszName,record.classname))return false;
    if(record.paired){
        const auto* paired=CSOL_ItemInfo(record.paired);
        if(!paired||!paired->pszName||std::strcmp(paired->pszName,"weapon_skull3d"))return false;
    }
    return true;
}
bool Finite(const Vector& origin)
{return std::isfinite(origin.x)&&std::isfinite(origin.y)&&std::isfinite(origin.z);}
}

struct CSOLTeddyWeaponRewardState {
    std::weak_ptr<CCSOLScenarioRuntime> runtime;
    std::shared_ptr<CCSOLScenarioSession> session;
    std::shared_ptr<CCSOLScenarioPlayerRuntime> players;
    std::shared_ptr<const CSOLScenarioEntityAccess> access;
    EHANDLE entity;
    const CCSOLTeddyWeaponReward* identity{};
    std::uint64_t resourceGeneration{};
    const Record* record{};
    float lastNotice{}; // MP1155302E zero, MP1154E531 strict(now > last+.1).
    bool spawned{},retired{},busy{};
    bool Authority(const CSOLScenarioSdkScope& sdk) const {
        const auto owner=runtime.lock();
        return sdk.Current()&&access&&access->Allowed()&&!precacheBusy&&
            resources.generation==resourceGeneration&&owner&&!owner->Closing()&&
            owner->session==session&&owner->players==players&&players&&players->Active()&&
            session&&session->State()==CSOLScenarioSessionState::Active&&
            session->Map().EntityAccess()==access;
    }
    CCSOLTeddyWeaponReward* Attached(const CSOLScenarioSdkScope& sdk) const {
        if(!sdk.Current()||!access||!access->Allowed()||retired)return nullptr;
        auto* current=dynamic_cast<CCSOLTeddyWeaponReward*>(entity.Get<CBaseEntity>());
        return current&&current==identity&&current->m_state.get()==this&&
            !(current->pev->flags&FL_KILLME)?current:nullptr;
    }
    CCSOLTeddyWeaponReward* Current(const CSOLScenarioSdkScope& sdk) const
    {return Authority(sdk)?Attached(sdk):nullptr;}
    void Remove(const CSOLScenarioSdkScope& sdk){
        auto* current=Attached(sdk);retired=true;
        if(!current)return;
        current->SetThink(nullptr);current->SetTouch(nullptr);current->pev->nextthink=0;
        UTIL_Remove(current);
    }
    static std::shared_ptr<CSOLTeddyWeaponRewardState> Create(
        const std::shared_ptr<CCSOLScenarioRuntime>& runtime,const Vector& origin,
        csol::scenario::ConfigError& error);
};

namespace {
struct Player {
    CSOLTeddyWeaponRewardState& state;
    const CSOLScenarioSdkScope& sdk;
    EHANDLE handle;
    CBasePlayer* identity{};
    std::shared_ptr<const CSOLScenarioPlayerRuntimeState> life;
    std::uint64_t nativeSpawn{},generation{};
    int spawns{},userid{},deadflag{};
    Player(CSOLTeddyWeaponRewardState& owner,const CSOLScenarioSdkScope& scope,CBasePlayer& player)
        :state(owner),sdk(scope),handle(&player),identity(&player),
        life(owner.players->Find(handle)),nativeSpawn(life?life->nativeSpawnSerial:0),
        generation(life?life->generation:0),spawns(player.m_iNumSpawns),
        userid(GETPLAYERUSERID(player.edict())),deadflag(player.pev->deadflag){}
    CBasePlayer* Current() const {
        if(!state.Current(sdk)||!life||state.players->Find(handle)!=life||
            life->generation!=generation||life->nativeSpawnSerial!=nativeSpawn)return nullptr;
        auto* player=handle.Get<CBasePlayer>();
        if(!player||player!=identity||player->has_disconnected||player->m_iNumSpawns!=spawns||
            player->pev->deadflag!=deadflag||(player->pev->flags&(FL_KILLME|FL_DORMANT)))return nullptr;
        const int now=GETPLAYERUSERID(player->edict());
        return state.Current(sdk)&&handle.Get<CBasePlayer>()==identity&&now==userid&&
            state.players->Find(handle)==life&&life->generation==generation&&life->nativeSpawnSerial==nativeSpawn&&
            player->m_iNumSpawns==spawns&&player->pev->deadflag==deadflag&&!player->has_disconnected?player:nullptr;
    }
};
void Notice(CSOLTeddyWeaponRewardState& state,const CSOLScenarioSdkScope& sdk,Player& target)
{
    auto* player=target.Current();
    if(!player||CSOL_ZombiePlayer(player)||!gpGlobals||messageOpen||
        !(gpGlobals->time>state.lastNotice+0.1f)||resources.access.lock()!=state.access||
        resources.message<64||resources.message>255)return;
    // Original special kind1/2 subclasses have separate +379C/+37A3
    // suppression. Their host mapping is an explicit incomplete boundary;
    // neither C++ RTTI nor team is a substitute for that original predicate.
    messageOpen=true;
    struct Finish {~Finish(){messageOpen=false;}} finish;
    MESSAGE_BEGIN(MSG_ONE_UNRELIABLE,resources.message,nullptr,player->pev);
    WRITE_BYTE(0xA9);WRITE_STRING("");MESSAGE_END();
    if(state.Current(sdk)&&target.Current())state.lastNotice=gpGlobals->time;
}
struct Grant {
    CSOLTeddyWeaponRewardState& state;
    const CSOLScenarioSdkScope& sdk;
    Player& target;
    bool attempted{};
    static bool Run(void* context){
        auto& call=*static_cast<Grant*>(context);
        auto* player=call.target.Current();
        if(!player)return false;
        const auto* record=call.state.record;
        if(player->m_rgpPlayerItems[record->slot])return true;
        call.attempted=true;
        // Actual GiveNamedItem -> CREATE/DispatchSpawn/DispatchTouch ->
        // DefaultTouch/AddPlayerItem/Attach. Its return never gates box removal
        // in MP1154CFB9/D066. A null return is explicitly not a delivered gun.
        const auto* item=player->GiveNamedItem(record->classname);
        if(!call.state.Current(call.sdk)||!(player=call.target.Current()))return false;
        if(!item)ALERT(at_error,"[CSOL] Teddy reward CREATE failed: %s\n",record->classname);
        if(record->paired){
            item=player->GiveNamedItem("weapon_skull3d"); // HW143 record37A7E388
            if(!call.state.Current(call.sdk)||!call.target.Current())return false;
            if(!item)ALERT(at_error,"[CSOL] Teddy reward CREATE failed: weapon_skull3d\n");
        }
        return true;
    }
};
}

bool CSOL_PrecacheTeddyWeaponRewards(
    const std::shared_ptr<const CSOLScenarioEntityAccess>& access,csol::scenario::ConfigError& error)
{
    CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(access.get()));
    const auto generation=++precacheGeneration;
    const auto current=[&](){return sdk.Current()&&access&&access->Allowed()&&precacheGeneration==generation;};
    if(precacheBusy){error.message="Teddy reward cold preparation reentered";return false;}
    if(!current())return false;
    resources={};precacheBusy=true;
    struct Finish {~Finish(){precacheBusy=false;}} finish;
    if(!g_engfuncs.pfnPrecacheModel||!g_engfuncs.pfnRegUserMsg||
        !g_engfuncs.pfnMessageBegin||!g_engfuncs.pfnMessageEnd||
        !g_engfuncs.pfnWriteByte||!g_engfuncs.pfnWriteString)return false;
    Resources candidate;candidate.access=access;candidate.generation=generation;
    candidate.supply=PRECACHE_MODEL(const_cast<char*>(precacheModel));
    if(!current())return false;
    for(std::size_t i=0;i<records.size();++i){
        candidate.rewards[i]=PRECACHE_MODEL(const_cast<char*>(records[i].model));
        if(!current())return false;
    }
    for(std::size_t i=0;i<defaultModels.size();++i){
        candidate.defaults[i]=PRECACHE_MODEL(const_cast<char*>(defaultModels[i]));
        if(!current())return false;
    }
    candidate.message=REG_USER_MSG("MPToCL",-1); // MP1148D853..D864.
    if(!current())return false;
    if(candidate.supply<=0||candidate.message<64||candidate.message>255||
        std::any_of(candidate.rewards.begin(),candidate.rewards.end(),[](int n){return n<=0;})||
        std::any_of(candidate.defaults.begin(),candidate.defaults.end(),[](int n){return n<=0;})){
        error.message="Teddy weaponbox3 model/message precache failed";return false;
    }
    resources=std::move(candidate);return true;
}

bool CSOL_TeddyWeaponRewardsAvailable()
{
    // Three actual weapon bodies remain absent. Verified flags_mp40 maps to
    // the named host PVS-bypass flag; this host has no original distance gate.
    for(const auto& record:records)if(!Registered(record))return false;
    return true;
}
const char* CSOL_TeddyWeaponRewardsUnavailableReason()
{return "Teddy rewards incomplete: weapon_janus1, weapon_janusmk5, weapon_balrog7";}

std::shared_ptr<CSOLTeddyWeaponRewardState> CSOLTeddyWeaponRewardState::Create(
    const std::shared_ptr<CCSOLScenarioRuntime>& runtime,const Vector& origin,
    csol::scenario::ConfigError& error)
{
    const auto session=runtime?runtime->session:nullptr;
    CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(session.get()));
    const auto access=session?session->Map().EntityAccess():nullptr;
    if(!session||!sdk.Current()||!access||!access->Allowed()||runtime->Closing()||
        !runtime->players||!runtime->players->Active()||
        runtime->RuleProfile()!=csol::scenario::RulesProfile::StandardVer2||
        session->State()!=CSOLScenarioSessionState::Active)return {};
    if(!gpGlobals||!Finite(origin)||!Ready(access)||
        !g_engfuncs.pfnCreateNamedEntity||!g_engfuncs.pfnSetModel||!g_engfuncs.pfnSetOrigin||
        !g_engfuncs.pfnSetSize){error.message="Teddy weaponbox3 cold resources/engine services are unavailable";return {};}
    auto state=std::make_shared<CSOLTeddyWeaponRewardState>();
    state->runtime=runtime;state->session=session;state->players=runtime->players;
    state->access=access;state->resourceGeneration=resources.generation;
    const auto name=ALLOC_STRING("weaponbox3");
    if(!state->Authority(sdk))return {};
    auto* edict=CREATE_NAMED_ENTITY(name);
    if(!state->Authority(sdk))return {};
    const EHANDLE allocated(edict);
    if(FNullEnt(edict)){error.message="Teddy weaponbox3 entity allocation failed";return {};}
    if(!state->Authority(sdk))return {};
    auto* box=dynamic_cast<CCSOLTeddyWeaponReward*>(allocated.Get<CBaseEntity>());
    if(!box||box->m_state||(box->pev->flags&FL_KILLME)){
        error.message="Teddy weaponbox3 factory/private-data identity mismatch";return {};
    }
    state->entity=box;state->identity=box;box->m_state=state;
    box->pev->origin=origin;box->pev->angles=g_vecZero;
    const int spawned=DispatchSpawn(edict); // Original Create before final RNG/setter.
    if(!state->Current(sdk)||spawned<0||!state->spawned){
        state->Remove(sdk);error.message="Teddy weaponbox3 Spawn failed or authority changed";return {};
    }
    return state;
}

bool CSOL_CreateTeddyWeaponReward(const std::shared_ptr<CCSOLScenarioRuntime>& runtime,
    const Vector& origin,int originalWeaponId,csol::scenario::ConfigError& error)
{
    if(!Find(originalWeaponId)){error.message="Teddy weaponbox3 identity is outside the six proven rewards";return false;}
    auto state=CSOLTeddyWeaponRewardState::Create(runtime,origin,error);
    if(!state)return false;
    CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(state->session.get()));
    auto* box=state->Current(sdk);
    if(box&&box->SetOriginalWeapon(originalWeaponId,error))return true;
    state->Remove(sdk);return false;
}
bool CSOL_CreateTeddyRandomWeaponReward(const std::shared_ptr<CCSOLScenarioRuntime>& runtime,
    const Vector& origin,std::span<const int,6> weapons,csol::scenario::ConfigError& error)
{
    for(int id:weapons)if(!Find(id)){error.message="Teddy random reward pool contains an unproven identity";return false;}
    if(!g_engfuncs.pfnRandomLong){error.message="Teddy reward RandomLong is unavailable";return false;}
    auto state=CSOLTeddyWeaponRewardState::Create(runtime,origin,error);
    if(!state)return false;
    CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(state->session.get()));
    const int selected=RANDOM_LONG(0,5);
    auto* box=state->Current(sdk);
    if(box&&selected>=0&&selected<6&&box->SetOriginalWeapon(weapons[selected],error))return true;
    state->Remove(sdk);return false;
}

void CCSOLTeddyWeaponReward::Spawn()
{
    const auto state=m_state;if(!state)return;
    CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(state->session.get()));
    // Host adaptation: cold preparation executes original11546200's model
    // consumer before Spawn; no empty Precache override pretends to execute it.
    if(!state->Current(sdk)||!Ready(state->access))return;
    // MP11549D00 mode15: toss, trigger, fixed hull, no timed Think.
    pev->movetype=MOVETYPE_TOSS;pev->solid=SOLID_TRIGGER;
    // Original flags_mp40 (MP1140BA42) skips PVS but not the remaining pack
    // gates. Host AddToFullPack consumes and strips this named custom bit.
    pev->effects|=EF_FORCEVISIBILITY;
    SetThink(nullptr);pev->nextthink=0;
    UTIL_SetSize(pev,Vector(-16,-16,0),Vector(16,16,16));
    if(!state->Current(sdk))return;
    UTIL_SetOrigin(pev,pev->origin);
    if(!state->Current(sdk))return;
    // Original HW default selector consumes rand even though the setter
    // immediately replaces this model. No engine RandomLong substitute.
    const auto index=static_cast<unsigned>(std::rand())%defaultModels.size();
    SET_MODEL(edict(),defaultModels[index]);
    if(!state->Current(sdk))return;
    state->spawned=pev->modelindex==resources.defaults[index];
    // Original pev280=1 is showalways: it only skips the rules+170 distance
    // filter before the PVS stage. The matched host pack has no such filter;
    // no fake entvars storage or additional visibility bypass is needed.
}
bool CCSOLTeddyWeaponReward::SetOriginalWeapon(int originalWeaponId,csol::scenario::ConfigError& error)
{
    const auto state=m_state;if(!state)return false;
    CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(state->session.get()));
    if(!state->Current(sdk)||!state->spawned||state->busy)return false;
    const auto* record=Find(originalWeaponId);
    if(!record){error.message="Teddy reward setter requires a proven identity";return false;}
    if(!Registered(*record)){
        error.message=std::string("Teddy reward actual weapon implementation unavailable: ")+record->classname;
        return false;
    }
    state->busy=true;
    struct Finish {CSOLTeddyWeaponRewardState& state;~Finish(){state.busy=false;}} finish{*state};
    state->record=record;
    SET_MODEL(edict(),record->model);
    if(!state->Current(sdk))return false;
    const auto index=static_cast<std::size_t>(record-records.data());
    if(pev->modelindex!=resources.rewards[index]){
        error.message="Teddy reward setter model identity mismatch";return false;
    }
    return true;
}
void CCSOLTeddyWeaponReward::Touch(CBaseEntity* other)
{
    const auto state=m_state;if(!state||state->busy||!state->record)return;
    CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(state->session.get()));
    if(!state->Current(sdk)){state->Remove(sdk);return;}
    auto* player=dynamic_cast<CBasePlayer*>(other);
    if(!player)return;
    Player target(*state,sdk,*player);
    if(!target.Current())return;
    const bool isPlayer=player->IsPlayer()!=FALSE;
    if(!target.Current()||!isPlayer||player->m_bIsVIP||CSOL_ZombiePlayer(player))return;
    state->busy=true;
    struct Finish {CSOLTeddyWeaponRewardState& state;~Finish(){state.busy=false;}} finish{*state};
    if(!Registered(*state->record)){
        ALERT(at_error,"[CSOL] Teddy reward implementation became unavailable: %s\n",state->record->classname);
        return;
    }
    Grant grant{*state,sdk,target};
    const bool completed=CSOL_WithInternalWeaponGrant(*player,Grant::Run,&grant);
    if(!state->Current(sdk)||!target.Current())return;
    if(!completed)return;
    if(grant.attempted)state->Remove(sdk); // CREATE/AddPlayerItem failure still removes original box.
    else Notice(*state,sdk,target);
}
void CCSOLTeddyWeaponReward::OnDestroy()
{if(m_state)m_state->retired=true;m_state.reset();CBaseEntity::OnDestroy();}
