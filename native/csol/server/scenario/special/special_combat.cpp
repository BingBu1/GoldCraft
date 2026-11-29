// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "special_combat.h"
#include "../core/scenario_gameplay.h"
#include "../core/scenario_runtime.h"
#include "../monsters/scenario_monster_damage.h"
#include <algorithm>
#include <cmath>

namespace csol::special
{
bool Survivor(const CBasePlayer* player)
{
    return player && player->m_iTeam == CT && player->m_iJoiningState == JOINED &&
        !player->has_disconnected && player->pev->deadflag == DEAD_NO && player->pev->health > 0 &&
        !(player->pev->flags & (FL_SPECTATOR | FL_PROXY | FL_KILLME | FL_DORMANT | FL_FAKECLIENT));
}

bool Playable(const std::shared_ptr<CCSOLScenarioRuntime>& runtime)
{
    auto* rules = dynamic_cast<CHalfLifeMultiplay*>(g_pGameRules);
    return runtime && !runtime->Closing() && runtime->session && runtime->gameplay &&
        runtime->gameplay->Active() && runtime->session->Map().State() == CSOLScenarioMapState::RoundActive &&
        rules && rules->IsGameStarted() && !rules->m_bRoundTerminating && !rules->IsFreezePeriod();
}

BOOL Combat::TakeDamage(CCSOLScenarioMonster& monster, entvars_t* source, entvars_t* actor,
    float amount, int bits)
{
    const auto runtime = runtime_.lock();
    if (!Playable(runtime) || monster.pev->deadflag != DEAD_NO || !std::isfinite(amount) || amount <= 0 ||
        !runtime->monsterDamageServices || runtime->monsterDamageServices->DamageSuppressed()) return FALSE;
    const auto gameplay = runtime->gameplay;
    CSOLMonsterSpawnCall spawn(runtime->session->Map(), *monster.Pool(), gameplay->Deaths().Requests(), monster, this);
    if (!spawn.Current()) return FALSE;
    const EHANDLE inflictor(source ? CBaseEntity::Instance(source) : nullptr);
    if (!spawn.Current()) return FALSE;
    const EHANDLE attacker(actor ? CBaseEntity::Instance(actor) : nullptr);
    if (!spawn.Current() || monster.pev->deadflag != DEAD_NO) return FALSE;
    const bool active = true;
    CSOLMonsterDamageCall hit(spawn, inflictor, attacker, amount, bits, {}, active,
        [](const void* p) { return static_cast<const CSOLMonsterSpawnCall*>(p)->Current() != nullptr; }, &spawn);
    CSOL_CaptureMonsterActionDamage(hit);
    if (!hit.Current()) return FALSE;
    auto* player = hit.Player();
    if (player && (player->has_disconnected || player->m_iTeam != CT)) return FALSE;
    if (actor && !player && !FNullEnt(ENT(actor))) return FALSE;
    if (!hit.Current()) return FALSE;
    const float now = gpGlobals->time;
    BeforeHit(monster, now);
    const float dealt = std::min(amount, monster.pev->health);
    monster.pev->health -= dealt;
    CSOLMonsterDeathArguments death{};
    death.attacker = player;
    death.inflictor = inflictor;
    death.action = hit.ActionCredit();
    CSOL_CommitMonsterActionHealth(hit);
    const bool lethal = monster.pev->health <= 0;
    CSOL_FinishMonsterActionDamage(hit, lethal);
    if (!spawn.Current() || monster.pev->deadflag != DEAD_NO) return TRUE;
    if (lethal) { Die(monster, runtime, death); return TRUE; }
    Injured(monster, hit.Current() ? hit.Player() : nullptr, now, dealt);
    return TRUE;
}

void Combat::Killed(CCSOLScenarioMonster& monster, entvars_t* actor, int)
{
    const auto runtime = runtime_.lock();
    if (!Playable(runtime) || monster.pev->deadflag != DEAD_NO) return;
    CSOLMonsterDeathArguments death{};
    if (actor) death.attacker = CBaseEntity::Instance(actor);
    Die(monster, runtime, death);
}

}
