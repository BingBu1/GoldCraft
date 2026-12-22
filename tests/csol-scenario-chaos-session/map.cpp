// SPDX-License-Identifier: GPL-3.0-or-later
// Actual Map/marker/trigger code with controlled SDK engine services. Rules,
// FinishRound, live navigation and full Session admission are outside this test.
#define main ordinary_map_test_main
#include "../csol-scenario-map-session/main.cpp"
#undef main
#include "actual_entities.inc"
#include "expected_routes.inc"
#include <sstream>
#include "../../native/csol/server/game_mode.h"

// This fixture selects the actual vote ID. There is no movement simulation.
bool CSOL_RequestedScenarioMapId(std::optional<int>& output) { output = 85; return true; }

namespace
{
void RequireChaos(bool value, const char* text)
{
    Check(value, text);
    if (!value) throw std::runtime_error(text);
}

void LoadChaos(MapEngine& engine, const char* index)
{
    // Current production collection enters the engine lookup boundary directly.
    // Preserve the same controlled ascending-edict traversal as this fixture's
    // older UTIL_FindEntityByClassname adapter, without emulating a real BSP.
    g_engfuncs.pfnFindEntityByString = [](edict_t* previous, const char* field, const char* value) -> edict_t*
    {
        RequireChaos(std::string_view(field) == "classname", "Map lookup requests classname");
        auto& host = *MapEngine::current;
        bool eligible = previous == nullptr;
        for (const auto& item : host.edicts)
        {
            if (!eligible) { if (item.get() == previous) eligible = true; continue; }
            if (host.namedPending.contains(item.get()) || item->free || (item->v.flags & FL_KILLME)) continue;
            if (item->pvPrivateData && FClassnameIs(item.get(), value)) return item.get();
        }
        return nullptr;
    };
    std::ifstream stream(index);
    RequireChaos(bool(stream), "actual resource index opens");
    for (std::string line; std::getline(stream, line);)
    {
        const auto tab = line.find('\t');
        RequireChaos(tab != line.npos, "resource index has logical and physical paths");
        engine.files.emplace(line.substr(0, tab), Read(std::filesystem::u8path(line.substr(tab + 1))));
    }
    for (const auto& source : ActualEntities)
    {
        const auto classname = source.kind == 0 ? "playerspawn" : source.kind == 1 ? "zombiespawn" : "zbstrigger";
        CBaseEntity* entity;
        if (source.kind == 2)
            entity = &engine.Trigger(source.index + 64, 0, Vector(source.mins), Vector(source.maxs));
        else entity = &engine.Add(classname, source.index + 64);
        for (int i = 0; i < source.keys; ++i)
        {
            const auto& pair = source.kv[i];
            if (std::string_view(pair.key) == "origin" || std::string_view(pair.key) == "angles")
            {
                Vector value; std::istringstream text(pair.value); text >> value.x >> value.y >> value.z;
                RequireChaos(bool(text), "original marker vector parses");
                if (std::string_view(pair.key) == "origin") entity->pev->origin = value;
                else entity->pev->angles = value;
            }
            else
            {
                KeyValueData data{const_cast<char*>(classname), const_cast<char*>(pair.key), const_cast<char*>(pair.value), FALSE};
                entity->KeyValue(&data);
                RequireChaos(data.fHandled != FALSE, "actual marker consumes its original key");
            }
        }
        entity->Spawn();
    }
}

std::string RulesSignature(const TriggerRuleTable& table)
{
    std::ostringstream out;
    for (const auto& row : table.rows)
    {
        out << row.recordIndex << ':' << row.group << ':' << row.command << ':' << row.suffix << ':'
            << row.trigger << ':' << row.cooldown << ':' << int(row.destinationRatio) << ':';
        for (auto id : row.waves) out << id << ',';
        out << ';'; for (auto id : row.endWaves) out << id << ',';
        out << '\n';
    }
    for (const auto& [group, rows] : table.groups)
    { out << group << ':'; for (auto row : rows) out << row << ','; out << '\n'; }
    return out.str();
}

struct ChaosEvents : Events
{
    using Events::Events;
    std::vector<GoalTrigger> goals;
    void GoalReached(const GoalTrigger& goal) override { goals.push_back(goal); Invoke('g'); }
};

void RouteCase(const char* resources, std::size_t route, bool useOverride)
{
    MapEngine engine; LoadChaos(engine, resources); CCSOLScenarioMap map; ChaosEvents events(map);
    RequireChaos(map.BeginMap(RulesProfile::StandardVer2, "zs_chaos"), "actual Chaos subtype4 Map loads");
    RequireChaos(map.Tables()->scenarioType == 4 && map.Tables()->chaosRoutes->routes.size() == 3,
                 "actual map catalog and encrypted RRR select subtype4 with three routes");
    const auto source = RulesSignature(*map.Tables()->triggerRules);
    RequireChaos(map.CollectEntities(), "actual Chaos BSP marker snapshot collects");
    std::size_t playerPoints{};
    for (const auto& [key, points] : map.SpawnPoints().Points().Players()) playerPoints += points.size();
    // Original BSP has 212 zombie entities but only 207 IDs: id60 occurs
    // five times and id187 twice; actual RegisterMonsterPoint replaces by key.
    Check(playerPoints == 80 && map.SpawnPoints().Points().Monsters().size() == 207 &&
          map.TriggerVolumes().Volumes().Volumes().size() == 37, "original markers retain player duplicates and replace duplicate monster IDs");
    Check(!map.BeginRound(0, 100, 0, events) && !map.RoundIndex(), "Chaos cannot begin without explicit route initialization");
    ConfigError error;
    Check(!map.InitializeChaosRoute(std::numeric_limits<float>::quiet_NaN(), 0, error) && !map.ChaosState(),
          "invalid selection input does not create partial route state");
    RequireChaos(map.InitializeChaosRoute(useOverride ? float(route + 1) : 0.0f,
                 useOverride ? 123u : std::uint32_t(route + 6), error), "original override and unsigned modulo inputs initialize route");
    const auto state = *map.ChaosState();
    Check(state.route == route && state.room == ExpectedRoutes[route].start - 1,
          "independent original routes start physical rooms 6,1,4");
    Check(!map.InitializeChaosRoute(float((route + 1) % 3 + 1), 42, error) && *map.ChaosState() == state,
          "duplicate initialization cannot reroll an existing map");
    RequireChaos(map.BeginRound(state.room, 100, 0, events), "actual selected physical room begins");
    const auto generation = map.RoundGeneration();
    Check(!map.BeginRound((state.room + 1) % 7, 200, 0, events) && map.RoundIndex() == state.room &&
          map.RoundGeneration() == generation && *map.ChaosState() == state,
          "wrong physical-room input retains committed old state");
    Check(!map.BeginRound(state.room, std::numeric_limits<float>::quiet_NaN(), 0, events) &&
          map.RoundGeneration() == generation && map.RoundIndex() == state.room,
          "invalid time rejects transaction before mutating committed round");
    RequireChaos(map.BeginRound(state.room, 300, 0, events), "ordinary restart reuses selected route");
    Check(*map.ChaosState() == state && RulesSignature(*map.Tables()->triggerRules) == source,
          "repeated remap preserves route and immutable source TRG");
    const auto group = *map.Round().Group();
    std::vector<const TriggerRule*> goals;
    for (const auto index : map.Tables()->triggerRules->groups.at(group))
    {
        const auto& row = map.Tables()->triggerRules->rows.at(index);
        if (row.command == 'g') goals.push_back(&row);
    }
    RequireChaos(goals.size() == 2, "actual initial room has two ordered goals");
    WaveTriggerActions actions(map.Round().Waves(), map.Round().Schedule(), events);
    map.Round().Triggers().BeginPlayerScanCycle();
    Check(!map.Round().Triggers().ExecuteTrigger(goals[0]->trigger, 0, 1, actions).goalReached && events.goals.empty(),
          "first scan cycle rotates to the second goal before arrival");
    Check(map.Round().Triggers().ExecuteTrigger(goals[1]->trigger, 0, 1, actions).goalReached && events.goals.size() == 1 &&
          events.goals[0].id == goals[1]->trigger && events.goals[0].suffix == goals[1]->suffix,
          "actual trigger forwards exact selected exit identity");
    Check(map.RoundIndex() == state.room && *map.ChaosState() == state,
          "Map goal callback alone does not invent Rules progression");
    const auto exit = events.goals.back();
    ChaosRoomState next;
    RequireChaos(map.PrepareChaosExit(exit, next, error), "current exact goal prepares destination");
    int expectedRoom = -1;
    for (const auto& item : ExpectedExits)
        if (item.route == int(route) && item.suffix == exit.suffix) expectedRoom = item.destination - 1;
    Check(next.route == route && next.room == expectedRoom && *map.ChaosState() == state && map.RoundIndex() == state.room,
          "independent RRR exit prepares destination without changing old physical room");
    Check(!map.PrepareChaosExit({exit.id, "wrong-suffix"}, next, error) &&
          !map.PrepareChaosExit({std::int16_t(-123), exit.suffix}, next, error),
          "exit requires both current trigger id and exact suffix");
    Check(!map.CommitChaosExit(exit, state, map.RoundGeneration() - 1, error) && *map.ChaosState() == state,
          "stale generation cannot commit prepared exit");
    CCSOLScenarioMap::ChaosReplay beforeExit;
    RequireChaos(map.PrepareChaosReplay(0, 2, beforeExit, error), "prepare replay before exit");
    RequireChaos(map.CommitChaosExit(exit, state, map.RoundGeneration(), error), "current goal commits selected destination");
    auto committed = *map.ChaosState();
    Check(!map.CommitChaosReplay(beforeExit) && *map.ChaosState() == committed,
          "a room change invalidates pending replay before the next generation");
    Check(committed.room == expectedRoom && map.RoundIndex() == state.room,
          "commit updates route room while old controller remains until next BeginRound");
    Check(!map.CommitChaosExit(exit, state, map.RoundGeneration(), error) && *map.ChaosState() == committed,
          "duplicate old-room commit cannot advance twice");
    RequireChaos(map.BeginRound(committed.room, 350, 0, events), "new physical room begins after exit commit");
    for (int step = 0; committed.room != ExpectedRoutes[route].end - 1 && step < 8; ++step)
    {
        const auto& table = *map.Tables()->triggerRules;
        const TriggerRule* chosen{};
        for (auto row : table.groups.at(*map.Round().Group()))
            if (table.rows[row].command == 'g') { chosen = &table.rows[row]; break; }
        RequireChaos(chosen != nullptr, "nonterminal actual room has a source goal");
        const GoalTrigger following{chosen->trigger, chosen->suffix};
        int expected = -1;
        for (const auto& item : ExpectedExits)
            if (item.route == int(route) && item.suffix == following.suffix) expected = item.destination - 1;
        RequireChaos(map.CommitChaosExit(following, committed, map.RoundGeneration(), error), "current room commits actual route exit");
        Check(map.ChaosState()->room == expected && map.RoundIndex() == committed.room,
              "each actual route hop uses independent RRR destination and retains old controller");
        committed = *map.ChaosState();
        RequireChaos(map.BeginRound(committed.room, 360 + step, 0, events), "next real room activates");
    }
    RequireChaos(committed.room == ExpectedRoutes[route].end - 1, "actual route reaches END7 without sequential room increments");
    const auto& selectedRoute = map.Tables()->chaosRoutes->routes[route];
    std::int16_t terminal = -1;
    Check(IsChaosFinalRoom(selectedRoute, committed.room) &&
          NextChaosRoom(selectedRoute, committed.room, "unused-terminal-exit", 7, terminal, error) &&
          terminal == committed.room, "END room remains unchanged in actual route core");
    Check(!map.PrepareChaosExit(exit, next, error) && *map.ChaosState() == committed,
          "terminal room with no g does not accept an invented stale exit");
    CCSOLScenarioMap::ChaosReplay stale, replay;
    Check(!map.PrepareChaosReplay(std::numeric_limits<float>::infinity(), 1, stale, error) &&
          !map.CommitChaosReplay(stale) && *map.ChaosState() == committed, "invalid draw preserves route");
    RequireChaos(map.PrepareChaosReplay(0, 1, stale, error) &&
                 map.BeginRound(committed.room, 380, 0, events), "ordinary round retains route");
    Check(!map.CommitChaosReplay(stale) && *map.ChaosState() == committed,
          "stale draw cannot replace a new generation in the same room");
    const auto selected = (route + 1) % 3;
    RequireChaos(map.PrepareChaosReplay(useOverride ? float(selected + 1) : 0.0f,
                 useOverride ? unsigned(route) : unsigned(selected + 6), replay, error), "prepare a fresh draw");
    Check(*map.ChaosState() == committed && replay.Start().route == selected &&
          replay.Start().room == ExpectedRoutes[selected].start - 1, "candidate START is available before mutation");
    RequireChaos(map.CommitChaosReplay(replay) && !map.CommitChaosReplay(replay) &&
                 *map.ChaosState() == replay.Start(), "install the new draw exactly once");
    committed = *map.ChaosState();
    RequireChaos(map.BeginRound(committed.room, 390, 0, events), "replay starts at the new physical START");
    RequireChaos(map.PrepareChaosReplay(0, unsigned(selected), replay, error) &&
                 map.CommitChaosReplay(replay) && *map.ChaosState() == committed &&
                 !map.CommitChaosReplay(replay), "the same route may be drawn again");
    RequireChaos(map.PrepareChaosReplay(0, 0, stale, error), "prepare before access revocation");
    events.tags.clear(); events.callback = [&](char kind)
    {
        if (kind != 'r') return;
        Check(map.Busy() && !map.BeginMap(RulesProfile::StandardVer2, "zs_chaos") &&
              !map.InitializeChaosRoute(1, 0, error), "summary callback cannot replace or reroll busy owner");
        map.RevokeEntityAccess();
    };
    Check(!map.BeginRound(committed.room, 400, 0, events) && !map.EntityAccessAllowed() && events.tags == std::vector<char>{'r'},
          "owner cancellation stops committed restart after one notification");
    Check(!map.CommitChaosExit(exit, committed, map.RoundGeneration(), error) && *map.ChaosState() == committed,
          "revoked owner cannot commit an exit");
    Check(!map.CommitChaosReplay(stale), "revoked owner cannot commit replay");
    events.callback = {};
    RequireChaos(map.EndMap(), "cancelled owner retires");
    Check(!map.ChaosState() && !map.RoundIndex(), "retirement clears route and physical room");
}
}

int main(int argc, char** argv)
{
    std::cout << std::unitbuf;
    try
    {
        if (argc != 2) throw std::runtime_error("usage: chaos_map_test resources.tsv");
        for (std::size_t route = 0; route < 3; ++route)
            for (bool useOverride : {false, true}) RouteCase(argv[1], route, useOverride);
    }
    catch (const std::exception& error) { ++failures; std::cerr << "EXCEPTION: " << error.what() << '\n'; }
    std::cout << "chaos_map checks=" << checks << " failures=" << failures << '\n';
    return failures ? 1 : 0;
}
