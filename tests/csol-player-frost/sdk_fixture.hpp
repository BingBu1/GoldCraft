// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "precompiled.h"
#include "../../native/csol/server/scenario/core/scenario_player_runtime.h"
#include "../../native/csol/server/scenario/monsters/scenario_monster_skills.h"
#include <bit>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>

// Actual SDK objects/RTTI/handles/fields, actual production runtime layout.
// Registry admission, native ResetMaxSpeed and message transport are explicit
// controlled edges. The executable does not install full Rules or a server.
namespace frost_test
{
using csol::scenario::ConfigError;
inline int checks{},failures{},published{};
inline std::function<void(CBasePlayer&)> reset;
inline std::function<void()> publishing;
inline bool runtimeCurrent=true;
inline std::uint64_t nextGeneration{};
inline void Check(bool ok,const char* reason)
{ ++checks;if(!ok){++failures;std::cerr<<"FAIL "<<reason<<'\n';} }
inline void Require(bool ok,const char* reason)
{ Check(ok,reason);if(!ok)throw std::runtime_error(reason); }
struct Player final:CBasePlayer
{
    void ResetMaxSpeed() override
    { Require(bool(reset),"controlled native reset edge installed");auto callback=reset;callback(*this); }
};
struct Fixture
{
    inline static Fixture* current{};
    globalvars_t globals{};
    std::unique_ptr<edict_t> ed=std::make_unique<edict_t>();
    Player* player{};
    std::shared_ptr<CCSOLScenarioPlayerRuntime> runtime;
    float weaponSpeed=250,ordinaryGravity=1;
    int resets{},depth{};
    bool guardValid=true;
    std::function<void()> afterReset;
    Fixture()
    {
        Require(!current,"one SDK fixture owns engine services");current=this;runtimeCurrent=true;publishing={};
        gpGlobals=&globals;globals.time=10;globals.maxClients=32;g_engfuncs={};
        ed->serialnumber=1;ed->v.pContainingEntity=ed.get();
        g_engfuncs.pfnPvAllocEntPrivateData=[](edict_t* slot,int32 size)->void*
        { return slot->pvPrivateData=std::calloc(1,static_cast<std::size_t>(size)); };
        g_engfuncs.pfnIndexOfEdict=[](const edict_t* slot){return slot==current->ed.get()?1:0;};
        player=new(&ed->v) Player;player->pev=&ed->v;player->m_pEntity=nullptr;
        player->pev->health=100;player->pev->deadflag=DEAD_NO;player->pev->gravity=1;
        player->pev->flags=FL_CLIENT;player->m_iTeam=CT;player->m_iJoiningState=JOINED;
        player->has_disconnected=false;
        // Only presence is consumed by motion. No weapon member/function is
        // accessed: a full inventory/weapon provider is outside this suite.
        player->m_pActiveItem=reinterpret_cast<CBasePlayerItem*>(std::uintptr_t(1));
        runtime=std::make_shared<CCSOLScenarioPlayerRuntime>(nullptr);
        Require(runtime->Activate()&&runtime->SetProfile(*player,{}),"controlled registry admits real SDK player");
        reset=[this](CBasePlayer& target)
        {
            Require(++depth<8,"movement reset does not recurse without bound");++resets;
            bool active=false;ConfigError error;
            Require(runtime->ApplyMonsterStatusMovement(target,weaponSpeed,globals.time,active,error),
                "actual motion consumer runs at controlled reset edge");
            if(!active){target.pev->maxspeed=weaponSpeed;target.pev->gravity=ordinaryGravity;}
            auto callback=afterReset;if(callback)callback();--depth;
        };
        player->ResetMaxSpeed();
    }
    ~Fixture()
    {
        afterReset={};reset={};publishing={};runtime.reset();
        player->m_pActiveItem=nullptr;player->~Player();std::free(ed->pvPrivateData);
        ed->pvPrivateData=nullptr;gpGlobals=nullptr;g_engfuncs={};current=nullptr;runtimeCurrent=true;
    }
    EHANDLE Handle() const{return EHANDLE(player);}
    std::shared_ptr<const CSOLScenarioPlayerRuntimeState> State() const
    { auto value=runtime->Find(Handle());Require(bool(value),"current production state resolves");return value; }
    bool Frost(float duration,float speed,bool& changed,ConfigError& error)
    {return runtime->TryMonsterFrost(Handle(),duration,speed,changed,error);}
    void Frost(float duration,float speed)
    {bool changed{};ConfigError error;Require(Frost(duration,speed,changed,error),"frost service succeeds");}
    CSOLMonsterSkillGuard Guard() const
    {return {[](const void* p){return static_cast<const Fixture*>(p)->guardValid;},this};}
    bool Trap(float duration,bool& caught,ConfigError& error,std::function<bool()> prepare=[]{return true;})
    {return runtime->TryMonsterTrap(Handle(),duration,Guard(),prepare,caught,error);}
    void Trap(float duration)
    {bool caught{};ConfigError error;Require(Trap(duration,caught,error)&&caught,"trap service consumes target");}
    std::uint64_t Buff(CSOLScenarioStatBuff buff)
    {auto token=runtime->InstallStatBuff(Handle(),std::move(buff));Require(token!=0,"actual stat-buff install succeeds");return token;}
    void NewLife()
    {Require(runtime->ResetMonsterSkillState(Handle()),"actual life reset succeeds");}
};
}
