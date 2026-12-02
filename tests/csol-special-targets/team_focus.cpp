// SPDX-License-Identifier: GPL-3.0-or-later
#define main team_health_fixture_main
#include "team_health.cpp"
#undef main
#include "../csol-scenario-navigation-loader/support.hpp"
#include "../../native/csol/server/scenario/core/scenario_navigation.h"
#include "../../native/csol/server/scenario/monsters/scenario_monster_damage.h"

namespace
{
void FocusFire(Engine& engine, const std::filesystem::path& cstrike)
{
    PrepareEngine(engine, cstrike);
    g_pGameRules = InstallGameRules();
    CSOLScenarioSdkScope scope;
    const auto access = scope.EntityAccess();
    const auto runtime = CSOL_ScenarioRuntimeForAccess(access.get());
    Require(runtime && runtime->session, "scenario rules installed");
    auto* rules = dynamic_cast<CHalfLifeMultiplay*>(g_pGameRules);
    Require(rules != nullptr, "multiplayer rules");
    rules->m_bGameStarted = TRUE;
    rules->m_bFreezePeriod = FALSE;
    auto& session = *runtime->session;
    auto deaths = std::make_shared<CCSOLScenarioDeathServices>(runtime);
    auto services = std::make_shared<CCSOLScenarioMonsterServices>(runtime, runtime->session, deaths);
    runtime->gameplay = std::make_shared<CCSOLScenarioGameplay>(session, *deaths, *services, *services, 113);
    runtime->gameplay->m_active = true;
    runtime->monsterDamageServices = std::make_shared<CCSOLScenarioDamageServices>(runtime);
    session.Map().m_state = CSOLScenarioMapState::RoundActive;
    session.m_difficulty.difficulty_ = 1;
    auto& pool = session.Monsters();
    Require(pool.BindEntityAccess(access) && pool.Initialize(), "native pool ready");
    CSOL_PrecacheScp682(access);

    csol::scenario::NavigationFile graph;
    graph.areas = {nav_loader_test::Area(1, 0, 0, 0, 500)};
    engine.files["maps/focus.nav"] = nav_loader_test::Encode(graph);
    csol::scenario::ResourceError error;
    session.m_navigation = CCSOLScenarioNavigation::Load("focus", {Engine::Load, Engine::Free}, error);
    Require(session.m_navigation && session.m_navigation->World().Ready(), "shared reachable ground area");

    auto& first = Join(engine, 1);
    auto& second = Join(engine, 32);
    auto place = [](CBasePlayer& player, const Vector& point)
    {
        UTIL_SetSize(player.pev, VEC_HULL_MIN, VEC_HULL_MAX);
        UTIL_SetOrigin(player.pev, point);
        player.SetObjectCollisionBox();
    };
    place(first, Vector(220,40,36));
    place(second, Vector(221,50,36));
    auto spawn = [&]() -> CCSOLScenarioMonster&
    {
        auto* ed = Engine::Create(Engine::String("monster_scp682"));
        auto* actor = dynamic_cast<CCSOLScenarioMonster*>(CBaseEntity::Instance(ed));
        Require(actor != nullptr, "exported SCP-682 entity");
        actor->Spawn();
        Require(pool.At(pool.SpecialSlot(CSOLSpecialKind::Scp682)) == actor && actor->pev->max_health == 12500,
                "two players contribute to spawn health");
        UTIL_SetOrigin(actor->pev, Vector(20,40,0));
        return *actor;
    };
    auto health = [](CCSOLScenarioMonster& actor, float expected, const char* label)
    {
        std::printf("%s hp=%.2f expected=%.2f\n", label, double(actor.pev->health), double(expected));
        Check(std::abs(actor.pev->health - expected) < .03f, label);
    };
    auto shoot = [](CCSOLScenarioMonster& actor, CBasePlayer& player, float amount)
    {
        Require(actor.TakeDamage(player.pev, player.pev, amount, DMG_BULLET), "native player damage accepted");
    };
    gpGlobals->time = 100.f;
    auto& actor = spawn();
    auto* ai = dynamic_cast<csol::special::Combat*>(actor.Behavior());
    Require(ai != nullptr, "installed special combat");
    const auto floorForPlacement = engine.onTrace;
    engine.onTrace = [](edict_t*, TraceResult&) {};
    auto update = [&](float now, int expected)
    {
        gpGlobals->time = now;
        actor.Think();
        auto* target = ai->target_.Get<CBasePlayer>();
        int slot = target ? target->entindex() : 0;
        std::printf("think t=%.2f target=%d expected=%d\n", double(now), slot, expected);
        Check(slot == expected, "AI selected the expected living attacker");
    };

    update(100.f, 1);
    shoot(actor, first, 250.f);
    shoot(actor, second, 1000.f);
    health(actor, 11250.f, "simultaneous sub-threshold hits");
    Check(ai->RecentDamage(first,1,100.f) == 250.f && ai->RecentDamage(second,32,100.f) == 1000.f,
          "actual dealt damage attributed to each attacker");
    update(101.f, 32);
    health(actor, 11375.f, "one second of team suppression");
    second.pev->deadflag = DEAD_DEAD;
    second.pev->health = 0;
    update(101.5f, 1);
    second.pev->deadflag = DEAD_NO;
    second.pev->health = 100;
    ++second.m_iNumSpawns;
    update(102.f, 1);
    Check(ai->RecentDamage(second,32,102.f) == 0, "respawn clears only that player's old threat");
    health(actor, 11500.f, "suppression survives the attacker's respawn");
    update(103.f, 1);
    health(actor, 11687.5f, "ordinary regeneration after the 2.5 second boundary");
    Require(pool.Free(actor), "release first life");

    gpGlobals->time = 110.f;
    engine.onTrace = floorForPlacement;
    auto& control = spawn();
    engine.onTrace = [](edict_t*, TraceResult&) {};
    shoot(control,second,1000.f);
    health(control, 11500.f, "single shooter below threshold");
    gpGlobals->time = 111.f;
    control.Think();
    health(control,11750.f,"fresh entity heals an unsuppressed 250 in one second");
    Require(pool.Free(control) && pool.Shutdown(), "release final life");
    runtime->gameplay.reset();
}
}

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    try
    {
        auto engine = std::make_unique<Engine>();
        FocusFire(*engine, argv[1]);
        engine->Clear();
    }
    catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 2; }
    std::cout << "team focus failures=" << sdk_test::failures << '\n';
    return sdk_test::failures ? 1 : 0;
}
