// SPDX-License-Identifier: GPL-3.0-or-later
#define main team_health_fixture_main
#include "team_health.cpp"
#undef main
#include "../../native/csol/server/scenario/core/scenario_navigation.h"
#include "../../native/csol/server/scenario/special/scp682.cpp"

namespace
{
void MemoryCases(Engine& engine, const std::filesystem::path& cstrike)
{
    PrepareEngine(engine, cstrike);
    auto path = cstrike / "maps/zs_trace.nav";
    std::ifstream input(path, std::ios::binary);
    Require(bool(input), "original NAV available");
    engine.files["maps/zs_trace.nav"] = {std::istreambuf_iterator<char>(input), {}};
    g_pGameRules = InstallGameRules();
    CSOLScenarioSdkScope scope;
    auto access = scope.EntityAccess();
    auto runtime = CSOL_ScenarioRuntimeForAccess(access.get());
    auto* rules = dynamic_cast<CHalfLifeMultiplay*>(g_pGameRules);
    Require(rules && runtime && runtime->session, "scenario rules installed");
    rules->m_bGameStarted = TRUE;
    rules->m_bFreezePeriod = FALSE;
    auto& session = *runtime->session;
    auto deaths = std::make_shared<CCSOLScenarioDeathServices>(runtime);
    auto services = std::make_shared<CCSOLScenarioMonsterServices>(runtime, runtime->session, deaths);
    runtime->gameplay = std::make_shared<CCSOLScenarioGameplay>(session, *deaths, *services, *services, 113);
    runtime->gameplay->m_active = true;
    session.Map().m_state = CSOLScenarioMapState::RoundActive;
    csol::scenario::ResourceError error;
    session.m_navigation = CCSOLScenarioNavigation::Load("zs_trace", {Engine::Load, Engine::Free}, error);
    Require(session.m_navigation && session.m_navigation->World().Ready(), "original navigation loaded");
    auto& pool = session.Monsters();
    Require(pool.BindEntityAccess(access) && pool.Initialize(), "managed special slot");
    CSOL_PrecacheScp682(access);
    auto& target = Join(engine, 1);
    UTIL_SetSize(target.pev, VEC_HULL_MIN, VEC_HULL_MAX);
    UTIL_SetOrigin(target.pev, Vector(825, -2400, 36));
    target.SetObjectCollisionBox();
    auto* monster = static_cast<CCSOLScenarioMonster*>(CBaseEntity::Instance(Engine::Create(Engine::String("monster_scp682"))));
    monster->Spawn();
    auto* ai = dynamic_cast<ReptileBehavior*>(monster->Behavior());
    Require(ai != nullptr, "native SCP-682");
    CSOLMonsterSpawnCall call(session.Map(), pool, runtime->gameplay->Deaths().Requests(), *monster, ai);
    ai->target_ = &target;
    ai->targetLife_ = target.m_iNumSpawns;
    const auto& world = session.m_navigation->World();
    const Vector feet(-106, -901.54f, .03125f), goal(825, -2400, .03125f);
    UTIL_SetOrigin(monster->pev, feet);

    auto* door = engine.Reserve(engine.nextEntity, "func_door");
    door->v.solid = SOLID_BSP;
    auto build = [&] {
        ai->door_.reset();
        std::srand(17);
        // Area lookup uses the original NAV. These probes see only flat floors.
        engine.onTrace = [&](edict_t*, TraceResult& tr) {
            tr.flFraction = .25f;
            tr.vecEndPos.z = 0;
            tr.vecPlaneNormal.z = 1;
            tr.pHit = &engine.edicts[0];
        };
        Require(ai->path_.Build(call, world, feet, goal, false, {}, false) && ai->path_.ReachesGoal(),
                "short route available with no remembered crossings");
    };
    auto shut = [&](edict_t*, TraceResult& tr) {
        // The far side of this point probe falls inside the closed third door.
        if (624.f <= tr.vecEndPos.x && tr.vecEndPos.x <= 650.f && tr.vecEndPos.y < -2326.f)
        {
            tr.flFraction = .5f;
            tr.pHit = door;
        }
    };
    build();
    engine.onTrace = shut;
    Check(ai->FindGoalDoor(call, world, goal) && ai->door_ &&
          ai->door_->edge.from == 1708 && ai->door_->edge.to == 1711, "identify a closed door on the route to the player");
    Require(ai->door_.has_value(), "remembered doorway");
    for (unsigned i = 1; i <= 4; ++i)
        csol::special::RememberBlockedEdge(ai->blocked_, ai->blockedCount_, ai->nextEdge_, {i,i+1});
    csol::special::PursuitExclusions scratch;
    auto blocked = ai->Exclusions(scratch);
    Require(blocked.size() == 5, "door and all four recent failures reach the search");
    for (unsigned i = 0; i < 4; ++i)
        Check(blocked[i].from == i+1 && blocked[i].to == i+2, "each temporary failure preserved");
    Check(blocked.back().from == 1708 && blocked.back().to == 1711, "door preserved during ring rollover");
    engine.onTrace = [](edict_t*, TraceResult&) {};
    Check(ai->DoorChanged(call, world, feet) && !ai->door_ && ai->Exclusions(scratch).size() == 4,
          "opening the door removes just its own exclusion");
    ai->blockedCount_ = ai->nextEdge_ = 0;
    build();
    engine.onTrace = [](edict_t*, TraceResult&) {};
    Check(!ai->FindGoalDoor(call, world, goal) && !ai->door_, "open route remains usable");
    door->v.classname = Engine::String("func_wall");
    engine.onTrace = shut;
    Check(!ai->FindGoalDoor(call, world, goal), "ordinary wall does not become a remembered door");
    door->v.classname = Engine::String("func_door");
    UTIL_SetOrigin(monster->pev, feet - Vector(0,0,192));
    int traces{};
    engine.onTrace = [&](edict_t*, TraceResult&) { ++traces; };
    Check(!ai->FindGoalDoor(call, world, goal) && traces == 0, "lower floor uses its local route");
    UTIL_SetOrigin(monster->pev, feet);
    engine.onTrace = [&](edict_t* e, TraceResult& tr) { shut(e,tr); ++target.m_iNumSpawns; };
    Check(!ai->FindGoalDoor(call,world,goal) && !ai->door_, "a new target life cancels the observation");
    Require(pool.Free(*monster) && pool.Shutdown(), "release native slot");
    runtime->gameplay.reset();
}
}

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    try
    {
        auto engine = std::make_unique<Engine>();
        MemoryCases(*engine, argv[1]);
        engine->Clear();
    }
    catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 2; }
    std::cout << "route memory failures=" << sdk_test::failures << '\n';
    return sdk_test::failures ? 1 : 0;
}
