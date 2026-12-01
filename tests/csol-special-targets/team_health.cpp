// SPDX-License-Identifier: GPL-3.0-or-later
#include "../csol-scenario-rules-session/sdk_engine.hpp"
#include "../../native/csol/server/scenario/core/scenario_death_services.h"
#include "../../native/csol/server/scenario/core/scenario_gameplay.h"
#include "../../native/csol/server/scenario/core/scenario_runtime.h"
#include "../../native/csol/server/scenario/monsters/scenario_monster_services.h"
#include "../../native/csol/server/scenario/special/scp682.h"
#include "../../native/csol/server/scenario/special/special_combat.h"
#include <cmath>
#include <filesystem>
#include <fstream>

extern float (*g_pBoneTransform)[MAXSTUDIOBONES][3][4];
namespace
{
using sdk_test::Check;
using sdk_test::Engine;
using sdk_test::Require;

// Load the same model and sounds as the server. Only floor traces and studio
// transforms are supplied by the fixture. Each health read follows real Spawn.
void PrepareEngine(Engine& engine, const std::filesystem::path& cstrike)
{
    const auto read = [&](const std::filesystem::path& path)
    {
        std::ifstream file(cstrike / path, std::ios::binary);
        Require(bool(file), "SCP-682 server resource exists");
        engine.files[path.generic_string()] = {std::istreambuf_iterator<char>(file), {}};
    };
    read("models/scp682/scp682.mdl");
    for (const auto& sound : std::filesystem::directory_iterator(cstrike / "sound/scp682"))
        if (sound.is_regular_file()) read(std::filesystem::relative(sound.path(), cstrike));

    engine.globals.maxClients = 32;
    engine.nextEntity = engine.globals.maxClients + 1;
    engine.Prepare("2");
    g_engfuncs.pfnGetModelPtr = [](edict_t*) -> void* { return nullptr; };
    g_engfuncs.pfnTraceMonsterHull = [](edict_t*, const float*, const float* end, int, edict_t*, TraceResult* hit)
    {
        *hit = {};
        hit->flFraction = 1;
        hit->vecEndPos = Vector(end);
        return 0;
    };
    engine.onTrace = [&](edict_t*, TraceResult& hit)
    {
        hit.flFraction = .1f;
        hit.vecEndPos.z = 0;
        hit.vecPlaneNormal.z = 1;
        hit.pHit = &engine.edicts[0];
    };
    engine.edicts[0].v.solid = SOLID_BSP;
    static float bones[MAXSTUDIOBONES][3][4]{};
    for (auto& bone : bones)
        for (int axis = 0; axis < 3; ++axis) bone[axis][axis] = 1;
    g_pBoneTransform = &bones;
    g_engfuncs.pfnGetBonePosition = [](const edict_t*, int, float*, float*) {};
    g_engfuncs.pfnGetAttachment = [](const edict_t* entity, int, float* origin, float*)
    { entity->v.origin.CopyToArray(origin); };
    g_engfuncs.pfnVecToYaw = [](const float* delta) { return std::atan2(delta[1], delta[0]) * (180.f/3.14159265f); };
}

CBasePlayer& Join(Engine& engine, int slot)
{
    auto* ed = engine.Reserve(slot, "player");
    auto& player = *GetClassPtr<CCSPlayer>(reinterpret_cast<CBasePlayer*>(&ed->v));
    player.pev->flags = FL_CLIENT;
    player.pev->health = 100;
    player.pev->deadflag = DEAD_NO;
    player.m_iJoiningState = JOINED;
    player.m_iTeam = CT;
    player.m_iNumSpawns = 1;
    player.has_disconnected = false;
    return player;
}

void Cases(Engine& engine)
{
    g_pGameRules = InstallGameRules();
    CSOLScenarioSdkScope scope;
    const auto access = scope.EntityAccess();
    const auto runtime = CSOL_ScenarioRuntimeForAccess(access.get());
    Require(scope.Scenario() && runtime && runtime->session, "real scenario rules installed");
    auto* rules = dynamic_cast<CHalfLifeMultiplay*>(g_pGameRules);
    Require(rules != nullptr, "scenario multiplayer rules");
    rules->m_bGameStarted = TRUE;
    rules->m_bFreezePeriod = FALSE;

    auto& session = *runtime->session;
    auto deaths = std::make_shared<CCSOLScenarioDeathServices>(runtime);
    auto services = std::make_shared<CCSOLScenarioMonsterServices>(runtime, runtime->session, deaths);
    runtime->gameplay = std::make_shared<CCSOLScenarioGameplay>(session, *deaths, *services, *services, 113);
    runtime->gameplay->m_active = true;
    session.Map().m_state = CSOLScenarioMapState::RoundActive;
    auto& pool = session.Monsters();
    Require(pool.BindEntityAccess(access) && pool.Initialize(), "native entity pool initialized");
    CSOL_PrecacheScp682(access);
    Require(CSOL_Scp682Ready(), "production model precache");

    auto& first = Join(engine, 1);
    auto& teammate = Join(engine, 32);
    auto& extra = Join(engine, 3);
    extra.pev->flags |= FL_FAKECLIENT;
    auto spawn = [&]() -> CCSOLScenarioMonster&
    {
        auto* ed = Engine::Create(Engine::String("monster_scp682"));
        auto* monster = dynamic_cast<CCSOLScenarioMonster*>(CBaseEntity::Instance(ed));
        Require(monster != nullptr, "production entity export");
        monster->Spawn();
        Require(pool.At(pool.SpecialSlot(CSOLSpecialKind::Scp682)) == monster &&
            monster->pev->takedamage == DAMAGE_AIM, "Spawn completed and armed the special");
        return *monster;
    };
    auto expect = [&](const char* name, float expected)
    {
        auto& m = spawn();
        std::printf("%s actual=%.2f expected=%.2f\n", name, double(m.pev->max_health), double(expected));
        Check(std::abs(m.pev->health - expected) < .01f && m.pev->health == m.pev->max_health, name);
        Require(pool.Free(m), "release the measured spawn");
    };

    session.m_difficulty.difficulty_ = 1;
    teammate.m_iTeam = SPECTATOR;
    expect("one playing human plus spectators and bot", 10000);
    teammate.m_iTeam = CT;
    expect("two alive including slot 32", 12500);
    teammate.pev->deadflag = DEAD_DEAD;
    teammate.pev->health = 0;
    expect("one dead teammate awaiting respawn", 12500);
    teammate.pev->deadflag = DEAD_RESPAWNABLE;
    teammate.pev->health = 1;
    teammate.m_afPhysicsFlags |= PFLAG_OBSERVER;
    Check(!csol::special::Survivor(&teammate) && csol::special::Survivor(&first), "only living humans may be targeted");
    session.m_difficulty.difficulty_ = 4;
    expect("teammate in death camera difficulty 4", 15500);
    session.m_difficulty.difficulty_ = 7;
    expect("teammate in death camera difficulty 7", 18500);
    teammate.has_disconnected = true;
    expect("teammate disconnected", 16000);
    teammate.has_disconnected = false;
    teammate.pev->flags |= FL_PROXY;
    expect("proxy excluded", 16000);
    teammate.pev->flags = FL_CLIENT;
    teammate.m_iJoiningState = SHOWTEAMSELECT;
    expect("team selection excluded", 16000);
    teammate.m_iJoiningState = JOINED;
    teammate.pev->flags |= FL_DORMANT;
    expect("dormant client excluded", 16000);
    teammate.pev->flags = FL_CLIENT | FL_KILLME;
    expect("retired client excluded", 16000);
    teammate.pev->flags = FL_CLIENT | FL_SPECTATOR;
    expect("spectator flag excluded", 16000);
    teammate.pev->flags = FL_CLIENT;
    auto& current = spawn();
    current.pev->health = 600;
    teammate.m_iTeam = SPECTATOR;
    current.Spawn();
    Check(std::abs(current.pev->max_health - 18500) < .01f && current.pev->health == 600,
        "team change and duplicate Spawn keep the existing monster life");
    Require(pool.Free(current), "release final spawn");
    Require(pool.Shutdown(), "release native pool");
    runtime->gameplay.reset();
}
}
int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    try
    {
        auto engine = std::make_unique<Engine>();
        PrepareEngine(*engine, argv[1]);
        Cases(*engine);
        engine->Clear();
    }
    catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); return 2; }
    std::printf("health regression failures=%d\n", sdk_test::failures);
    return sdk_test::failures ? 1 : 0;
}
