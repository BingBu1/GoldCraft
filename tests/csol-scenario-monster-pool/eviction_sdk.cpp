// Independent actual-SDK pool audit. Probes observe lifecycle boundaries;
// they do not stand in for ordinary AI or explosion implementation.
#include "precompiled.h"
#include "tests/csol-scenario-rules-session/sdk_engine.hpp"
#include "native/csol/server/scenario/monsters/scenario_monster_pool.h"
#include "native/csol/server/scenario/monsters/scenario_monster_effects.h"
#include "native/csol/server/scenario/core/scenario_messages.h"
#include <Windows.h>
#include <functional>
#include <string>
#include <vector>

using namespace sdk_test;
struct Observation
{
    int calls{}, destroyed{}, damageCalls{};
    bool inside{}, destroyedInside{};
    std::function<void(CCSOLScenarioMonster&)> onFree;
};
struct LifetimeProbe final : CCSOLMonsterBehavior
{
    Observation& state;
    explicit LifetimeProbe(Observation& s) : state(s) {}
    ~LifetimeProbe() override { ++state.destroyed; if (state.inside) state.destroyedInside = true; }
    void Think(CCSOLScenarioMonster&) override {}
    BOOL TakeDamage(CCSOLScenarioMonster&, entvars_t*, entvars_t*, float, int) override
    { ++state.damageCalls; return TRUE; }
    void Killed(CCSOLScenarioMonster&, entvars_t*, int) override {}
    // Deliberately no override specifier: the baseline lacks this virtual;
    // compiling the same fixture there provides a behavior negative control.
    void BeforeFree(CCSOLScenarioMonster& monster)
    {
        auto& observer = state;
        ++observer.calls;
        observer.inside = true;
        auto callback = observer.onFree;
        if (callback) callback(monster);
        observer.inside = false;
    }
};

template<class Pool>
CCSOLScenarioMonster* Acquire(Pool& pool, const csol::scenario::MonsterType& type,
    csol::scenario::SpawnPoints& points, const CCSOLScenarioMessages* messages,
    std::span<const std::size_t> protectedSlots = {})
{
    // Compile the identical behavior test against the old API for a negative
    // control; this does not synthesize the missing notification or Free call.
    if constexpr (requires { pool.Acquire(type, 7, points, protectedSlots, nullptr, messages); })
        return pool.Acquire(type, 7, points, protectedSlots, nullptr, messages);
    else return pool.Acquire(type, 7, points, protectedSlots);
}

struct Packet
{
    int destination{}, id{}, recipient{};
    std::vector<int> bytes, shorts;
};
struct Messages
{
    inline static Messages* active{};
    std::vector<Packet> completed;
    Packet pending;
    std::function<void(const Packet&)> end;
    Messages()
    {
        active = this;
        g_engfuncs.pfnMessageBegin = [](int destination, int id, const float*, edict_t* recipient)
        { active->pending = {destination, id, recipient ? Engine::Index(recipient) : 0}; };
        g_engfuncs.pfnWriteByte = [](int value) { active->pending.bytes.push_back(value); };
        g_engfuncs.pfnWriteShort = [](int value) { active->pending.shorts.push_back(value); };
        g_engfuncs.pfnMessageEnd = []
        {
            auto& observer = *active;
            observer.completed.push_back(observer.pending);
            const auto packet = observer.pending;
            const auto callback = observer.end;
            if (callback) callback(packet);
        };
    }
};

int main(int argc, char** argv)
{
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    if (argc != 2) return 2;
    const std::string mode(argv[1]);
    try
    {
        auto engine = std::make_unique<Engine>(); engine->Prepare("0");
        g_engfuncs.pfnGetModelPtr = [](edict_t*) -> void* { return nullptr; };
        auto token = std::make_shared<CSOLScenarioEntityAccess>();
        CCSOLMonsterPool pool;
        Require(pool.BindEntityAccess(token) && pool.Initialize(), "actual pool initialized with access authority");
        CCSOLScenarioMessages messages; Require(messages.Register(), "real message serializer registered");
        Messages packets;
        for (int index : {1, 2})
        {
            auto* ed = engine->Reserve(index, "player");
            auto* player = GetClassPtr<CCSPlayer>(reinterpret_cast<CBasePlayer*>(&ed->v));
            player->m_iTeam = index == 1 ? CT : TERRORIST;
            ed->v.flags = FL_CLIENT;
            ed->v.deadflag = index == 1 ? DEAD_NO : DEAD_DEAD;
            ed->v.health = index == 1 ? 100.0f : 0.0f;
        }
        if (mode.starts_with("free-"))
        {
            csol::scenario::MonsterType type{}; type.id = 11; type.skill = 11;
            csol::scenario::SpawnPoints directPoints;
            auto* direct = Acquire(pool, type, directPoints, &messages);
            Require(direct != nullptr, "direct Free fixture borrows one real slot");
            Observation directObserver;
            Require(direct->InstallBehavior(std::make_unique<LifetimeProbe>(directObserver)), "direct Free installs observer");
            direct->pev->nextthink = 123.0f;
            direct->HostState().nonlethalDamage = 9;
            const auto lease = pool.Lease(*direct);
            int directDotCallbacks = 0;
            const CSOLMonsterEffectGuard directGuard{[](const void* p)
                { return *static_cast<CCSOLScenarioMonster* const*>(p); }, &direct};
            Require(direct->DamageEffects()->Install(directGuard, &engine->edicts[1].v, 1, 2, 0, 1,
                HITGROUP_GENERIC, Vector(0, 0, 0), [&] { ++directDotCallbacks; }), "direct Free installs retained DOT");
            directObserver.onFree = [&](auto& monster)
            {
                Check(!pool.Busy() && pool.Lease(monster) == lease, "direct Free keeps current lease and no mutation lock");
                if (mode == "free-recursive") monster.FreeThink();
            };
            if (mode == "free-parked") Require(pool.ParkForDeath(*direct), "early death park returns slot");
            if (mode == "free-lowlevel") Require(pool.Free(*direct), "low-level cancellation returns without prefix");
            else { direct->FreeThink(); direct->FreeThink(); }
            Check(directObserver.calls == (mode == "free-lowlevel" ? 0 : 2),
                "independent duplicate Free reruns prefix; synchronous recursion is suppressed");
            Check(pool.ActiveCount() == 0 && pool.AvailableCount() == pool.NormalCapacity && pool.CategoryCount(0) == 0,
                "duplicate Free and death park do not duplicate queue entries or decrement counters twice");
            Check(directDotCallbacks == 0 && direct->HostState().nonlethalDamage == 9 && direct->pev->nextthink == 123.0f,
                "ordinary Free retains DOT host accumulator and nextthink");
            Check(!directObserver.destroyedInside, "direct Free retains behavior through callback");
            pool.Shutdown(); engine->Clear(); pool.ForgetMap();
            std::printf("mode=%s checks=%d failures=%d free=%d dot=%d\n", mode.c_str(), checks, failures,
                directObserver.calls, directDotCallbacks);
            return failures ? 1 : 0;
        }
        csol::scenario::MonsterType ordinary{}, elite{};
        ordinary.id = 11; ordinary.priority = 0; ordinary.skill = 11;
        elite.id = 100; elite.priority = 1;
        csol::scenario::SpawnPoints points;
        points.RegisterMonsterPoint({{}, {}, 1, 7, 77}, 1000);
        for (std::size_t i = 0; i < pool.NormalCapacity; ++i)
            Require(Acquire(pool, i < pool.NormalCapacity - 6 ? ordinary : elite, points, &messages) != nullptr, "fill actual pool");
        auto* victim = pool.At(0); auto* peer = pool.At(1);
        const auto oldLease = pool.Lease(*victim);
        Observation observer, replacement, peerObserver;
        Require(victim->InstallBehavior(std::make_unique<LifetimeProbe>(observer)), "install victim lifecycle observer");
        Require(peer->InstallBehavior(std::make_unique<LifetimeProbe>(peerObserver)), "install independent damage observer");
        victim->pev->health = 197.0f; victim->pev->takedamage = DAMAGE_YES;
        victim->pev->movetype = MOVETYPE_STEP; victim->pev->flags |= FL_ONGROUND;
        victim->HostState().nonlethalDamage = 7.0f;
        victim->HostState().damageScaleCount = 8;
        victim->HostState().damageScale = 9.0f;
        peer->pev->takedamage = DAMAGE_YES;
        points.ConsumePointQuota(1, 7);
        const auto quotaBefore = points.FindMonsterPoint(1, 7)->consumed;
        int effectCallbacks = 0;
        bool effectOrder = false;
        const CSOLMonsterEffectGuard effectGuard{[](const void* p)
        { return *static_cast<CCSOLScenarioMonster* const*>(p); }, &victim};
        Require(victim->DamageEffects()->Install(effectGuard, &engine->edicts[1].v, 1, 2, 0, 1,
            HITGROUP_GENERIC, Vector(0, 0, 0), [&]
            {
                ++effectCallbacks;
                effectOrder = observer.calls == 1 && !pool.Borrowed(*victim) &&
                    victim->HostState().nonlethalDamage == 0 && victim->HostState().damageScaleCount == 0 &&
                    victim->HostState().damageScale == 1 && (victim->pev->effects & EF_NODRAW);
            }), "install real DOT slot for cleanup observation");
        void* protectedPage{}; DWORD priorProtection{};
        const auto revoke = [&]
        {
            SYSTEM_INFO info{}; GetSystemInfo(&info);
            protectedPage = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(victim->edict()) & ~(uintptr_t(info.dwPageSize) - 1));
            token->Revoke();
            Require(VirtualProtect(protectedPage, info.dwPageSize, PAGE_NOACCESS, &priorProtection) != 0,
                "retired edict page protected");
        };
        const auto mutation = [&](CCSOLScenarioMonster& monster)
        {
            if (mode == "nested-acquire")
            {
                const auto activeBefore = pool.ActiveCount();
                Check(Acquire(pool, elite, points, &messages) == nullptr && pool.ActiveCount() == activeBefore,
                    "nested Acquire is rejected without changing pool counters");
                Check(peer->TakeDamage(nullptr, nullptr, 1.0f, DMG_BULLET) == TRUE && peerObserver.damageCalls == 1,
                    "acquiring guard permits real peer damage dispatch");
            }
            if (mode == "recursive-free") monster.FreeThink();
            if (mode == "restart" || mode == "notify-restart") Require(pool.RestartRound(), "callback restarts actual pool");
            if (mode == "shutdown" || mode == "notify-shutdown") Require(pool.Shutdown(), "callback shuts down actual pool");
            if (mode == "revoke" || mode == "notify-revoke") revoke();
            if (mode == "replace") Require(monster.InstallBehavior(std::make_unique<LifetimeProbe>(replacement)), "callback replaces behavior");
            if (mode == "reborrow")
            {
                Require(pool.Free(monster), "callback returns existing lease");
                Check(Acquire(pool, elite, points, &messages) == nullptr, "reborrow during outer Acquire cannot steal FIFO slot");
            }
        };
        packets.end = [&](const Packet& packet)
        {
            if (packet.bytes.empty() || packet.bytes[0] != 200) return;
            Check(packet.destination == MSG_ONE && packet.shorts == std::vector<int>{Engine::Index(victim->edict())},
                "actual MPToCL200 carries original entity index as short");
            Check(victim->pev->health == 197 && victim->pev->movetype == MOVETYPE_STEP &&
                (victim->pev->flags & FL_ONGROUND) && observer.calls == 0 && effectCallbacks == 0 &&
                points.FindMonsterPoint(1, 7)->consumed == quotaBefore,
                "notification precedes health movement grounded quota Free and DOT mutation");
            if (mode.starts_with("notify-")) mutation(*victim);
        };
        observer.onFree = [&](auto& monster)
        {
            Check(packets.completed.size() == 2 && packets.completed[0].recipient == 1 && packets.completed[1].recipient == 2,
                "both live CT and dead T receive notice before Free prefix");
            Check(!pool.Busy() && pool.Borrowed(monster) && pool.Lease(monster) == oldLease,
                "Free prefix observes old borrowed lease without general pool lock");
            Check(monster.pev->health == 0 && monster.pev->movetype == MOVETYPE_TOSS &&
                !(monster.pev->flags & FL_ONGROUND) && monster.pev->takedamage == DAMAGE_NO &&
                monster.pev->deadflag == DEAD_DEAD && monster.pev->solid == SOLID_NOT &&
                !(monster.pev->effects & EF_NODRAW), "pre-Free eviction fields match original and suppress grounded effect");
            Check(points.FindMonsterPoint(1, 7)->consumed == quotaBefore - 1 && effectCallbacks == 0 &&
                monster.HostState().nonlethalDamage == 7 && monster.HostState().damageScaleCount == 8 && monster.HostState().damageScale == 9,
                "quota is returned before Free while DOT and host accumulators are retained");
            mutation(monster);
        };
        auto* acquired = Acquire(pool, elite, points, mode == "missing-messages" ? nullptr : &messages);
        if (protectedPage)
        {
            SYSTEM_INFO info{}; GetSystemInfo(&info); DWORD unused{};
            Require(VirtualProtect(protectedPage, info.dwPageSize, priorProtection, &unused) != 0, "restore retired page for fixture cleanup");
        }
        const bool canceled = mode == "restart" || mode == "shutdown" || mode == "revoke" || mode == "replace" ||
            mode.starts_with("notify-") || mode == "missing-messages";
        if (canceled) Check(acquired == nullptr, "canceled owner cannot publish an acquired replacement");
        else
        {
            Check(acquired == victim && pool.Lease(*acquired) != oldLease && pool.Borrowed(*acquired),
                "valid eviction returns same FIFO slot with fresh lease");
            Check(pool.ActiveCount() == pool.NormalCapacity && pool.AvailableCount() == 0 && pool.CategoryCount(0) == pool.NormalCapacity - 7 && pool.CategoryCount(1) == 7,
                "one eviction preserves exact queue and category accounting");
            Check(observer.calls == 1 && effectCallbacks == 1 && effectOrder,
                "one Free prefix precedes returned-state accumulator reset and DOT callback");
        }
        if (mode.starts_with("notify-")) Check(observer.calls == 0 && packets.completed.size() == 1,
            "notice cancellation stops before next recipient and Free prefix");
        if (mode == "missing-messages") Check(observer.calls == 0 && packets.completed.empty(), "missing service does not fake notification success");
        if (mode == "restart" || mode == "notify-restart") Check(pool.ActiveCount() == 0 && pool.AvailableCount() == pool.NormalCapacity,
            "stale Acquire does not consume restarted idle queue");
        Check(!observer.destroyedInside, "callback behavior survives synchronous teardown until return");
        packets.end = {};
        pool.Shutdown(); engine->Clear(); pool.ForgetMap();
        std::printf("mode=%s checks=%d failures=%d free=%d dot=%d packets=%zu\n", mode.c_str(), checks, failures,
            observer.calls, effectCallbacks, packets.completed.size());
        return failures ? 1 : 0;
    }
    catch (const std::exception& error)
    { std::printf("EXCEPTION %s\n", error.what()); return 2; }
}
