// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "scenario_angra_resources.h"
#include "../core/game_rules_gate.h"
#include "../core/scenario_runtime.h"
#include "../core/scenario_player_runtime.h"
#include "../core/scenario_session.h"
#include "../monsters/scenario_monster_factory.h"

#include <memory>

// Enumerate the same 1..maxClients range for the monster and its effects.
// Never apply the tail of a hit to a respawn or a recycled player slot.
template<class Visitor>
bool CSOL_AngraPlayers(const std::shared_ptr<CCSOLScenarioRuntime>& runtime, CBaseEntity* source,
    bool enemies, Visitor&& visit)
{
    if (!runtime || !source || !runtime->players || !runtime->session || runtime->Closing() || !gpGlobals ||
        gpGlobals->maxClients > 32 || !g_engfuncs.pfnPEntityOfEntIndex) return false;
    const auto session = runtime->session;
    const auto players = runtime->players;
    const auto round = session->Map().RoundGeneration();
    const EHANDLE owner(source);
    const int team = source->pev->team;
    CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(session.get()));
    const auto current = [&]()
    {
        return sdk.Current() && !runtime->Closing() && runtime->session == session && runtime->players == players &&
            round == session->Map().RoundGeneration() && owner.Get<CBaseEntity>() == source &&
            !(source->pev->flags & FL_KILLME);
    };
    if (!current()) return false;
    const int limit = gpGlobals->maxClients;
    for (int i = 1; i <= limit; ++i)
    {
        auto* slot = INDEXENT(i);
        if (!current()) return false;
        if (!slot || slot->free || !slot->pvPrivateData) continue;
        const EHANDLE handle(slot);
        auto* player = dynamic_cast<CBasePlayer*>(handle.Get<CBaseEntity>());
        if (!player || player->has_disconnected || (enemies && static_cast<int>(player->m_iTeam) == team) ||
            static_cast<std::uint32_t>(player->pev->flags) == 0x80000000u) continue;
        const auto life = players->MonsterSkillLife(handle);
        const auto same = [&]()
        {
            return current() && life && players->MonsterSkillLife(handle) == life &&
                handle.Get<CBaseEntity>() == player && !player->has_disconnected && !(player->pev->flags & FL_KILLME);
        };
        const bool living = player->IsAlive() != FALSE;
        if (!current()) return false;
        if (living && same() && !visit(*player, same)) return false;
        if (!current()) return false;
    }
    return true;
}

bool CSOL_AngraPoison(const std::shared_ptr<CCSOLScenarioRuntime>&, CBasePlayer&, std::uint8_t,
    std::uint8_t, csol::scenario::ConfigError&);
void CSOL_AngraMist(const CCSOLScenarioSession&, CCSOLScenarioMonster&, const Vector&,
    const Vector&, int type, int repeat);

struct CSOLAngraEffectState;
class CCSOLAngraEffect final : public CBaseAnimating
{
    using Runtime = const std::shared_ptr<CCSOLScenarioRuntime>&;
    using Call = CSOLMonsterSpawnCall;
public:
    void Spawn() override;
    void OnDestroy() override;
    int Classify() override;
    void EXPORT Tick();
    void EXPORT Hit(CBaseEntity*);
    void Retire();
    void Expand(float lowX, float highX, float lowY, float highY);
    static bool Quake(Runtime, Call&, const Vector&);
    static bool Breath(Runtime, Call&, const Vector&, const Vector&, const csol::scenario::BossSkillRow&, bool);
    static bool Cloud(Runtime, Call&, const Vector&, const Vector&, const Vector&, EHANDLE&);
    static bool Rocket(Runtime, Call&, const Vector&, float);
private:
    friend struct CSOLAngraEffectState;
    std::shared_ptr<CSOLAngraEffectState> m_state;
};
