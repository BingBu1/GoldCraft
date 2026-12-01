// SPDX-License-Identifier: GPL-3.0-or-later
#include "../csol-scenario-rules-session/sdk_engine.hpp"
#include "../csol-scenario-navigation-loader/support.hpp"
#include "../csol-scenario-monster-skills/trap_fixture.hpp"
#include "../../native/csol/server/scenario/special/special_combat.h"
#include "../../native/csol/server/scenario/core/scenario_performance.h"

namespace
{
using sdk_test::Engine;
using sdk_test::Require;

struct Selector : csol::special::Combat
{
    Selector() : Combat({}) {}
    using Combat::SelectTarget;
    using Combat::RecoverPursuit;
    using Combat::recovery_;
    float barrierX{10000}, barrierY{10000};
    bool RecoverySiteFits(CSOLMonsterSpawnCall&, const Vector& from, Vector& to) const override
    {
        return std::max(from.x,to.x) < barrierX && std::max(from.y,to.y) < barrierY;
    }
    float RecoveryWalk(CSOLMonsterSpawnCall& call, const Vector& direction, float stride) override
    {
        auto* self = call.Current();
        if (!self) return 0;
        Vector end = self->pev->origin + direction * stride;
        if (!RecoverySiteFits(call,self->pev->origin,end)) return 0;
        UTIL_SetOrigin(self->pev,end);
        return stride;
    }
    // The test translation unit may seed the existing hit ledger directly.
    // Its age, identity checks and computed weight are all production code.
    void Hit(CBasePlayer& p, float time, float damage) { RecordDamage(p, p.entindex(), time, damage); }
    void Follow(CBasePlayer& p) { target_ = &p; targetLife_ = p.m_iNumSpawns; }
    void Think(CCSOLScenarioMonster&) override { std::abort(); }
    void Injured(CCSOLScenarioMonster&, CBasePlayer*, float, float) override { std::abort(); }
    void Die(CCSOLScenarioMonster&, const std::shared_ptr<CCSOLScenarioRuntime>&,
             const CSOLMonsterDeathArguments&) override { std::abort(); }
};

void Position(CBasePlayer& p, float x, float y)
{
    p.pev->origin = Vector(x, y, 36);
    p.pev->mins = Vector(-16,-16,-36);
    p.pev->maxs = Vector(16,16,36);
    p.pev->absmin = p.pev->origin + p.pev->mins;
    p.pev->absmax = p.pev->origin + p.pev->maxs;
}

CBasePlayer& Join(Engine& engine, int slot, float x, float y)
{
    auto* ed = engine.Reserve(slot, "player");
    auto& p = *GetClassPtr<CCSPlayer>(reinterpret_cast<CBasePlayer*>(&ed->v));
    p.pev->flags = FL_CLIENT; p.pev->health = 100; p.pev->deadflag = DEAD_NO;
    p.m_iJoiningState = JOINED; p.m_iTeam = CT; p.m_iNumSpawns = 1; p.has_disconnected = false;
    Position(p, x, y);
    return p;
}

void Markers(Engine& e)
{
    for (const auto* name : {"playerspawn","zombiespawn","zbstrigger"})
    {
        for (int id : {1,2,30})
        {
            if (std::strcmp(name,"zbstrigger") && id != 1) continue;
            auto* ed = Engine::Create(Engine::String(name));
            auto* base = CBaseEntity::Instance(ed);
            if (auto* p = dynamic_cast<CCSOLPlayerSpawn*>(base)) { p->m_iId=1; p->m_iTeam=2; }
            if (auto* p = dynamic_cast<CCSOLMonsterSpawn*>(base)) { p->m_iId=7; p->m_iTeam=1; p->m_iMaxSpawn=1000; }
            if (auto* p = dynamic_cast<CCSOLScenarioTrigger*>(base)) { p->m_iId=id; ed->v.model=Engine::String("*1"); }
            Require(e.api.pfnSpawn(ed)==0, "marker created");
            ed->v.mins = Vector(-8,-8,-8); ed->v.maxs = Vector(8,8,8);
        }
    }
}

void Cases(Engine& engine)
{
    using namespace csol::scenario;
    engine.Prepare("2");
    g_engfuncs.pfnGetModelPtr=[](edict_t*) -> void* { return nullptr; };
    engine.files = trap_test::Resources(0);
    CCSOLScenarioMap map;
    Require(map.BeginMap(RulesProfile::StandardVer2, "map_session_test"), "map tables loaded");
    Markers(engine);
    Require(map.CollectEntities(), "map entities collected");
    trap_test::Waves waves;
    Require(map.BeginRound(0,10,0,waves), "real round active");
    CCSOLMonsterPool pool;
    Require(pool.Initialize(), "real pool ready");
    trap_test::NoDeath owner;
    CCSOLMonsterDeathRequests deaths(owner);
    MonsterType type{}; type.id=40;
    auto* actor = pool.Acquire(type, 7, map.SpawnPoints().Points());
    Require(actor != nullptr, "live monster lease");
    CSOLMonsterSpawnCall call(map, pool, deaths, *actor);
    Require(call.Current()==actor, "spawn call resolves the lease");
    actor->pev->origin = Vector(0,0,0); actor->pev->view_ofs = Vector(0,0,36);
    actor->pev->max_health = 1000; actor->pev->deadflag = DEAD_NO;

    NavigationFile graph;
    graph.areas = {nav_loader_test::Area(1,0,0,0,180), nav_loader_test::Area(2,300,0,0,120),
                   nav_loader_test::Area(3,0,480), nav_loader_test::Area(4,-480,0),
                   nav_loader_test::Area(5,0,-480)};
    graph.areas[0].connections[EAST] = {2};
    graph.areas[0].connections[WEST] = {4};
    graph.areas[0].connections[NORTH] = {5};
    engine.files["maps/threat.nav"] = nav_loader_test::Encode(graph);
    ResourceError error;
    auto nav = CCSOLScenarioNavigation::Load("threat", {Engine::Load,Engine::Free}, error);
    Require(nav && nav->World().Ready(), "actual directed NAV loaded");
    auto& a = Join(engine,1,0,150);
    auto& b = Join(engine,2,210,0);
    auto* brush = engine.Reserve(engine.nextEntity,"func_door");
    brush->v.solid = SOLID_BSP;
    bool shut = false;
    int traces = 0, changeLife = 0;
    engine.onTrace = [&](edict_t* skip, TraceResult& tr) {
        Require(skip==actor->edict(), "sight trace skips the actual monster");
        ++traces;
        if (changeLife==4) { deaths.Reset(); return; }
        if (tr.vecEndPos.x < 160) return;
        if (shut) { tr.flFraction=.4f; tr.pHit=brush; }
        if (changeLife==1) a.pev->deadflag=DEAD_DEAD;
        if (changeLife==2) ++a.m_iNumSpawns;
        if (changeLife==3) ++a.edict()->serialnumber;
    };
    int cases = 0, misses = 0;
    auto check = [&](const char* label, bool ok) {
        ++cases;
        if (!ok) ++misses;
        std::cout << (ok ? "PASS " : "FAIL ") << label << '\n';
    };
    Selector selector;
    std::array<CSOLNavBlockedEdge,2> blockedEdges{};
    std::size_t blockedCount=0, nextBlocked=0;
    csol::special::RememberBlockedEdge(blockedEdges,blockedCount,nextBlocked,{1,2});
    csol::special::RememberBlockedEdge(blockedEdges,blockedCount,nextBlocked,{1,2});
    check("failed NAV edge is recorded only once", blockedCount==1 && nextBlocked==1);
    csol::special::RememberBlockedEdge(blockedEdges,blockedCount,nextBlocked,{2,3});
    csol::special::RememberBlockedEdge(blockedEdges,blockedCount,nextBlocked,{3,4});
    check("recovery edge history stays bounded", blockedCount==2 && nextBlocked==1 &&
          blockedEdges[0].from==3 && blockedEdges[1].from==2);
    auto select = [&](float now=10.f) { return selector.SelectTarget(call,nav->World(),{},now); };
    check("nearby survivor", select()==&a);
    selector.Follow(a);
    selector.Hit(b,10,100);
    check("reachable recent damage overcomes current target preference", select()==&b);
    shut=true;
    check("closed sliding door between connected NAV areas", select()==&a);
    brush->v.classname=Engine::String("func_door_rotating");
    check("closed rotating door between connected NAV areas", select()==&a);
    shut=false;
    check("opened door immediately restores preference", select()==&b);
    shut=true; brush->v.classname=Engine::String("zbsbreak");
    check("destructible wall still considered", select()==&b);
    brush->v.classname=Engine::String("func_door");
    Position(b,175,0);
    check("door inside the current NAV area", select()==&a);
    Position(a,165,0);
    check("closed door with no visible alternative keeps a pursuit target", select()==&b);
    Position(a,0,150);
    Position(b,210,0);
    shut=false;
    check("expired damage loses priority", select(14.1f)==&a);
    ++b.m_iNumSpawns;
    check("respawn clears damage credit", select()==&a);
    selector.Hit(b,10,100);
    ++b.edict()->serialnumber;
    check("reused slot clears damage credit", select()==&a);
    selector.Hit(b,10,100);
    Position(b,0,480);
    check("unconnected high damage survivor yields to reachable player", select()==&a);
    Position(b,0,140);
    b.pev->deadflag=DEAD_DEAD; traces=0;
    check("single survivor skips trace", select()==&a && !traces);
    b.pev->deadflag=DEAD_NO;
    Position(a,100,0); Position(b,200,0);
    for (int event=1; event<=3; ++event)
    {
        a.pev->deadflag=DEAD_NO; changeLife=event;
        auto* chosen=select(20);
        check(event==1 ? "prior best dies during later trace" :
              event==2 ? "prior best respawns during later trace" : "prior best slot recycled during later trace",
              chosen==&b);
    }
    changeLife=0; a.pev->deadflag=DEAD_NO;
    Position(a,300,0); Position(b,0,480);
    Join(engine,3,-480,0); Join(engine,4,0,-480);
    Selector cold;
    perf::Reset(true);
    auto searches = [] { return perf::measurements.timers[std::size_t(perf::Timer::Search)].calls; };
    cold.SelectTarget(call,nav->World(),{},21);
    const auto firstSearches = searches();
    check("four players share two cold searches", firstSearches == 2);
    cold.SelectTarget(call,nav->World(),{},22);
    const auto secondSearches = searches();
    check("remaining pair searched on next decision", secondSearches == firstSearches + 2);
    cold.SelectTarget(call,nav->World(),{},23);
    check("warm route pairs reused", searches()==secondSearches);
    perf::Reset(false);
    {
        Selector lost;
        Position(a,300,0);
        for (int slot=2; slot<=4; ++slot) engine.edicts[slot].v.deadflag=DEAD_DEAD;
        lost.Follow(a);
        const Vector start(0,0,0), anchor(-72,0,0);
        auto reset = [&] {
            actor->pev->origin=start;
            lost.recovery_.Placed(anchor);
            lost.recovery_.Walked(start);
            lost.recovery_.Blocked(start,10);
        };
        bool relocated{};
        auto recover = [&](float time) {
            return lost.RecoverPursuit(call,nav->World(),{},a,time,12,32,56,relocated);
        };
        reset();
        lost.barrierY=5;
        check("blocked left shoulder tries the other side", recover(10) && !relocated && actor->pev->origin.y==-12);
        const auto afterStep=actor->pev->origin;
        check("sidesteps do not fire every think", !recover(10.1f) && actor->pev->origin==afterStep);
        reset();
        check("normal path has time to replan", !recover(14) && actor->pev->origin==start);
        check("later backtrack walks towards last supported position", recover(16) && !relocated &&
              actor->pev->origin.x==-12);
        reset();
        lost.recovery_.Walked(Vector(0,80,0));
        check("movement out of the obstruction cancels recovery", !recover(60));
        reset();
        engine.onTrace=[](edict_t*,TraceResult&) {};
        check("visible actor cannot disappear", !recover(28) && actor->pev->origin==start);
        engine.onTrace=[](edict_t*,TraceResult& tr) {
            if (std::abs(tr.vecEndPos.x)<40 && std::abs(tr.vecEndPos.y)<40) tr.flFraction=.3f;
        };
        check("visible destinations rejected", !recover(33) && actor->pev->origin==start);
        engine.onTrace=[](edict_t*,TraceResult& tr) { tr.flFraction=.3f; };
        Position(b,300,-10);
        b.pev->deadflag=DEAD_NO;
        int rays=0;
        engine.onTrace=[&](edict_t*,TraceResult& tr) { if (++rays <= 9) tr.flFraction=.3f; };
        check("second viewer can veto an unseen move", !recover(38) && actor->pev->origin==start);
        b.pev->deadflag=DEAD_DEAD;
        engine.onTrace=[](edict_t*,TraceResult& tr) { tr.flFraction=.3f; };
        Position(a,0,480);
        check("unreachable destination cannot move actor", !recover(43) && actor->pev->origin==start);
        Position(a,300,0);
        lost.barrierX=0;
        check("closed physical route vetoes relocation", !recover(48) && actor->pev->origin==start);
        lost.barrierX=10000;
        const auto lease=pool.Lease(*actor);
        actor->pev->health=471;
        check("offscreen supported move preserves life, health and slot",
              recover(53) && relocated && actor->pev->origin==anchor &&
              actor->pev->health==471 && pool.Lease(*actor)==lease && call.Current()==actor);
    }
    for (int slot=2; slot<=4; ++slot) engine.edicts[slot].v.deadflag=DEAD_NO;
    engine.onTrace=[&](edict_t*,TraceResult&) { deaths.Reset(); };
    changeLife=4;
    check("round or lease cancellation stops selection", cold.SelectTarget(call,nav->World(),{},24)==nullptr);
    engine.onTrace={};
    pool.Shutdown(); map.EndMap(); pool.ForgetMap();
    std::cout << "selection checks=" << cases << " failures=" << misses << '\n';
    sdk_test::failures += misses;
}
}

int main()
{
    try { auto engine=std::make_unique<Engine>(); Cases(*engine); }
    catch(const std::exception& error) { std::cerr << "fixture error " << error.what() << '\n'; return 2; }
    return sdk_test::failures ? 1 : 0;
}
