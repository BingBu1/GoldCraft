// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "../../ammo_enchant_combat.h"
#include "special_combat.h"
#include "../../custom/weapon_mastery.h"
#include "../core/scenario_gameplay.h"
#include "../core/scenario_drops.h"
#include "../core/scenario_breakable.h"
#include "../core/scenario_entity_lookup.h"
#include "../core/scenario_nav_world.h"
#include "../core/scenario_runtime.h"
#include "../monsters/scenario_monster_damage.h"
#include "../core/scenario_player_upgrades.h"
#include "../../../scenario/core/classic_damage.hpp"
#include <algorithm>
#include <bitset>
#include <cmath>

namespace csol::special
{
bool JoinedHuman(const CBasePlayer* player)
{
    return player && player->m_iTeam == CT && player->m_iJoiningState == JOINED &&
        !player->has_disconnected && (player->pev->flags & FL_CLIENT) &&
        !(player->pev->flags & (FL_SPECTATOR | FL_PROXY | FL_KILLME | FL_DORMANT | FL_FAKECLIENT));
}

bool Survivor(const CBasePlayer* player)
{
    return JoinedHuman(player) && player->pev->deadflag == DEAD_NO && player->pev->health > 0;
}

bool Playable(const std::shared_ptr<CCSOLScenarioRuntime>& runtime)
{
    auto* rules = dynamic_cast<CHalfLifeMultiplay*>(g_pGameRules);
    return runtime && !runtime->Closing() && runtime->session && runtime->gameplay &&
        runtime->gameplay->Active() && runtime->session->Map().State() == CSOLScenarioMapState::RoundActive &&
        rules && rules->IsGameStarted() && !rules->m_bRoundTerminating && !rules->IsFreezePeriod();
}

static void AwardPlayerKill(CCSOLScenarioRuntime& runtime, CSOLMonsterDeathCall& call)
{
    const auto* victim = call.Current();
    if (!victim || !JoinedHuman(dynamic_cast<CBasePlayer*>(call.Attacker()))) return;
    call.RewardStamina();
    if (!call.Current()) return;
    const auto gameplay = runtime.gameplay;
    const auto drops = runtime.drops;
    csol::scenario::ConfigError error;
    if (!gameplay->Deaths().AwardKillMoney(call, victim->Type()->bonusMoney, error) &&
        call.Current() && !error.message.empty())
        ALERT(at_console, "[Special Infected] Kill money: %s\n", error.message.c_str());
    if (call.Current() && drops && !drops->DropSpecialCoins(call) && call.Current())
        ALERT(at_console, "[Special Infected] Could not create the kill reward box.\n");

    const auto credit = call.MasteryCredit();
    if (!credit || !call.Current()) return;
    auto* player = dynamic_cast<CBasePlayer*>(call.Attacker());
    if (!JoinedHuman(player)) return;
    const auto current = CSOL_MasteryPlayerCredit(runtime, *player, credit.weapon);
    if (current.registration != credit.registration || current.playerSlot != credit.playerSlot) return;
    if (auto* mastery = runtime.session->Mastery())
        if (const unsigned tier = mastery->RecordKill(credit)) CSOL_ShowMasteryPromotion(*player, tier);
}


void AwardKill(CCSOLScenarioRuntime& runtime, CSOLMonsterDeathCall& call)
{
    AwardPlayerKill(runtime, call);
    if (!scenario::enchant::Enabled() || !call.Current()) return;
    // Cores belong to the team, including on an unattributed monster death.
    const auto drops = runtime.drops;
    if (call.CombatDeath() && drops && !drops->DropEnchantCore(call) && call.Current())
        ALERT(at_console, "[Enchant] Special infected core placement failed.\n");
    if (!call.Current()) return;
    if (call.CombatDeath())
        scenario::enchant::fx::Killed(*call.Current(), dynamic_cast<CBasePlayer*>(call.Attacker()));
    if (auto* victim = call.Current()) scenario::enchant::fx::Retire(*victim);
}

void Combat::RecordDamage(CBasePlayer& player, int slot, float now, float dealt)
{
    if (slot < 1 || slot > int(threats_.size())) return;
    auto& record = threats_[slot-1];
    if (record.player.Get() != player.edict() || record.life != player.m_iNumSpawns)
    {
        record = {};
        record.player = &player;
        record.life = player.m_iNumSpawns;
    }
    const int second = int(now);
    auto& bucket = record.hits[unsigned(second) % record.hits.size()];
    if (bucket.second != second) bucket = {second, 0};
    bucket.dealt += dealt;
}

float Combat::RecentDamage(const CBasePlayer& player, int slot, float now) const
{
    const auto& record = threats_[slot-1];
    if (record.player.Get<CBasePlayer>() != &player || record.life != player.m_iNumSpawns) return 0;
    float damage = 0;
    for (const auto& bucket : record.hits)
        if (bucket.second >= 0 && now - bucket.second < float(record.hits.size())) damage += bucket.dealt;
    return damage;
}

CBasePlayer* Combat::SelectTarget(CSOLMonsterSpawnCall& call, const CCSOLScenarioNavWorld& world,
    std::span<const CSOLNavBlockedEdge> blocked, float now)
{
    auto* self = call.Current();
    if (!self || self->pev->deadflag != DEAD_NO) return nullptr;
    const auto access = self->Pool()->EntityAccess();
    const auto generation = world.Generation();
    const auto current = [&] { return call.Current() == self && self->pev->deadflag == DEAD_NO &&
                                     world.Generation() == generation; };
    struct Candidate
    {
        EHANDLE handle;
        int life{}, slot{};
        int groundRank{-1}, rank{-1};
        float cost{};
    };
    std::array<Candidate, 32> players;
    int count = 0;
    for (int slot = 1; slot <= gpGlobals->maxClients && slot <= int(players.size()); ++slot)
    {
        auto* player = dynamic_cast<CBasePlayer*>(CSOL_ScenarioPlayerEntity(slot, access));
        if (!current()) return nullptr;
        if (Survivor(player)) players[count++] = {player, player->m_iNumSpawns, slot};
    }
    const auto alive = [](const Candidate& candidate) -> CBasePlayer*
    {
        auto* player = candidate.handle.Get<CBasePlayer>();
        return Survivor(player) && player->m_iNumSpawns == candidate.life ? player : nullptr;
    };
    if (!count) return nullptr;
    if (count == 1) return alive(players[0]);

    const auto sameEdge = [](const CSOLNavBlockedEdge& a, const CSOLNavBlockedEdge& b)
    { return a.from == b.from && a.to == b.to; };
    if (generation != navGeneration_ || blocked.size() != previousCount_ ||
        !std::equal(blocked.begin(), blocked.end(), previousEdges_.begin(), sameEdge))
    {
        links_ = {};
        navGeneration_ = generation;
        previousCount_ = blocked.size();
        std::copy(blocked.begin(), blocked.end(), previousEdges_.begin());
    }
    const Vector feet = self->pev->origin;
    const Vector eye = feet + self->pev->view_ofs;
    auto* from = world.AreaAt(feet + Vector(0,0,4), StepHeight + 4);
    const float substantial = std::max(1.f, self->pev->max_health * .10f);
    int remainingSearches = 2;
    // Rotate the first candidate so a full server shares the cold search budget.
    const int first = int(firstSlot_ % count);
    firstSlot_ = (first + remainingSearches) % count;
    for (int n = 0; n < count; ++n)
    {
        const int index = (first + n) % count;
        auto& candidate = players[index];
        auto* player = alive(candidate);
        if (!player) continue;
        const Vector goal = player->pev->origin + Vector(0,0,player->pev->mins.z);
        auto* to = world.AreaAt(goal + Vector(0,0,4), StepHeight + 4);
        int& reachable = candidate.groundRank;
        reachable = 0;
        if (from && to)
        {
            if (from == to) reachable = 2;
            else
            {
                const auto matches = [&](const GroundLink& link)
                { return link.valid && link.from == from->GetID() && link.to == to->GetID(); };
                auto found = std::find_if(links_.begin(), links_.end(), matches);
                if (found != links_.end()) reachable = found->reached ? 2 : 0;
                else if (remainingSearches)
                {
                    --remainingSearches;
                    const bool reached = world.CanWalkTo(from, to, goal, blocked);
                    links_[nextLink_] = {from->GetID(), to->GetID(), true, reached};
                    nextLink_ = (nextLink_ + 1) % links_.size();
                    reachable = reached ? 2 : 0;
                }
                else reachable = 1; // Pending until this pair's next turn.
            }
        }
    }

    // Only trace a lower ground rank if no living player at a higher rank survives
    // the engine callbacks. Scores stay local to this decision, including door state.
    auto candidates = std::span(players).first(count);
    for (int rank = 2; rank >= 0; --rank)
    {
        for (auto& candidate : candidates)
        {
            if (candidate.groundRank != rank) continue;
            auto* player = alive(candidate);
            if (!player) continue;
            const Vector center = player->Center();
            TraceResult sight{};
            UTIL_TraceLine(eye, center, ignore_monsters, dont_ignore_glass, self->edict(), &sight);
            if (!current()) return nullptr;
            if (!(player = alive(candidate))) continue;
            const bool visible = !sight.fStartSolid && !sight.fAllSolid &&
                (sight.flFraction >= 1 || sight.pHit == player->edict());
            candidate.rank = rank;
            // NAV connections do not include a door's current position. Defer
            // this reachable target behind a door until visible peers are ranked.
            if (rank == 2 && !visible && sight.pHit && !sight.pHit->free &&
                sight.pHit->v.solid == SOLID_BSP && (FClassnameIs(&sight.pHit->v, "func_door") ||
                    FClassnameIs(&sight.pHit->v, "func_door_rotating")))
                candidate.rank = 1;
            const float pressure = std::min(1.f, RecentDamage(*player, candidate.slot, now) / substantial);
            candidate.cost = (center-eye).LengthSquared() * (1.f - .80f * pressure);
            if (visible) candidate.cost *= .65f;
            if (target_.Get() == player->edict() && targetLife_ == candidate.life) candidate.cost *= .70f;
        }

        CBasePlayer* best = nullptr;
        float bestCost = std::numeric_limits<float>::max();
        // Collection order gives the lower slot priority when costs are equal.
        for (const auto& candidate : candidates)
        {
            if (candidate.rank != rank || (best && candidate.cost >= bestCost)) continue;
            if (auto* player = alive(candidate))
            {
                best = player;
                bestCost = candidate.cost;
            }
        }
        if (best) return best;
    }
    return nullptr;
}

bool Combat::RecoverPursuit(CSOLMonsterSpawnCall& call, const CCSOLScenarioNavWorld& world,
    std::span<const CSOLNavBlockedEdge> blocked, CBasePlayer& target, float now, float stride,
    float radius, float top, bool& relocated)
{
    relocated = false;
    auto* self = call.Current();
    if (!self || stride <= 0) return false;
    const Vector feet = self->pev->origin;
    const auto action = recovery_.Next(feet, now);
    using Action = PursuitRecovery::Action;
    if (action == Action::Chase) return false;
    if (action == Action::Relocate)
    {
        relocated = Relocate(call, world, blocked, target, radius, top);
        return relocated;
    }
    const auto current = [&] { return call.Current() == self && self->pev->deadflag == DEAD_NO &&
        target_.Get<CBasePlayer>() == &target && Survivor(&target) && target.m_iNumSpawns == targetLife_; };
    const Vector towards = (action == Action::Backtrack ? recovery_.Anchor() : target.pev->origin) - feet;
    const float length = towards.Length2D();
    if (length < 1 || !current()) return false;
    const Vector forward(towards.x / length, towards.y / length, 0);
    if (action == Action::Backtrack)
        return RecoveryWalk(call, forward, std::min(stride, length)) > .25f;
    const Vector side(-forward.y, forward.x, 0);
    if (RecoveryWalk(call, side, stride) > .25f) return true;
    return current() && RecoveryWalk(call, -side, stride) > .25f;
}

bool Combat::Relocate(CSOLMonsterSpawnCall& call, const CCSOLScenarioNavWorld& world,
    std::span<const CSOLNavBlockedEdge> blocked, CBasePlayer& target, float radius, float top)
{
    auto* self = call.Current();
    if (!self) return false;
    const auto generation = world.Generation();
    const auto access = self->Pool()->EntityAccess();
    const Vector feet = self->pev->origin;
    const auto current = [&] { return call.Current() == self && self->pev->deadflag == DEAD_NO &&
        world.Generation() == generation && self->pev->origin == feet && target_.Get<CBasePlayer>() == &target &&
        Survivor(&target) && target.m_iNumSpawns == targetLife_; };
    auto* here = world.AreaAt(feet + Vector(0,0,4), StepHeight + 4);
    const Vector goal = target.pev->origin + Vector(0,0,target.pev->mins.z);
    auto* there = world.AreaAt(goal + Vector(0,0,4), StepHeight + 4);
    if (!here || !there || !current()) return false;

    // A nearby living player must never see the actor disappear or appear. Use
    // unobstructed sight in every direction, sampling the full model silhouette.
    const auto hidden = [&](const Vector& at) {
        for (int slot = 1; slot <= gpGlobals->maxClients && slot <= 32; ++slot)
        {
            auto* viewer = dynamic_cast<CBasePlayer*>(CSOL_ScenarioPlayerEntity(slot, access));
            if (!current()) return false;
            if (!Survivor(viewer)) continue;
            const Vector eye = viewer->pev->origin + viewer->pev->view_ofs;
            if ((at - viewer->pev->origin).Length2D() <= radius + 96.f) return false;
            const Vector offset = at - eye;
            const float length = offset.Length2D();
            if (length < 1) return false;
            const Vector flank(-offset.y * radius / length, offset.x * radius / length, 0);
            for (float height : {4.f, top * .5f, top})
                for (float side : {-1.f, 0.f, 1.f})
                {
                    TraceResult ray{};
                    UTIL_TraceLine(eye, at + Vector(0,0,height) + flank * side, ignore_monsters,
                                   ignore_glass, self->edict(), &ray);
                    if (!current() || ray.fStartSolid || ray.fAllSolid || ray.flFraction >= 1.f)
                        return false;
                }
        }
        return true;
    };
    if (!hidden(feet)) return false;
    const Vector heading = goal - feet;
    const float length = heading.Length2D();
    if (length < 1) return false;
    const Vector ahead(heading.x / length, heading.y / length, 0), side(-ahead.y, ahead.x, 0);
    const std::array offsets{recovery_.Anchor() - feet, side * 96.f, -side * 96.f, -ahead * 96.f};
    for (const auto& offset : offsets)
    {
        if (!current()) return false;
        const float distance = offset.Length2D();
        if (distance < 32 || distance > 128) continue;
        const int steps = static_cast<int>(std::ceil(distance / StepHeight));
        Vector at = feet;
        bool clear = true;
        // Sweep and support every step from the old side of any doors. A NAV
        // edge alone cannot prove that a map barrier has opened.
        for (int i = 1; i <= steps; ++i)
        {
            Vector next = feet + offset * (float(i) / steps);
            next.z = at.z;
            if (!RecoverySiteFits(call, at, next)) { clear = false; break; }
            if (!current()) return false;
            at = next;
        }
        if (!current()) return false;
        if (!clear) continue;
        auto* area = world.AreaAt(at + Vector(0,0,4), StepHeight + 4);
        if (!area || !world.CanWalkTo(area, there, goal, blocked) || !hidden(at)) continue;
        if (!current()) return false;
        UTIL_SetOrigin(self->pev, at);
        if (call.Current() != self || self->pev->deadflag != DEAD_NO || self->pev->origin != at) return false;
        recovery_.Placed(at);
        return true;
    }
    return false;
}

namespace
{
CBaseEntity* Ahead(CSOLMonsterSpawnCall& call, const Vector& direction, float reach)
{
    auto* self = call.Current();
    if (!self) return nullptr;
    const Vector start = self->pev->origin + Vector(0,0,23);
    TraceResult trace{};
    UTIL_TraceLine(start, start + direction * reach, dont_ignore_monsters, dont_ignore_glass,
                   self->edict(), &trace);
    if (!call.Current() || self->pev->deadflag != DEAD_NO || !trace.pHit || trace.pHit->free ||
        trace.fStartSolid || trace.fAllSolid || trace.flFraction >= 1) return nullptr;
    return CBaseEntity::Instance(trace.pHit);
}

bool MonsterWall(CBaseEntity* obstacle)
{
    auto* wall = dynamic_cast<CCSOLScenarioBreakable*>(obstacle);
    return wall && FClassnameIs(wall->pev, "zbsbreak") && wall->AllowsMonsterWallUpgrade() &&
        wall->pev->solid == SOLID_BSP && wall->pev->takedamage != DAMAGE_NO &&
        wall->pev->health > 0 && !(wall->pev->flags & FL_KILLME);
}
}

Combat::Obstacle Combat::Encounter(CSOLMonsterSpawnCall& call, const Vector& direction, float reach, float now)
{
    auto* obstacle = Ahead(call, direction, reach);
    auto* self = call.Current();
    if (!self || self->pev->deadflag != DEAD_NO || !obstacle) return Obstacle::Solid;
    if (MonsterWall(obstacle))
    {
        if (wall_.Get<CBaseEntity>() == obstacle && now < retryWall_) return Obstacle::Solid;
        wall_ = obstacle;
        swingDirection_ = direction;
        swingReach_ = reach;
        wallSwing_ = true;
        return Obstacle::Wall;
    }
    return PushAside(call, obstacle, direction, now) ? Obstacle::Crowd : Obstacle::Solid;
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
    std::bitset<CCSOLMonsterPool::Capacity> visited;
    lane[0] = first;
    std::size_t count = 1;
    bool moved = false;
    while (count && active())
    {
        const auto& entry = lane[count-1];
        auto* m = resolve(entry);
        if (!m) break;
        visited[m->Slot()] = true;
        const Vector start = m->pev->origin, end = start + push * stride;
        TraceResult tr{};
        TRACE_MONSTER_HULL(m->edict(), start, end, dont_ignore_monsters, m->edict(), &tr);
        if (!active() || resolve(entry) != m) break;
        if (tr.fStartSolid || tr.fAllSolid || tr.flFraction < 1.f)
        {
            if (!pushChain || !tr.pHit || count == lane.size()) break;
            auto* next = OrdinaryBlocker(pool, CBaseEntity::Instance(tr.pHit));
            if (!next || visited[next->Slot()] ||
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
    const CrowdMember first{EHANDLE(other), pool.Lease(*other)};
    if (attemptedLease) *attemptedLease = first.lease;
    // Body sweeps still need to identify the same living blocker while a
    // previous push is cooling down. ClearBodyBlocker uses this lease to
    // finish the push-or-crush decision in the current sweep.
    const bool sameBlocker = pushedBlocker_.Get<CBaseEntity>() == other &&
        pushedBlockerLease_ == first.lease;
    if (now < nextPush_ && (!body || sameBlocker)) return !reptile && !body;
    nextPush_ = now + (body || reptile ? .07f : .25f);
    pushedBlocker_ = other;
    pushedBlockerLease_ = first.lease;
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

void Combat::StrikeWall(CSOLMonsterSpawnCall& call, float damage)
{
    if (!wallSwing_) return;
    wallSwing_ = false;
    auto* obstacle = Ahead(call,swingDirection_,swingReach_);
    auto* self = call.Current();
    if (!self || self->pev->deadflag != DEAD_NO || obstacle != wall_.Get<CBaseEntity>() ||
        !MonsterWall(obstacle)) return;
    const float before = obstacle->pev->health;
    obstacle->TakeDamage(self->pev,self->pev,damage,DMG_SLASH);
    if (!call.Current() || wall_.Get<CBaseEntity>() != obstacle) return;
    // A scripted master can decline damage. Replan around it instead of
    // replaying a swing against the same locked wall every attack cycle.
    if (obstacle->pev->health >= before) retryWall_ = gpGlobals->time + 6.f;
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
    namespace enchant = csol::scenario::enchant;
    const auto* dispatch = enchant::Enabled() ? enchant::combat::Dispatch::For(monster) : nullptr;
    hit.secondary = dispatch && dispatch->secondary;
    if (!hit.secondary) CSOL_CaptureMonsterActionDamage(hit);
    if (!hit.Current()) return FALSE;
    auto* player = hit.Player();
    if (player && (player->has_disconnected || player->m_iTeam != CT)) return FALSE;
    if (actor && !player && !FNullEnt(ENT(actor))) return FALSE;
    if (!hit.Current()) return FALSE;
    const int attackerLife = player ? player->m_iNumSpawns : 0;
    const int attackerSlot = player ? player->entindex() : 0;
    if (!hit.Current() || (player && (hit.Player() != player || player->m_iNumSpawns != attackerLife))) return FALSE;
    // Pool::TakeDamage already applied mastery. Only the initiating
    // enchanted weapon needs the host attack stat before Hit::Modify.
    if (dispatch && dispatch->direct && !hit.Independent() && player &&
        enchant::fx::DirectShot(actor))
    {
        const auto registry = runtime->session->Players();
        const auto upgrades = registry ? registry->Upgrades(attacker) : nullptr;
        if (!upgrades || !upgrades->Current() ||
            upgrades->Classic() != runtime->session->Difficulty().Classic()) return FALSE;
        if (upgrades->Classic())
            amount = scenario::classic::Damage(amount, upgrades->WallState()->attackLevel);
        else
        {
            float attack{};
            if (!upgrades->StatValue(scenario::UpgradeStat::Damage, attack)) return FALSE;
            amount *= attack;
        }
        if (!std::isfinite(amount) || !(amount > 0) || !hit.Current() || hit.Player() != player ||
            player->m_iNumSpawns != attackerLife || !upgrades->Current()) return FALSE;
    }
    const float now = gpGlobals->time;
    BeforeHit(monster, now);
    std::optional<enchant::fx::Hit> enchanted;
    if (dispatch && enchant::Enabled())
    {
        enchanted.emplace(monster, actor, amount, dispatch->direct && !hit.Independent());
        amount = enchanted->FinalDamage(amount);
        if (!hit.Current() || !(amount > 0) || !std::isfinite(amount)) return FALSE;
    }
    const bool direct = player && !hit.secondary && !hit.Independent() && Survivor(player);
    const bool blade = direct && hit.Inflictor()==player && player->m_pActiveItem &&
        player->m_pActiveItem->iItemSlot()==KNIFE_SLOT;
    const bool blast = direct && (bits & (DMG_BLAST | DMG_EXPLOSION));
    const bool gun = direct && !blade && !blast && (bits & DMG_BULLET);
    const auto type = blade ? raid::Type::Blade : blast ? raid::Type::Blast :
        raid::Element(enchanted ? enchanted->SourceId() : 0);
    if (!hit.Current()) return FALSE;
    amount = raid::Damage(monster,player,amount,gun);
    if (!std::isfinite(amount) || amount <= 0) return FALSE;
    if (raid::SpecialBoost())
    {
        const bool heavy = (blade && amount >= 35.f) ||
            (blast && amount >= 25.f && dynamic_cast<CGrenade*>(hit.Inflictor()));
        Counter(monster, player, amount, now, type, direct, gun, heavy);
    }
    if (!hit.Current()) return FALSE;
    if (!std::isfinite(amount) || amount <= 0)
    {
        CSOL_FinishMonsterActionDamage(hit, false);
        return FALSE;
    }
    const float dealt = std::min(amount, monster.pev->health);
    monster.pev->health -= dealt;
    CSOLMonsterDeathArguments death{};
    death.attacker = player;
    death.inflictor = inflictor;
    death.action = hit.ActionCredit();
    death.combatDeath = true;
    death.secondary = hit.secondary;
    death.secondaryWeapon = hit.secondary ? dispatch->weapon : 0;
    if (player && Survivor(player)) RecordDamage(*player, attackerSlot, now, dealt);
    const bool lethal = monster.pev->health <= 0;
    if (lethal)
    {
        death.mastery = CSOLMasteryHit::Credit(monster, source, actor);
        death.CaptureStamina(monster);
    }
    lethalCommitted_ = lethal;
    CSOL_CommitMonsterActionHealth(hit);
    CSOL_FinishMonsterActionDamage(hit, lethal);
    if (!spawn.Current() || monster.pev->deadflag != DEAD_NO) return TRUE;
    if (player && hit.Player() == player && player->m_iNumSpawns == attackerLife && Survivor(player))
    {
        const auto registry = runtime->session->Players();
        const int experience = int(std::min(dealt * .2f, 1500.f));
        if (!runtime->session->Difficulty().Classic() && experience && registry && !registry->AddExperience(attacker, experience) && spawn.Current())
            ALERT(at_console, "[Special Infected] Hit experience could not be credited.\n");
    }
    if (!spawn.Current() || monster.pev->deadflag != DEAD_NO) return TRUE;
    if (enchanted && dealt > 0)
    {
        enchanted->Commit(dealt, lethal);
        if (!spawn.Current() || monster.pev->deadflag != DEAD_NO || (!lethal && lethalCommitted_)) return TRUE;
    }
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
    death.combatDeath = true;
    if (actor) death.attacker = CBaseEntity::Instance(actor);
    Die(monster, runtime, death);
}

}
