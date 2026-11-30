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

namespace
{
CCSOLScenarioMonster* OrdinaryBlocker(CCSOLMonsterPool& pool, CBaseEntity* entity)
{
    auto* m = dynamic_cast<CCSOLScenarioMonster*>(entity);
    return m && m->Pool() == &pool && m->Slot() < pool.Capacity && pool.Borrowed(*m) &&
        m->Type() && CSOL_AppliesOrdinaryMonsterPhaseRules(*m->Type()) &&
        m->pev->solid == SOLID_SLIDEBOX && m->pev->deadflag == DEAD_NO &&
        !(m->pev->flags & FL_KILLME) ? m : nullptr;
}

struct CrowdMember
{
    EHANDLE handle;
    std::uint64_t lease;
};

// Follow only actual hull contacts in the chosen direction. As a gap opens,
// walk the outside monster first, then sweep its neighbor again. A trigger
// may move, kill or recycle any of them during WALK_MOVE.
bool PushLane(CSOLMonsterSpawnCall& call, CCSOLScenarioMonster& self, const CrowdMember& first,
              const Vector& push, float stride, bool pushChain)
{
    auto& pool = *self.Pool();
    const auto active = [&] { return call.Current() == &self && self.pev->deadflag == DEAD_NO; };
    const auto resolve = [&](const CrowdMember& entry) {
        auto* m = OrdinaryBlocker(pool, entry.handle.Get<CBaseEntity>());
        return m && (m->pev->flags & FL_ONGROUND) && pool.Lease(*m) == entry.lease ? m : nullptr;
    };
    std::array<CrowdMember, CCSOLMonsterPool::Capacity> lane;
    std::uint64_t visited{};
    static_assert(CCSOLMonsterPool::Capacity <= 64);
    lane[0] = first;
    std::size_t count = 1;
    bool moved = false;
    while (count && active())
    {
        const auto& entry = lane[count-1];
        auto* m = resolve(entry);
        if (!m) break;
        visited |= std::uint64_t{1} << m->Slot();
        const Vector start = m->pev->origin, end = start + push * stride;
        TraceResult tr{};
        TRACE_MONSTER_HULL(m->edict(), start, end, dont_ignore_monsters, m->edict(), &tr);
        if (!active() || resolve(entry) != m) break;
        if (tr.fStartSolid || tr.fAllSolid || tr.flFraction < 1.f)
        {
            if (!pushChain || !tr.pHit || count == lane.size()) break;
            auto* next = OrdinaryBlocker(pool, CBaseEntity::Instance(tr.pHit));
            if (!next || (visited & (std::uint64_t{1} << next->Slot())) ||
                DotProduct(next->pev->origin - start, push) <= 0.f) break;
            lane[count++] = {EHANDLE(next), pool.Lease(*next)};
            continue;
        }
        const Vector foot = end + Vector(0,0,m->pev->mins.z);
        UTIL_TraceLine(foot+Vector(0,0,4), foot-Vector(0,0,StepHeight), ignore_monsters, m->edict(), &tr);
        if (!active() || resolve(entry) != m || tr.fStartSolid || tr.fAllSolid ||
            tr.flFraction >= 1 || tr.vecPlaneNormal.z < .7f || (tr.pHit && tr.pHit->v.solid != SOLID_BSP)) break;
        WALK_MOVE(m->edict(), UTIL_VecToYaw(push), stride, WALKMOVE_NORMAL);
        if (!active() || resolve(entry) != m) break;
        if (DotProduct(m->pev->origin - start, push) <= 1.f) break;
        moved = true;
        --count;
    }
    return moved;
}
}

bool Combat::PushAside(CSOLMonsterSpawnCall& call, CBaseEntity* obstacle, const Vector& direction, float now,
                       std::uint64_t* attemptedLease)
{
    if (attemptedLease) *attemptedLease = 0;
    auto* self = call.Current();
    if (!self || self->pev->deadflag != DEAD_NO) return false;
    auto& pool = *self->Pool();
    auto* other = OrdinaryBlocker(pool, obstacle);
    if (!other) return false;
    const bool reptile = self->Slot() == pool.SpecialSlot(CSOLSpecialKind::Scp682);
    const bool body = attemptedLease != nullptr;
    if (now < nextPush_) return !reptile && !body;
    nextPush_ = now + (body || reptile ? .07f : .25f);
    const CrowdMember first{EHANDLE(other), pool.Lease(*other)};
    if (attemptedLease) *attemptedLease = first.lease;
    // A step cannot push an airborne actor. The caller can still confirm that
    // the same ordinary monster physically blocks its own body.
    if (!(other->pev->flags & FL_ONGROUND)) return false;
    Vector side(-direction.y,direction.x,0);
    const float lateral = DotProduct(other->pev->origin-self->pev->origin, side);
    if (lateral < 0) side = -side;
    const float stride = reptile ? 24.f : 18.f;
    const auto tryPush = [&](const Vector& push) {
        return call.Current() == self && self->pev->deadflag == DEAD_NO &&
            PushLane(call, *self, first, push, stride, body || reptile);
    };
    if (tryPush(side)) return true;
    if (!body && !reptile) return tryPush(-side);
    // If the wall blocks the outside, crossing the lane is useful only when
    // this step puts the neighbor farther from its centerline. Otherwise the
    // next think immediately pushes the same monster back. Advance it instead.
    if (std::abs(lateral) < stride * .5f && tryPush(-side)) return true;
    constexpr float diagonal = .70710678f;
    return tryPush((direction + side) * diagonal) || tryPush((direction - side) * diagonal) ||
           tryPush(direction);
}

bool Combat::CrushBodyBlocker(CSOLMonsterSpawnCall& call, edict_t* contact, std::uint64_t lease)
{
    auto* self = call.Current();
    if (!self || self->pev->deadflag != DEAD_NO || !lease || !contact) return false;
    auto& pool = *self->Pool();
    if (self->Slot() != pool.SpecialSlot(CSOLSpecialKind::Scp682) &&
        self->Slot() != pool.SpecialSlot(CSOLSpecialKind::SirenHead)) return false;
    auto* victim = OrdinaryBlocker(pool, CBaseEntity::Instance(contact));
    if (!victim || pool.Lease(*victim) != lease) return false;
    const auto runtime = runtime_.lock();
    if (!Playable(runtime)) return false;
    const auto gameplay = runtime->gameplay;
    const auto* state = gameplay->Factory().State(*victim);
    if (!state || state->goldenType) return false;
    // MP 11380720 passes null inflictor and attacker to the normal death owner.
    // Its skill/event gates are already covered by OrdinaryBlocker.
    return gameplay->Deaths().Requests().Request(*victim, {}) == CSOLDeathRequestResult::Executed;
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
