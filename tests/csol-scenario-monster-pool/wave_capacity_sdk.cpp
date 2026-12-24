// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "tests/csol-scenario-rules-session/sdk_engine.hpp"
#include "native/csol/server/scenario/core/scenario_messages.h"
#include "native/csol/server/scenario/core/scenario_spawn_occupancy.h"
#include "native/csol/scenario/custom/refund_cap.hpp"

#include "native/csol/server/scenario/core/scenario_spawn_points.h"
#include "native/csol/server/scenario/core/scenario_trigger.h"
#include "native/csol/server/scenario/monsters/scenario_monster_factory.h"
#include "native/csol/server/scenario/monsters/scenario_monster_ordinary.h"

#include <numeric>
#include <string_view>

namespace
{
using namespace sdk_test;
using namespace csol::scenario;
constexpr auto Capacity = CCSOLMonsterPool::Capacity;
static_assert(Capacity == 200 && CCSOLMonsterPool::CategoryLimits[0] == 39 && CCSOLMonsterPool::NormalCapacity == 45);
static_assert(custom::RefundCap::MonsterCount == Capacity);

struct Clear : CCSOLSpawnClearDeaths
{
    std::vector<std::size_t> prepared, requested;
    bool BeforeSpawnClear(CCSOLScenarioMonster& monster) override
    {
        prepared.push_back(monster.Slot());
        return true;
    }
    bool RequestSpawnClearDeath(CCSOLScenarioMonster& monster) override
    {
        requested.push_back(monster.Slot());
        return true;
    }
};

struct RoundObserver final : TriggerWaveEvents
{
    int changes{};
    bool Check(ConfigError&) const override { return true; }
    void WaveActivated(std::uint16_t) override { throw std::runtime_error("unexpected wave activation"); }
    void BeforeSpatialWaveEnd(std::uint16_t) override { throw std::runtime_error("unexpected wave end"); }
    void WavesChanged(std::span<const std::uint16_t>) override { ++changes; }
    void GoalReached(const GoalTrigger&) override { throw std::runtime_error("unexpected goal"); }
};

struct DeathObserver final : CCSOLMonsterDeathExecutor
{
    bool ExecuteDeath(CCSOLScenarioMonster&, const CSOLMonsterDeathArguments&) override
    { throw std::runtime_error("unexpected death during lease resolution"); }
};

struct SpawnOwner final : CCSOLMonsterSpawnOwner
{
    bool valid{true};
    bool OwnerCurrent() const override { return valid; }
};

struct MeleeTarget final : CBaseEntity
{
    int hits{};
    BOOL IsPlayer() override { return TRUE; }
    BOOL TakeDamage(entvars_t* inflictor, entvars_t* attacker, float damage, int flags) override
    {
        Require(inflictor == attacker && damage == 10 && flags == DMG_BULLET, "ordinary melee damage");
        ++hits;
        return TRUE;
    }
};

void CheckBonusReuse(CCSOLScenarioMap& map, CCSOLMonsterDeathRequests& deaths, CCSOLMonsterPool& pool,
    CCSOLScenarioMonster& monster, SpawnPoints& points, MonsterType& ordinary)
{
    using Result = CSOLMonsterMeleeResult;
    edict_t targetEdict{};
    MeleeTarget victim;
    victim.pev = &targetEdict.v;
    targetEdict.pvPrivateData = &victim;
    targetEdict.v.pContainingEntity = &targetEdict;
    targetEdict.v.health = 100;
    targetEdict.v.origin = Vector(24,0,0);
    targetEdict.v.mins = Vector(-16,-16,-36);
    targetEdict.v.maxs = Vector(16,16,36);
    EHANDLE target = &victim;
    ordinary.attackDamage = 10;
    CSOLOrdinaryMonsterState state{};
    for (int skill : {0, 6})
    {
        auto bonus = ordinary;
        bonus.skill = static_cast<std::int16_t>(skill);
        bonus.attackDamage = skill ? 10 : 0;
        Require(pool.Free(monster) && pool.Acquire(bonus, 7, points, {}, nullptr, nullptr, CCSOLMonsterPool::Budget::Horde) == &monster, "borrow bonus slot");
        monster.pev->deadflag = DEAD_NO;
        CSOLMonsterSpawnCall oldCall(map, pool, deaths, monster);
        CSOLMonsterSpawnState spawn;
        spawn.lease = pool.Lease(monster);
        spawn.skill = bonus.skill;
        state.BeginMeleeLease(spawn.skill, bonus.attackDamage);
        state.melee.avoidance.deadline = 31;
        state.melee.idleObstacleCheck.deadline = 32;
        const int before = victim.hits;
        gpGlobals->time += 2;
        Require(CSOL_TryOrdinaryMonsterMelee(oldCall, spawn, target, -1, false, 0, 0, state.melee)
            == Result::Miss && victim.hits == before && state.melee.attack.deadline == gpGlobals->time + 99999,
            "bonus and skill 6 disable melee for the current life");
        const auto lease = spawn.lease;
        Require(pool.Free(monster) && pool.Acquire(ordinary, 7, points, {}, nullptr, nullptr, CCSOLMonsterPool::Budget::Horde) == &monster, "reuse the bonus edict");
        monster.pev->deadflag = DEAD_NO;
        spawn.lease = pool.Lease(monster);
        Require(spawn.lease != lease && !oldCall.Current(), "old attack must lose its lease");
        spawn.skill = ordinary.skill;
        spawn.attributes.attackDamage = ordinary.attackDamage;
        spawn.attributes.attackRange = 60;
        spawn.attributes.attackInterval = 1;
        spawn.sequences[MonsterSequence::AttackWalk] = 2;
        monster.pev->origin = monster.pev->angles = Vector(0,0,0);
        monster.pev->mins = Vector(-16,-16,0);
        monster.pev->maxs = Vector(16,16,72);
        monster.Animation().SynchronizeSequence(1);
        monster.pev->sequence = 1;
        CSOLMonsterSpawnCall next(map, pool, deaths, monster);
        state.BeginMeleeLease(spawn.skill, ordinary.attackDamage);
        Require(gpGlobals->time > state.melee.attack.deadline && state.melee.attack.stamp == -1 &&
            state.melee.avoidance.deadline == 31 && state.melee.idleObstacleCheck.deadline == 32,
            "only the retired prohibition expires");
        Require(CSOL_TryOrdinaryMonsterMelee(next, spawn, target, -1, false, 0, 0, state.melee)
            == Result::Hit && victim.hits == before + 1 && monster.pev->sequence == 2,
            "the next attacker animates and lands one hit");
        const float deadline = state.melee.attack.deadline;
        state.BeginMeleeLease(0, ordinary.attackDamage);
        Require(state.melee.attack.deadline == deadline && deadline > gpGlobals->time,
            "normal attack cooldown survives reuse");
    }
    state.melee.attack = {99999, 100000, 1};
    state.BeginMeleeLease(0, 10);
    Require(state.melee.attack.deadline == 100000, "a long configured cooldown is not a prohibition");
    state.BeginMeleeLease(6, 10);
    state.melee.attack = {1, 21, 20};
    state.BeginMeleeLease(0, 10);
    Require(state.melee.attack.deadline == 21, "a later skill cooldown supersedes the prohibition");
}

void CheckOwners(Engine& engine, CCSOLMonsterPool& pool, MonsterType& ordinary, SpawnPoints& points)
{
    CCSOLScenarioMap map;
    Require(map.BeginMap(RulesProfile::StandardVer2, "map_session_test"), "read real session fixture");
    for (const char* name : {"playerspawn", "zombiespawn", "zbstrigger"})
        for (int id : {1, 2, 30})
        {
            if (id != 1 && std::strcmp(name, "zbstrigger") != 0) continue;
            auto* ed = CREATE_NAMED_ENTITY(Engine::String(name));
            auto* base = CBaseEntity::Instance(ed);
            if (auto* human = dynamic_cast<CCSOLPlayerSpawn*>(base))
            { human->m_iId = id; human->m_iTeam = 2; }
            if (auto* spawn = dynamic_cast<CCSOLMonsterSpawn*>(base))
            { spawn->m_iId = id; spawn->m_iTeam = 1; spawn->m_iMaxSpawn = 5; }
            if (auto* trigger = dynamic_cast<CCSOLScenarioTrigger*>(base))
            { trigger->m_iId = id; ed->v.model = Engine::String("*1"); }
            Require(engine.api.pfnSpawn(ed) == 0, "dispatch map marker");
            ed->v.mins = Vector(-8,-8,-8);
            ed->v.maxs = Vector(8,8,8);
        }
    RoundObserver observer;
    Require(map.CollectEntities() && map.BeginRound(0, 0, 0, observer), "start session round");
    DeathObserver executor;
    CCSOLMonsterDeathRequests deaths(executor);
    auto* monster = pool.At(Capacity - 1);
    auto* other = pool.At(0);
    monster->pev->deadflag = other->pev->deadflag = DEAD_NO;
    const auto lease = pool.Lease(*monster);
    Require(pool.ResolveLease(Capacity - 1, lease, true) == monster &&
        !pool.ResolveLease(Capacity - 1, 0) && !pool.ResolveLease(Capacity - 1, lease + 1) &&
        !pool.ResolveLease(std::size_t(-1), lease), "reject invalid and stale leases");

    auto owner = std::make_shared<SpawnOwner>();
    CSOLMonsterSpawnCall retained(map, pool, deaths, *monster, nullptr, owner);
    CSOLMonsterSpawnCall current(map, pool, deaths, *monster);
    CSOLMonsterSpawnCall different(map, pool, deaths, *other);
    Require(current.CurrentActive(&retained) == monster && !different.CurrentActive(&retained),
        "retained follower must own the same slot");
    owner->valid = false;
    Require(current.CurrentActive() == monster && !current.CurrentActive(&retained),
        "recheck the independent retained owner");
    owner.reset();
    Require(!current.CurrentActive(&retained), "expired owner cancels the follower");
    monster->pev->deadflag = DEAD_DEAD;
    Require(current.Current() == monster && !current.CurrentActive(), "death cancels only active access");
    monster->pev->deadflag = DEAD_NO;
    auto* edict = monster->edict();
    ++edict->serialnumber;
    Require(!current.Current() && !pool.ResolveLease(Capacity - 1, lease), "stale engine serial");
    --edict->serialnumber;
    const auto oldClass = edict->v.classname;
    edict->v.classname = Engine::String("worldspawn");
    Require(!current.CurrentActive(), "wrong classname cannot reuse a numeric lease");
    edict->v.classname = oldClass;
    Require(current.CurrentActive() == monster && pool.Free(*monster) && !current.CurrentActive(),
        "returned slot cannot move");
    Require(pool.Acquire(ordinary, 7, points, {}, nullptr, nullptr, CCSOLMonsterPool::Budget::Horde) == monster, "reuse the only idle edict");
    monster->pev->deadflag = DEAD_NO;
    CSOLMonsterSpawnCall replacement(map, pool, deaths, *monster);
    Require(replacement.CurrentActive() == monster && !replacement.CurrentActive(&current) &&
        !current.Current() && !pool.ResolveLease(Capacity - 1, lease), "same address with new lease");
    Require(deaths.Reset() && !replacement.CurrentActive(), "death dispatcher generation invalidates calls");
    CSOLMonsterSpawnCall next(map, pool, deaths, *monster);
    Require(next.CurrentActive() == monster && map.BeginRound(0, 1, 0, observer) &&
        !next.CurrentActive(), "restarting the same round invalidates old movement");
    CheckBonusReuse(map, deaths, pool, *monster, points, ordinary);
    Require(map.EndMap(), "release map markers");
}

void Exercise()
{
    auto engine = std::make_unique<Engine>();
    engine->Prepare("0");
    engine->nextEntity = 80; // The final monster's edict must exceed a byte.
    g_engfuncs.pfnGetModelPtr = [](edict_t*) -> void* { return nullptr; };
    MonsterType ordinary{}, elite{}, boss{};
    ordinary.id = 1;
    elite.id = 100;
    elite.priority = 1;
    boss.id = 30200;
    boss.priority = 2;
    SpawnPoints points;
    points.RegisterMonsterPoint({{}, {}, 1, 7, 77}, 1000);
    CCSOLMonsterPool pool;
    Require(pool.Initialize(), "initialize wave pool");
    Require(pool.RegisteredCount() == Capacity && pool.AvailableCount(CCSOLMonsterPool::Budget::Horde) == Capacity, "all slots created");
    CCSOLScenarioMessages messages;
    Require(messages.Register(), "register real eviction notices");
    auto* recipient = engine->Reserve(1, "player");
    GetClassPtr<CCSPlayer>(reinterpret_cast<CBasePlayer*>(&recipient->v));
    recipient->v.flags = FL_CLIENT;
    static int noticeIndex;
    g_engfuncs.pfnWriteShort = [](int value) { noticeIndex = value; };

    CNavArea area(CSOLNavigationStorageTag{});
    // A local scenario-owned area, never attached to the bot manager.
    auto& extent = *const_cast<Extent*>(area.GetExtent());
    extent.lo = Vector(0,0,0);
    extent.hi = Vector(512,512,0);
    Clear clear;
    CCSOLScenarioOccupancy grid(pool, clear);
    Require(grid.Initialize({&area}), "initialize occupancy");
    const Vector center(20,20,0), otherCell(110,20,0);
    std::array<CCSOLScenarioOccupancy::Neighbor, Capacity> result;
    std::size_t count{};
    for (std::size_t i = 0; i < Capacity; ++i)
    {
        auto* monster = pool.Acquire(ordinary, 7, points, {}, nullptr, nullptr, CCSOLMonsterPool::Budget::Horde);
        Require(monster && monster->Slot() == i, "allocate ordinary FIFO");
        monster->pev->origin = center;
        monster->pev->maxs = Vector(16,16,36);
        Require(grid.ApplyPriority(*monster), "bind slot, type and lease");
        if (!grid.Register(*monster))
            throw std::runtime_error("register slot " + std::to_string(i) + " " + grid.Error());
    }
    Require(!pool.Acquire(ordinary, 7, points, {}, nullptr, nullptr, CCSOLMonsterPool::Budget::Horde) && pool.CategoryCount(0) == Capacity &&
        !pool.AvailableCount(CCSOLMonsterPool::Budget::Horde) && pool.State() == CSOLMonsterPoolState::Ready, "reject ordinary 201");
    Require(grid.RefreshOccupancy() && grid.MovementNeighbors(center, result, count) &&
        count == Capacity, "all 200 neighbors in a single cell");
    for (std::size_t i = 0; i < count; ++i)
        Require(result[i].slot == Capacity - 1 - i && grid.ResolveNeighbor(result[i]) == pool.At(result[i].slot),
            "unchanged cell preserves reverse insertion order");
    const auto last = result[0];
    Require(grid.MakeRoom(center) && clear.prepared == clear.requested && clear.requested.size() == Capacity,
        "spawn-clear callbacks see all ordinary slots");
    for (std::size_t i = 0; i < count; ++i)
        Require(clear.requested[i] == result[i].slot, "spawn-clear preserves snapshot order");

    for (int slot : {0, 127, 128, 199})
        pool.At(slot)->pev->origin = otherCell;
    Require(grid.RefreshOccupancy() && grid.MovementNeighbors(center, result, count) &&
        count == Capacity - 4, "unlink tail, adjacent middle slots and head");
    Require(grid.MovementNeighbors(otherCell, result, count) && count == 4 &&
        result[0].slot == 199 && result[1].slot == 128 && result[2].slot == 127 && result[3].slot == 0,
        "high slots prepend without signed-byte truncation");
    Require(grid.SpawnNeighbors(center, result, count) && count == Capacity &&
        result[count - 4].slot == 199 && result[count - 1].slot == 0,
        "radius two includes the next cell in query order");
    std::array<std::size_t, Capacity - 1> protect;
    std::iota(protect.begin(), protect.end(), std::size_t{});
    auto* victim = pool.At(Capacity - 1);
    const auto index = Engine::Index(victim->edict());
    Require(index > 255 && pool.Acquire(elite, 7, points, protect, nullptr, &messages) == victim &&
        noticeIndex == index && !grid.ResolveNeighbor(last), "eviction preserves edict number and invalidates old lease");
    victim->pev->origin = center;
    Require(grid.ApplyPriority(*victim) && grid.Register(*victim), "rebind last slot and link it at the front");
    Require(!grid.MakeRoom(center) && grid.Ready() && clear.requested.size() == Capacity,
        "elite rejects clearing before any partial callback");
    Require(pool.Acquire(boss, 7, points, {}, nullptr, &messages) == pool.At(0) &&
        pool.ActiveCount() == Capacity && pool.CategoryCount(0) == Capacity - 2 &&
        pool.CategoryCount(1) == 1 && pool.CategoryCount(2) == 1, "mixed wave stays within budget");
    Require(pool.RestartRound() && grid.ResetGrid() && pool.AvailableCount(CCSOLMonsterPool::Budget::Horde) == Capacity &&
        pool.ActiveCount() == 0 && grid.MovementNeighbors(center, result, count) && count == 0,
        "round reset clears grid and restores the entire FIFO");
    for (std::size_t i = 0; i < Capacity; ++i)
        Require(pool.Acquire(ordinary, 7, points, {}, nullptr, nullptr, CCSOLMonsterPool::Budget::Horde) == pool.At(i), "restart reuses existing edicts in order");
    Require(grid.Shutdown(), "release grid");
    CheckOwners(*engine, pool, ordinary, points);

    // Survivors above 45 share the normal budget after expiry. A parked
    // edict still remembers its last type and must not be evicted again.
    Require(pool.Free(*pool.At(0)) && pool.Free(*pool.At(110)), "park two ordinary occupants");
    Require(pool.ActiveCount() == 198 && !pool.AvailableCount() &&
        !pool.Acquire(ordinary, 7, points), "no refill into spare slots after a horde");
    std::array<std::size_t, Capacity> all{};
    std::iota(all.begin(), all.end(), std::size_t{});
    noticeIndex = -1;
    Require(!pool.Acquire(elite, 7, points, all, nullptr, &messages) && noticeIndex == -1 &&
        pool.ActiveCount() == 198, "no protected victim means no growth even with physical space");
    const auto nextVictim = Engine::Index(pool.At(1)->edict());
    Require(pool.Acquire(boss, 7, points, {}, nullptr, &messages) == pool.At(0) &&
        noticeIndex == nextVictim && pool.ActiveCount() == 198 && !pool.Borrowed(*pool.At(1)),
        "retired slot zero stays off the eviction list, boss replaces one live ordinary only");
    Require(pool.RestartRound(), "restore normal mixed wave");
    for (int i = 0; i < 39; ++i)
        Require(pool.Acquire(ordinary, 7, points) != nullptr, "admit a regular ordinary");
    Require(!pool.Acquire(ordinary, 7, points) && pool.AvailableCount() == 6, "hard gate at 39");
    for (int i = 0; i < 6; ++i)
        Require(pool.Acquire(elite, 7, points) != nullptr, "priority one can exceed its nominal four");
    Require(pool.ActiveCount() == 45 && !pool.AvailableCount() &&
        pool.AvailableCount(CCSOLMonsterPool::Budget::Horde) == 155,
        "normal wave ends at 45 with a separate reserve");
    Require(!pool.Acquire(boss, 7, points, all, nullptr, &messages) && pool.ActiveCount() == 45,
        "unavailable normal victim cannot leak into the reserve");
    Require(pool.Shutdown(), "release entities");
    engine->Clear();
    Require(pool.ForgetMap(), "detach the past map");
}
}

int main(int argc, char** argv)
{
    if (argc != 3 || std::string_view(argv[1]) != "wave") return 2;
    try
    {
        Exercise();
    }
    catch (const std::exception& e)
    {
        std::cerr << "wave failed " << e.what() << '\n';
        return 1;
    }
    std::printf("behaviorChecks=%d checks=%d failures=%d\n", sdk_test::checks, sdk_test::checks, sdk_test::failures);
    return sdk_test::failures ? 1 : 0;
}
