// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "special_combat.h"
#include "../core/scenario_gameplay.h"
#include "../core/scenario_drops.h"
#include "../core/scenario_runtime.h"
#include "../monsters/scenario_monster_damage.h"
#include <algorithm>
#include <cmath>

namespace csol::special
{
namespace
{
bool RewardRecipient(const CBasePlayer* player)
{
    return player && player->m_iTeam == CT && player->m_iJoiningState == JOINED &&
        !player->has_disconnected && (player->pev->flags & FL_CLIENT) &&
        !(player->pev->flags & (FL_SPECTATOR | FL_PROXY | FL_KILLME | FL_DORMANT | FL_FAKECLIENT));
}
}

bool Survivor(const CBasePlayer* player)
{
    return RewardRecipient(player) && player->pev->deadflag == DEAD_NO && player->pev->health > 0;
}

bool Playable(const std::shared_ptr<CCSOLScenarioRuntime>& runtime)
{
    auto* rules = dynamic_cast<CHalfLifeMultiplay*>(g_pGameRules);
    return runtime && !runtime->Closing() && runtime->session && runtime->gameplay &&
        runtime->gameplay->Active() && runtime->session->Map().State() == CSOLScenarioMapState::RoundActive &&
        rules && rules->IsGameStarted() && !rules->m_bRoundTerminating && !rules->IsFreezePeriod();
}

void AwardKill(CCSOLScenarioRuntime& runtime, CSOLMonsterDeathCall& call)
{
    const auto* victim = call.Current();
    if (!victim || !RewardRecipient(dynamic_cast<CBasePlayer*>(call.Attacker()))) return;
    const auto gameplay = runtime.gameplay;
    const auto drops = runtime.drops;
    csol::scenario::ConfigError error;
    if (!gameplay->Deaths().AwardKillMoney(call, victim->Type()->bonusMoney, error) &&
        call.Current() && !error.message.empty())
        ALERT(at_console, "[Special Infected] Kill money: %s\n", error.message.c_str());
    if (call.Current() && drops && !drops->DropSpecialCoins(call) && call.Current())
        ALERT(at_console, "[Special Infected] Could not create the kill reward box.\n");
}

bool Combat::PushAside(CSOLMonsterSpawnCall& call, CBaseEntity* obstacle, const Vector& direction, float now)
{
    auto* other = dynamic_cast<CCSOLScenarioMonster*>(obstacle);
    auto* self = call.Current();
    if (!self || self->pev->deadflag != DEAD_NO || !other) return false;
    auto* pool = self->Pool();
    if (other->Pool() != pool || other->Slot() >= pool->Capacity ||
        !pool->Borrowed(*other) || !other->Type() || !CSOL_AppliesOrdinaryMonsterPhaseRules(*other->Type()) ||
        other->pev->deadflag != DEAD_NO || !(other->pev->flags & FL_ONGROUND)) return false;
    if (now < nextPush_) return true;
    nextPush_ = now + .25f;
    const EHANDLE neighbor(other);
    const auto lease = pool->Lease(*other);
    Vector side(-direction.y,direction.x,0);
    if (DotProduct(other->pev->origin-self->pev->origin, side) < 0) side = -side;
    const Vector start = other->pev->origin;
    for (int sign : {1,-1})
    {
        const Vector push = side * float(sign);
        const Vector end = start + push * 18.f;
        TraceResult trace{};
        TRACE_MONSTER_HULL(other->edict(), start, end, dont_ignore_monsters, other->edict(), &trace);
        const auto current = [&] { return call.Current() == self && self->pev->deadflag == DEAD_NO &&
            neighbor.Get<CBaseEntity>() == other && pool->Lease(*other) == lease && pool->Borrowed(*other) &&
            other->pev->deadflag == DEAD_NO; };
        if (!current()) return false;
        if (trace.fStartSolid || trace.fAllSolid || trace.flFraction < 1) continue;
        const Vector foot = end + Vector(0,0,other->pev->mins.z);
        UTIL_TraceLine(foot+Vector(0,0,4),foot-Vector(0,0,StepHeight),ignore_monsters,
                       other->edict(),&trace);
        if (!current()) return false;
        if (trace.fStartSolid || trace.fAllSolid || trace.flFraction >= 1 || trace.vecPlaneNormal.z < .7f) continue;
        WALK_MOVE(other->edict(), UTIL_VecToYaw(push), 18, WALKMOVE_NORMAL);
        if (!current() || (other->pev->origin-start).Length2D() > 1.f) return true;
    }
    return false;
}

BOOL Combat::TakeDamage(CCSOLScenarioMonster& monster, entvars_t* source, entvars_t* actor,
    float amount, int bits)
{
    const auto runtime = runtime_.lock();
    if (!Playable(runtime) || lethalCommitted_ || monster.pev->deadflag != DEAD_NO || !std::isfinite(amount) || amount <= 0 ||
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
    const bool lethal = monster.pev->health <= 0;
    lethalCommitted_ = lethal;
    CSOL_CommitMonsterActionHealth(hit);
    CSOL_FinishMonsterActionDamage(hit, lethal);
    if (!spawn.Current() || monster.pev->deadflag != DEAD_NO) return TRUE;
    if (player && hit.Player() == player && Survivor(player))
    {
        const auto registry = runtime->session->Players();
        const int experience = int(std::min(dealt * .2f, 1500.f));
        if (experience && registry && !registry->AddExperience(attacker, experience) && spawn.Current())
            ALERT(at_console, "[Special Infected] Hit experience could not be credited.\n");
    }
    if (!spawn.Current() || monster.pev->deadflag != DEAD_NO) return TRUE;
    if (lethal) { Die(monster, runtime, death); return TRUE; }
    Injured(monster, hit.Current() ? hit.Player() : nullptr, now, dealt);
    return TRUE;
}

void Combat::Killed(CCSOLScenarioMonster& monster, entvars_t* actor, int)
{
    const auto runtime = runtime_.lock();
    if (!Playable(runtime) || lethalCommitted_ || monster.pev->deadflag != DEAD_NO) return;
    lethalCommitted_ = true;
    CSOLMonsterDeathArguments death{};
    if (actor) death.attacker = CBaseEntity::Instance(actor);
    Die(monster, runtime, death);
}

}
