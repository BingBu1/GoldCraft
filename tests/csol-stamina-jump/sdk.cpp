// SPDX-License-Identifier: GPL-3.0-or-later
#define CSOL_PHASE_SDK_LIBRARY
#include "../csol-challenge-phase/sdk.cpp"
#undef CSOL_PHASE_SDK_LIBRARY
#include "pm_defs.h"
#include "pm_movevars.h"
#include "in_buttons.h"
#include "../../native/csol/scenario/custom/sprint_prediction.hpp"
#include "../../native/csol/player_collision.hpp"
namespace jump_sdk
{
using namespace phase_sdk;
playermove_t* pmove{};
CCSPlayer* pmoveplayer{};
std::function<void()> textureCallback;
unsigned textureCalls{},gravityCalls{};
void Texture(){++textureCalls;if(textureCallback)textureCallback();}
void PreventBunny(){}
int StepType(char){return 0;}
void StepSound(int,float){}
real_t JumpHeight(bool){return 270;}
void FixGravity(){++gravityCalls;}
#define PM_CatagorizeTextureType Texture
#define PM_PreventMegaBunnyJumping PreventBunny
#define PM_MapTextureTypeStepType StepType
#define PM_PlayStepSound StepSound
#define PM_JumpHeight JumpHeight
#define PM_FixupGravityVelocity FixGravity
#include "stamina_pm_jump.inc"
#undef PM_CatagorizeTextureType
#undef PM_PreventMegaBunnyJumping
#undef PM_MapTextureTypeStepType
#undef PM_PlayStepSound
#undef PM_JumpHeight
#undef PM_FixupGravityVelocity
}
namespace csol::client
{
unsigned clientMoves{},clipChecks{};
bool clipAllowed{true};
bool InjectPlayerClips(playermove_t&){++clipChecks;return clipAllowed;}
struct Downstream
{
    void (*HUD_PlayerMove)(playermove_t*,int)=[](playermove_t* move,int server)
    {
        sdk_test::Require(server==0,"actual plugin forwards native client prediction");
        ++clientMoves;jump_sdk::pmove=move;jump_sdk::ScenarioStaminaNativeJump();
    };
} downstream;
#include "stamina_client_move.inc"
}
namespace jump_sdk
{
void Snapshot(Case& c)
{
    g_engfuncs.pfnGetPhysicsInfoString=[](const edict_t*)->const char*{return "\\ordinary\\retained";};
    clientdata_t snapshot{};
    c.f.engine.api.pfnUpdateClientData(c.player.edict(),0,&snapshot);
    const std::string_view info(snapshot.physinfo);
    Expect(info.starts_with("\\ordinary\\retained"),"actual outgoing clientdata retains native physics info");
    Expect(info.find("\\cso_jdeny")==info.npos,"server never publishes a jump veto");
    const auto buffer=std::make_unique<playermove_t>();auto& prediction=*buffer;
    prediction.server=0;prediction.movetype=MOVETYPE_WALK;
    prediction.onground=0;prediction.cmd.buttons=IN_JUMP;prediction.maxspeed=250;
    std::strcpy(prediction.physinfo,snapshot.physinfo);
    prediction.PM_Info_ValueForKey=[](const char* text,const char* key)->const char*
    {
        if(std::strcmp(key,"cso_jdeny")==0) return "1"; // Even a stale denial must be inert.
        return "";
    };
    csol::client::PlayerMove(&prediction,0);
    Expect(csol::client::clientMoves==1&&csol::client::clipChecks==1,
        "verbatim actual plugin PlayerMove delegates exactly once after player clips");
    Expect(prediction.onground==-1 && prediction.velocity[2]>0,"actual client prediction accepts free jump");
    const auto saved=std::make_unique<playermove_t>(prediction);
    csol::client::clipAllowed=false;csol::client::PlayerMove(&prediction,0);
    Expect(csol::client::clientMoves==1&&std::memcmp(&prediction,saved.get(),sizeof(prediction))==0,
        "failed native clip preparation cannot partially modify prediction");
}
void Run(std::string_view group)
{
    Settings(group=="noon");Case c(MusicResources);
    // The focused world fixture initializes CSOL services rather than the
    // entire GameDLLInit cvar list. Bind this actual native cvar explicitly.
    Engine::RegisterCvar(&freezetime_jump);
    if(group=="noon"){NativeActor(c);Restart(c);}
    auto* rules=static_cast<CHalfLifeMultiplay*>(g_pGameRules);rules->m_bFreezePeriod=FALSE;
    pmoveplayer=c.player.CSPlayer();
    const auto buffer=std::make_unique<playermove_t>();auto& move=*buffer;
    move.server=1;move.player_index=c.player.entindex()-1;move.onground=0;
    move.movetype=MOVETYPE_WALK;move.cmd.buttons=IN_JUMP;move.maxspeed=250;move.clientmaxspeed=250;
    move.PM_Info_ValueForKey=[](const char*,const char*)->const char*{return "0";};pmove=&move;
    // Native swimming returns through its original random/sound callbacks.
    // These engine boundaries are observations, not a stamina success path.
    move.RandomLong=[](int32 low,int32)->int32{return low;};
    move.PM_PlaySound=[](int,const char*,float,float,int,int){};
    csol::scenario::ConfigError error;
    Require(CSOL_TickActionStamina(c.f.runtime,c.player,100,error),"actual initialized stamina before command");
    if(group=="new-life")
    {
        const auto previous=CSOL_StaminaKillOwner(c.player);
        CSOL_ScenarioPlayerSpawnStarted(c.player);
        ++c.player.m_iNumSpawns;
        Require(CSOL_TickActionStamina(c.f.runtime,c.player,100,error),"new stamina life");
        Require(CSOL_TryDebitKickStamina(c.f.runtime,c.player,1)==CSOLKickStaminaDebit::Applied,"new kick");
        CSOL_RewardStaminaKill(c.player,previous);
        Expect(previous && CSOL_StaminaKillOwner(c.player)!=previous &&
            CSOL_ActionStaminaView(c.f.runtime,c.player)->amount==90,"delayed death cannot credit new life");
        return;
    }
    if(group=="low"||group=="zero"||group=="snapshot-low"||group=="snapshot-zero")
        for(std::uint64_t token=1;token<=((group=="zero"||group=="snapshot-zero")?10:9);++token)
            Require(CSOL_TryDebitKickStamina(c.f.runtime,c.player,token)==CSOLKickStaminaDebit::Applied,"actual prior kicks leave10 stamina");
    if(group.starts_with("snapshot-"))
    {Snapshot(c);return;}
    const float before=CSOL_ActionStaminaView(c.f.runtime,c.player)->amount;
    if(group=="client")move.server=0;
    if(group=="fly")move.movetype=MOVETYPE_FLY;
    if(group=="air")move.onground=-1;
    if(group=="held")move.oldbuttons=IN_JUMP;
    if(group=="water")move.waterlevel=2;
    if(group=="waterjump")move.waterjumptime=100;
    if(group=="dead")move.dead=1;
    if(group=="duck"){move.bInDuck=1;move.flags|=FL_DUCKING;}
    if(group=="prevent")move.iuser3|=PLAYER_PREVENT_JUMP;
    if(group=="freeze")
    {
        c.f.engine.Set("mp_freezetime_jump","0");rules->m_bFreezePeriod=TRUE;
        Require(freezetime_jump.value==0&&g_pGameRules->IsFreezePeriod(),"actual native freeze controls are active");
    }
    if(group=="retire")textureCallback=[&]{CSOL_RetireActionStamina(c.player);};
    if(group=="map-cancel")textureCallback=[&]{c.f.runtime->RequestClose();};
    if(group=="callback-debit")textureCallback=[&]
    {
        for(std::uint64_t token=1;token<=9;++token)
            Require(CSOL_TryDebitKickStamina(c.f.runtime,c.player,token)==CSOLKickStaminaDebit::Applied,"engine observer debits actual current owner");
    };
    ScenarioStaminaNativeJump();
    if(group=="retire"||group=="map-cancel")
    {Expect(!CSOL_ActionStaminaView(c.f.runtime,c.player),"old jump cannot debit a retired map/life");return;}
    const auto after=CSOL_ActionStaminaView(c.f.runtime,c.player);Require(bool(after),"actual stamina owner remains");
    const bool accepted=group=="normal"||group=="noon"||group=="duplicate"||group=="exact"||group=="fly"||
        group=="low"||group=="zero"||group=="callback-debit"||group=="client";
    Expect(after->amount==before-(group=="callback-debit"?90:0),"native jump never spends stamina");
    if(!accepted && group!="water")Expect(move.onground!=-1 || group=="air","native movement gates remain");
    if(accepted)
    {
        Expect(move.onground==-1&&move.velocity[2]>0&&(move.oldbuttons&IN_JUMP),"actual native gates accepted and ran jump epilogue");
        ScenarioStaminaNativeJump();
        Expect(CSOL_ActionStaminaView(c.f.runtime,c.player)->amount==after->amount,"held/air repeat cannot debit another jump");
    }
    if(group=="zero"||group=="low")
    {
        const auto now=CSOL_ActionStaminaView(c.f.runtime,c.player);
        Expect(now->amount==before && now->exhausted==(before==0),"zero and low balances preserved");
    }
}
}
int main(int argc,char** argv)
{
    try{sdk_test::Require(argc==2,"one native jump group");jump_sdk::Run(argv[1]);}
    catch(const std::exception& error){++sdk_test::failures;std::cerr<<"ERROR "<<error.what()<<'\n';}
    std::cout<<"behaviorChecks="<<kick_test::behaviorChecks<<" checks="<<sdk_test::checks<<" failures="<<sdk_test::failures<<'\n';
    return sdk_test::failures?1:0;
}
