// SPDX-License-Identifier: GPL-3.0-or-later
#define main team_health_fixture_main
#include "team_health.cpp"
#undef main
#include "../../native/csol/server/scenario/core/scenario_breakable.h"
#include "../../native/csol/server/scenario/core/scenario_navigation.h"
#include "../../native/csol/server/scenario/special/scp682.cpp"

namespace
{
enum class StepCase { Contact, PlayerWall, NoFloor, RefusedWalk, ShortWalk, EarlierObstacle, FarWall };
StepCase scenario;
edict_t* barrier;
edict_t* intervening;
float barrierX;
int walks;
float touchedAt;
constexpr float TraceBias = 1.f / 32.f;

int TraceStep(edict_t* actor, const float* start, const float* end, int, edict_t*, TraceResult* hit)
{
    *hit = {};
    hit->flFraction = 1;
    hit->vecEndPos = Vector(end);
    if (end[2] < start[2] && start[2] >= 0 && end[2] < 0)
    {
        if (scenario != StepCase::NoFloor)
        {
            hit->flFraction = start[2] / (start[2] - end[2]);
            hit->vecEndPos.z = TraceBias;
            hit->vecPlaneNormal.z = 1;
            hit->pHit = &Engine::self->edicts[0];
        }
        return 0;
    }
    if (end[0] <= start[0] || barrier->v.solid == SOLID_NOT) return 0;
    const bool blocked = scenario == StepCase::EarlierObstacle;
    const float plane = barrierX - (blocked ? 2.f : 0.f) - actor->v.maxs.x;
    if (end[0] < plane || start[0] > plane) return 0;
    hit->flFraction = std::max(0.f, (plane - TraceBias - start[0]) / (end[0] - start[0]));
    hit->vecEndPos = Vector(start) + (Vector(end) - Vector(start)) * hit->flFraction;
    hit->vecPlaneNormal.x = -1.f;
    hit->pHit = blocked ? intervening : barrier;
    return 0;
}

void CasesAtWall(Engine& engine, const std::filesystem::path& cstrike)
{
    PrepareEngine(engine, cstrike);
    g_engfuncs.pfnMakeVectors = [](const float* angles) {
        AngleVectors(angles, gpGlobals->v_forward, gpGlobals->v_right, gpGlobals->v_up);
    };
    std::ifstream navFile(cstrike / "maps/zs_trace.nav", std::ios::binary);
    engine.files["maps/zs_trace.nav"] = {std::istreambuf_iterator<char>(navFile), {}};
    g_pGameRules = InstallGameRules();
    CSOLScenarioSdkScope scope;
    auto access = scope.EntityAccess();
    auto runtime = CSOL_ScenarioRuntimeForAccess(access.get());
    auto* rules = dynamic_cast<CHalfLifeMultiplay*>(g_pGameRules);
    Require(rules && runtime && runtime->session, "active scenario rules");
    rules->m_bGameStarted = TRUE;
    rules->m_bFreezePeriod = FALSE;
    auto& session = *runtime->session;
    auto deaths = std::make_shared<CCSOLScenarioDeathServices>(runtime);
    auto services = std::make_shared<CCSOLScenarioMonsterServices>(runtime, runtime->session, deaths);
    runtime->gameplay = std::make_shared<CCSOLScenarioGameplay>(session, *deaths, *services, *services, 113);
    runtime->gameplay->m_active = true;
    session.Map().m_state = CSOLScenarioMapState::RoundActive;
    csol::scenario::ResourceError error;
    session.m_navigation = CCSOLScenarioNavigation::Load("zs_trace", {Engine::Load,Engine::Free}, error);
    Require(session.m_navigation && session.m_navigation->World().Ready(), "map navigation loaded");
    auto& pool = session.Monsters();
    Require(pool.BindEntityAccess(access) && pool.Initialize(), "managed monster pool");
    CSOL_PrecacheScp682(access);
    auto& player = Join(engine, 1);
    player.pev->origin = {900,0,36};
    player.pev->mins.z = -36;
    player.pev->maxspeed = 208;
    intervening = engine.Reserve(engine.nextEntity, "func_wall");
    intervening->v.solid = SOLID_BSP;
    auto* wallEd = engine.Reserve(engine.nextEntity, "zbsbreak");
    auto* wall = GetClassPtr<CCSEntity>(reinterpret_cast<CCSOLScenarioBreakable*>(&wallEd->v));
    wall->pev->model = Engine::String("*205");
    wall->pev->health = 1;
    wall->Spawn();
    barrier = wallEd;
    g_engfuncs.pfnTraceMonsterHull = TraceStep;
    g_engfuncs.pfnWalkMove = [](edict_t* ent, float yaw, float length, int)
    {
        ++walks;
        if (scenario == StepCase::RefusedWalk) return 0;
        if (scenario == StepCase::ShortWalk) length *= .5f;
        ent->v.origin.x += std::cos(yaw * 3.14159265f / 180.f) * length;
        ent->v.origin.y += std::sin(yaw * 3.14159265f / 180.f) * length;
        return 1;
    };

    auto trial = [&](StepCase kind, const char* label)
    {
        scenario = kind;
        KeyValueData data{};
        data.szKeyName = const_cast<char*>("hmdmgratio");
        data.szValue = const_cast<char*>(kind == StepCase::PlayerWall ? "1" : "0");
        wall->KeyValue(&data);
        wall->Restart();
        Check(wallEd->v.solid == SOLID_BSP, "each round starts with the original wall");
        auto* self = static_cast<CCSOLScenarioMonster*>(CBaseEntity::Instance(Engine::Create(Engine::String("monster_scp682"))));
        self->Spawn();
        auto* ai = dynamic_cast<ReptileBehavior*>(self->Behavior());
        Require(ai && self->Classify() == 17, "actual managed SCP-682");
        self->pev->angles.y = 0;
        Vector lo, hi;
        Hull(0,lo,hi);
        UTIL_SetSize(self->pev,lo,hi);
        self->pev->origin = {0,0,TraceBias};
        self->pev->flags |= FL_ONGROUND;
        self->pev->groundentity = &engine.edicts[0];
        const float time = engine.globals.time;
        ai->Start(*self,time);
        ai->target_ = &player;
        ai->targetLife_ = player.m_iNumSpawns;
        ai->nextTarget_ = time + 1;
        ai->speed_ = 208.f * .85f;
        // A straight active waypoint isolates the final movement sweep from path search.
        ai->door_.emplace();
        ai->door_->around[0] = {200,0,TraceBias};
        ai->door_->waypoint = 0;
        barrierX = hi.x + (kind == StepCase::FarWall ? 45.f : 7.f);
        walks = 0;
        touchedAt = -1;
        int effects = 0;
        engine.onSound = [&](edict_t* ed, const char*) {
            if (ed == wallEd) { touchedAt = self->pev->origin.x; ++effects; }
        };
        CSOLMonsterSpawnCall call(session.Map(),pool,runtime->gameplay->Deaths().Requests(),*self,ai);
        ai->Move(call,*session.m_navigation,time,.075f);
        std::printf("%s feet=%.3f contact=%.3f effects=%d solid=%d walks=%d\n",label,self->pev->origin.x,touchedAt,effects,wallEd->v.solid,walks);
        if (kind == StepCase::Contact)
        {
            Check(wallEd->v.solid == SOLID_NOT && !wall->m_pfnTouch && wallEd->v.deadflag == DEAD_DEAD,
                  "native Touch reaches the original Die branch");
            Check(effects == 1 && std::abs(touchedAt - (7.f - TraceBias)) < .001f, "one break at actual contact");
        }
        else
        {
            Check(wallEd->v.solid == SOLID_BSP && effects == 0, label);
            if (kind == StepCase::NoFloor || kind == StepCase::RefusedWalk)
                Check(self->pev->origin.x == 0, "unsuccessful step leaves the actor at the start");
        }
        engine.onSound = {};
        Require(pool.Free(*self), "release managed entity");
        engine.globals.time += 1;
    };
    trial(StepCase::Contact,"physical contact");
    trial(StepCase::PlayerWall,"player damage only");
    trial(StepCase::NoFloor,"no support at contact");
    trial(StepCase::RefusedWalk,"engine refused actual step");
    trial(StepCase::ShortWalk,"actual landing stopped short of the wall");
    trial(StepCase::EarlierObstacle,"intervening solid");
    trial(StepCase::FarWall,"wall outside the stride");
    trial(StepCase::Contact,"original round restart");
    Require(pool.Shutdown(),"release monster pool");
    runtime->gameplay.reset();
}
}

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    try {
        auto engine = std::make_unique<Engine>();
        CasesAtWall(*engine, argv[1]);
        engine->Clear();
    } catch (const std::exception& error) {
        std::fprintf(stderr,"%s\n",error.what());
        return 2;
    }
    std::printf("touch barrier failures=%d\n",sdk_test::failures);
    return sdk_test::failures ? 1 : 0;
}
