// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "tests/csol-scenario-rules-session/sdk_engine.hpp"
#include "native/csol/server/scenario/core/scenario_messages.h"
#include "native/csol/server/scenario/core/scenario_spawn_occupancy.h"
#include "native/csol/scenario/custom/refund_cap.hpp"

#include <numeric>
#include <string_view>

namespace
{
using namespace sdk_test;
using namespace csol::scenario;
constexpr auto Capacity = CCSOLMonsterPool::Capacity;
static_assert(Capacity == 200 && CCSOLMonsterPool::CategoryLimits[0] == 200);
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
    Require(pool.RegisteredCount() == Capacity && pool.AvailableCount() == Capacity, "all slots created");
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
        auto* monster = pool.Acquire(ordinary, 7, points);
        Require(monster && monster->Slot() == i, "allocate ordinary FIFO");
        monster->pev->origin = center;
        monster->pev->maxs = Vector(16,16,36);
        Require(grid.ApplyPriority(*monster), "bind slot, type and lease");
        if (!grid.Register(*monster))
            throw std::runtime_error("register slot " + std::to_string(i) + " " + grid.Error());
    }
    Require(!pool.Acquire(ordinary, 7, points) && pool.CategoryCount(0) == Capacity &&
        !pool.AvailableCount() && pool.State() == CSOLMonsterPoolState::Ready, "reject ordinary 201");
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
    Require(pool.RestartRound() && grid.ResetGrid() && pool.AvailableCount() == Capacity &&
        pool.ActiveCount() == 0 && grid.MovementNeighbors(center, result, count) && count == 0,
        "round reset clears grid and restores the entire FIFO");
    for (std::size_t i = 0; i < Capacity; ++i)
        Require(pool.Acquire(ordinary, 7, points) == pool.At(i), "restart reuses existing edicts in order");
    Require(grid.Shutdown() && pool.Shutdown(), "release grid and entities");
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
