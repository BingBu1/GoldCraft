// SPDX-License-Identifier: GPL-3.0-or-later
#include "../csol-scenario-monster-skills/trap_fixture.hpp"
#include "../../native/csol/server/scenario/core/scenario_death_services.h"
#include "../../native/csol/server/scenario/monsters/scenario_monster_services.h"
#include "../../native/csol/server/scenario/special/siren_model.cpp"
#include "../../native/csol/server/scenario/special/siren_head.cpp"
#include <filesystem>
#include <fstream>
#include <utility>

namespace
{
using sdk_test::Check;
using sdk_test::Engine;
using sdk_test::Require;
namespace shock = csol::siren_shock;

struct Packet
{
    int destination{}, slot{};
    std::vector<std::uint32_t> words;
};
std::vector<Packet> impacts;
int privateId{}, worldId{}, worldWaves{};
bool capturing{};
bool evadeNextDamageRoll{};

float SampleRandom(float low, float high)
{
    // Scenario dodge treats equality as an evade, even with an empty loadout.
    if (low == 0.f && high == 100.f && std::exchange(evadeNextDamageRoll, false))
        return low;
    return low + (high - low) * .5f;
}

void ObserveMessages()
{
    privateId = REG_USER_MSG(shock::Message, sizeof(shock::Wire));
    worldId = REG_USER_MSG(wave::Message, wave::MessageBytes);
    g_engfuncs.pfnMessageBegin = [](int destination, int id, const float*, edict_t* target)
    {
        capturing = id == privateId;
        if (capturing) impacts.push_back({destination, Engine::Index(target), {}});
        if (id == worldId)
        {
            Check(destination == MSG_PAS, "world wave reaches the audible area");
            ++worldWaves;
        }
    };
    g_engfuncs.pfnWriteLong = [](int word)
    {
        if (capturing) impacts.back().words.push_back(std::bit_cast<std::uint32_t>(word));
    };
    g_engfuncs.pfnMessageEnd = [] { capturing = false; };
}

// A solid panel spans x=200, y=[55,95]. Its two edges leave visible
// positions in front of the same caster. Both world and victim rays use it.
void TracePanel(const float* start, const float* end, int, edict_t*, TraceResult* tr)
{
    *tr = {};
    tr->flFraction = 1;
    tr->vecEndPos = Vector(end);
    if (start[0] >= 200 || end[0] <= 200) return;
    const float fraction = (200 - start[0]) / (end[0] - start[0]);
    const Vector point = Vector(start) + (Vector(end) - Vector(start)) * fraction;
    if (point.y < 55 || point.y > 95) return;
    tr->flFraction = fraction;
    tr->vecEndPos = point;
    tr->pHit = &Engine::self->edicts[0];
    tr->vecPlaneNormal.x = -1;
}

void Position(CBasePlayer& player, const Vector& centre)
{
    player.pev->origin = centre;
    player.pev->mins = {-16,-16,-36};
    player.pev->maxs = {16,16,36};
    player.pev->absmin = centre + player.pev->mins;
    player.pev->absmax = centre + player.pev->maxs;
}

void Run(Engine& engine, const std::filesystem::path& game)
{
    engine.globals.maxClients = 32;
    engine.nextEntity = 33;
    engine.files = trap_test::Resources(0);
    engine.Prepare("2");
    LinkUserMessages();
    g_engfuncs.pfnGetModelPtr = [](edict_t*) -> void* { return nullptr; };
    g_engfuncs.pfnGetAttachment = [](const edict_t* actor, int side, float* origin, float*)
    {
        const auto horn = actor->v.origin + Vector(0, side ? 37.f : -37.f, wave::SourceHeight);
        horn.CopyToArray(origin);
    };
    g_engfuncs.pfnTraceLine = TracePanel;
    g_engfuncs.pfnRandomFloat = SampleRandom;
    g_pGameRules = InstallGameRules();
    CSOLScenarioSdkScope scope;
    auto runtime = CSOL_ScenarioRuntimeForAccess(scope.EntityAccess().get());
    Require(scope.Current() && runtime && runtime->session, "actual scenario runtime");
    auto& session = *runtime->session;
    const bool loaded = session.Precache(csol::scenario::RulesProfile::StandardVer2,
        "map_session_test", 1, CSOLScenarioResourceScope::Selection);
    if (!loaded) std::cerr << session.Error().path << ' ' << session.Error().detail.message << '\n';
    Require(loaded, "selection tables loaded");
    for (const auto* classname : {"playerspawn", "zombiespawn", "zbstrigger"})
        for (int id : {1,2,30})
        {
            if (id != 1 && std::strcmp(classname, "zbstrigger")) continue;
            auto* ed = Engine::Create(Engine::String(classname));
            auto* entity = CBaseEntity::Instance(ed);
            if (auto* spawn = dynamic_cast<CCSOLPlayerSpawn*>(entity)) { spawn->m_iId = 1; spawn->m_iTeam = 2; }
            if (auto* spawn = dynamic_cast<CCSOLMonsterSpawn*>(entity))
            { spawn->m_iId = 7; spawn->m_iTeam = 1; spawn->m_iMaxSpawn = 1000; }
            if (auto* trigger = dynamic_cast<CCSOLScenarioTrigger*>(entity))
            { trigger->m_iId = id; ed->v.model = Engine::String("*1"); }
            Require(engine.api.pfnSpawn(ed) == 0, "native map marker");
        }
    Require(session.Activate(), "map and equipment tables active");
    auto& pool = session.Monsters();
    Require(pool.Initialize(), "native monster pool");
    trap_test::Waves events;
    Require(session.Map().BeginRound(0, 10, 0, events), "active round");
    runtime->players = std::make_shared<CCSOLScenarioPlayerRuntime>(runtime->session);
    Require(runtime->players->Activate(), "player authority active");
    auto deaths = std::make_shared<CCSOLScenarioDeathServices>(runtime);
    auto services = std::make_shared<CCSOLScenarioMonsterServices>(runtime, runtime->session, deaths);
    runtime->gameplay = std::make_shared<CCSOLScenarioGameplay>(session, *deaths, *services, *services, 113);
    runtime->gameplay->m_active = true;
    auto* rules = dynamic_cast<CHalfLifeMultiplay*>(g_pGameRules);
    Require(rules != nullptr, "multiplayer rules");
    rules->m_bGameStarted = TRUE;
    rules->m_bFreezePeriod = FALSE;

    ObserveMessages();
    csol::siren::ModelData model;
    bool horns{};
    std::ifstream file(game / csol::siren::Model, std::ios::binary);
    const std::vector<byte> mdl{std::istreambuf_iterator<char>(file), {}};
    Require(csol::siren::Read(mdl.data(), static_cast<int>(mdl.size()), model, horns) && horns,
        "shipping model supplies the wave release and sound frames");
    model.shockMessage = privateId;
    model.waveMessage = worldId;
    model.shockSound = std::filesystem::is_regular_file(game / shock::RingFile);
    Require(model.shockSound, "ringing sound exists");
    auto* actor = dynamic_cast<CCSOLScenarioMonster*>(
        CBaseEntity::Instance(Engine::Create(Engine::String("monster_siren_head"))));
    Require(actor && pool.AttachSpecial(CSOLSpecialKind::SirenHead, *actor, SirenType), "managed special slot");
    auto behavior = std::make_unique<SirenBehavior>(runtime, model);
    auto* ai = behavior.get();
    Require(actor->InstallBehavior(std::move(behavior)), "install native siren behavior");
    actor->pev->health = actor->pev->max_health = 12000;
    actor->pev->team = TERRORIST;
    actor->pev->flags = FL_MONSTER;

    constexpr std::array slots{1, 2, 3, 4, 32};
    std::array<CBasePlayer*, slots.size()> players{};
    for (std::size_t i = 0; i < slots.size(); ++i)
    {
        auto* ed = engine.Reserve(slots[i], "player");
        auto* player = GetClassPtr<CCSPlayer>(reinterpret_cast<CBasePlayer*>(&ed->v));
        ed->v.flags = FL_CLIENT;
        ed->v.health = 1000;
        ed->v.maxspeed = 250;
        ed->v.takedamage = DAMAGE_AIM;
        player->m_iJoiningState = JOINED;
        player->m_iTeam = CT;
        player->has_disconnected = false;
        player->m_bJustConnected = false;
        player->m_iNumSpawns = 1;
        CSOLScenarioPlayerProfile profile;
        profile.equipment.classModsComplete = true;
        Require(runtime->players->SetProfile(*player, std::move(profile)), "separate live player registration");
        Require(session.EquipmentState()->BindPlayer(*player, 0, {}), "receiver has an active damage loadout");
        Require(Survivor(player), "each receiver is alive and joined");
        players[i] = player;
    }
    const Vector closePoint(300,0,36), distantPoint(710,-50,36), covered(400,150,36);
    const Vector behind(-300,0,36), outside(1000,0,36);
    const auto& clip = model.clips[csol::siren::Shockwave];
    for (int trial = 0; trial < 3; ++trial)
    {
        const bool dodgeFirst = trial == 2;
        evadeNextDamageRoll = dodgeFirst;
        const std::array locations = trial != 1 ? std::array{closePoint, covered, outside, behind, distantPoint} :
                                                  std::array{covered, distantPoint, behind, outside, closePoint};
        impacts.clear();
        worldWaves = 0;
        const float start = 100.f + 20.f * trial;
        engine.globals.time = start;
        for (std::size_t i = 0; i < players.size(); ++i)
        {
            Position(*players[i], locations[i]);
            players[i]->pev->health = 1000;
        }
        if (trial == 1)
        {
            const EHANDLE lastSlot(players.back());
            const auto before = runtime->players->MonsterSkillLife(lastSlot);
            Require(before && runtime->players->ResetMonsterSkillState(lastSlot), "reset the last slot between casts");
            const auto after = runtime->players->MonsterSkillLife(lastSlot);
            Require(after && after->first == before->first && after->second != before->second,
                "slot 32 keeps its connection and has a new life token");
        }
        CSOLMonsterSpawnCall cast(session.Map(), pool, runtime->gameplay->Deaths().Requests(), *actor, ai);
        Require(cast.Current() == actor && csol::special::Playable(runtime), "combat round owns the caster");
        ai->Begin(*actor, csol::siren::Shockwave, start);
        engine.globals.time = start + (clip.strike - .5f) / clip.fps;
        actor->BehaviorThink();
        Check(worldWaves == 0 && impacts.empty(), "windup does not publish a hit");
        for (auto* player : players) Check(player->pev->health == 1000, "no windup damage");
        const float release = engine.globals.time = start + (clip.strike + .5f) / clip.fps;
        actor->BehaviorThink();
        std::array<float, slots.size()> health{};
        for (std::size_t i = 0; i < players.size(); ++i) health[i] = players[i]->pev->health;
        engine.globals.time += .075f;
        actor->BehaviorThink();
        Check(worldWaves == 1, "one scene wave at the model release frame");
        Check(impacts.size() == (dodgeFirst ? 1u : 2u), "only damaged players receive private impacts");
        Check(!evadeNextDamageRoll, "the configured dodge roll was consumed");
        std::printf("wave cast=%d world=%d private=%zu attempted=%08x\n",
            trial+1, worldWaves, impacts.size(), unsigned(ai->swingHits_));
        for (std::size_t i = 0; i < players.size(); ++i)
        {
            auto& player = *players[i];
            const auto state = runtime->players->Find(EHANDLE(&player));
            Require(bool(state), "player registration survives the cast");
            const bool exposed = locations[i] == closePoint || locations[i] == distantPoint;
            const bool damaged = exposed && !(dodgeFirst && slots[i] == 1);
            Check(bool(ai->swingHits_ & (std::uint32_t{1} << (slots[i]-1))) == exposed,
                "only visible players in range reach the damage decision");
            const auto messages = std::count_if(impacts.begin(), impacts.end(),
                [&](const Packet& p) { return p.slot == slots[i]; });
            const float lost = 1000 - health[i];
            std::printf("cast=%d slot=%d healthLoss=%.3f private=%d slowUntil=%.3f release=%.3f\n",
                trial+1, slots[i], lost, int(messages), state->sirenShockUntil, release);
            Check(player.pev->health == health[i], "following think does not repeat damage");
            Check(messages == int(damaged), "private delivery follows this player's damage outcome");
            if (!damaged)
            {
                Check(lost == 0 && state->sirenShockUntil <= start, "covered, out-of-range, rear or evading player stays unaffected");
                continue;
            }
            const float distance = (locations[i] - Vector(0,0,wave::SourceHeight)).Length();
            const float expected = 40.f - 20.f * distance / wave::Range;
            Check(std::abs(lost - expected) < 1.f, "health loss matches this recipient's distance");
            Check(state->sirenShockUntil == release + shock::Duration, "slow uses the same release time");
            const auto packet = std::find_if(impacts.begin(), impacts.end(), [&](const Packet& p){ return p.slot == slots[i]; });
            if (packet == impacts.end()) continue;
            shock::Wire wire{};
            Require(packet->words.size() == wire.size(), "complete private payload");
            std::copy(packet->words.begin(), packet->words.end(), wire.begin());
            const auto hit = shock::Decode(wire);
            const auto identity = runtime->players->MonsterSkillLife(EHANDLE(&player));
            if (hit)
                std::printf("impact cast=%d slot=%d generation=%llu life=%llu strength=%.3f\n", trial+1, slots[i],
                    static_cast<unsigned long long>(hit->generation), static_cast<unsigned long long>(hit->life), hit->strength);
            Check(packet->destination == MSG_ONE && hit && identity && hit->generation == identity->first &&
                hit->life == identity->second && hit->release == release && hit->duration == shock::Duration &&
                hit->emitter == actor->entindex() && hit->source[2] == wave::SourceHeight && hit->sound &&
                std::abs(hit->strength - expected/40.f) <= .5f/255.f, "private payload matches target life, strength and emitter");
        }
    }
    Require(pool.Free(*actor) && pool.Shutdown(), "release native monster and pool");
    runtime->gameplay.reset();
}
}

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    try
    {
        auto engine = std::make_unique<Engine>();
        Run(*engine, argv[1]);
    }
    catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 2; }
    std::printf("recipient failures=%d\n", sdk_test::failures);
    return sdk_test::failures ? 1 : 0;
}
