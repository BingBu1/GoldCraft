// SPDX-License-Identifier: GPL-3.0-or-later
// Offline audit of the selected survival tables through the gameplay scheduler.
// Feed the actual BSP monster points on stdin, one map at a time (see survival.py).
#include "../../native/csol/scenario/core/classic_survival.hpp"
#include "../../native/csol/scenario/core/difficulty.hpp"
#include "../../native/csol/scenario/core/event_reservations.hpp"
#include "../../native/csol/scenario/core/classic_maps.hpp"
#include "../../native/csol/scenario/core/map_resources.hpp"
#include "../../native/csol/scenario/core/round_clock.hpp"
#include "../../native/csol/scenario/core/round_settings.hpp"
#include "../../native/csol/scenario/core/trigger_round.hpp"
#include "../../native/csol/scenario/core/wave_events.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <optional>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
using namespace csol::scenario;
std::filesystem::path game;
std::map<std::string,SpawnPoints> maps;
unsigned unresolvedStages{};

void Require(bool ok, const std::string& label)
{
    if (!ok) throw std::runtime_error(label);
}

unsigned char* Load(const char* name, int* size)
{
    *size = 0;
    const std::filesystem::path path(name);
    if (path.empty() || path.is_absolute() || path.has_root_name() ||
        std::find(path.begin(),path.end(),"..") != path.end()) return nullptr;
    std::ifstream stream(game / path, std::ios::binary | std::ios::ate);
    if (!stream || stream.tellg() <= 0 || stream.tellg() > (8 << 20)) return nullptr;
    const int n = int(stream.tellg());
    auto bytes = std::make_unique<unsigned char[]>(n);
    stream.seekg(0);
    if (!stream.read(reinterpret_cast<char*>(bytes.get()), n)) return nullptr;
    *size = n;
    return bytes.release();
}

void Release(void* p) { delete[] static_cast<unsigned char*>(p); }

struct Signals final : TriggerWaveEvents
{
    std::vector<std::uint16_t> active;
    bool Check(ConfigError& error) const override { return error.message.empty(); }
    void WaveActivated(std::uint16_t) override { throw std::runtime_error("spatial trigger"); }
    void BeforeSpatialWaveEnd(std::uint16_t) override { throw std::runtime_error("spatial end"); }
    void WavesChanged(std::span<const std::uint16_t> ids) override { active.assign(ids.begin(), ids.end()); }
    void GoalReached(const GoalTrigger&) override { throw std::runtime_error("unexpected wave goal"); }
};

struct Messages final : WaveEventActions
{
    bool solid{};
    int sent{};
    bool HasSolidMonster(int) override { return solid; }
    void BroadcastEvent(std::span<const std::uint8_t,4>) override { ++sent; }
};

// Execute the real timeout and completion methods against controlled message
// sinks. There are no helicopter entities in this fixture. The ordinary table,
// the transition logic and the tests for stale/locked rounds are independent.
namespace gates
{
#include "survival_melee.inc"

struct Host
{
    const MapTables* tables{};
    float time{};
    bool allowed{true};
    bool rejectText{};
    unsigned wins{}, losses{}, finals{}, outcomes{}, states{}, drains{}, sounds{}, ends{};
    float delay{};

    Host& Map() { return *this; }
    Host* EntityAccess() { return this; }
    bool Allowed() const { return allowed; }
    unsigned RoundGeneration() const { return 1; }
    const MapTables* Tables() const { return tables; }
    struct Chaos { std::size_t route{}, room{}; };
    const Chaos* ChaosState() const { return nullptr; }

    struct MessagesSink
    {
        Host& h;
        bool SendRoundClearSound() const { ++h.sounds; return true; }
        bool SendAllRoundsClear(int) const { ++h.finals; return !h.rejectText; }
        bool SendNativeTeamScore(int, bool ct, int score) const
        {
            if (ct) ++h.wins; else ++h.losses;
            return score == (ct ? 1 : 0);
        }
        bool SendWaveEvent(std::array<std::uint8_t,4>) const { return false; }
        bool SendRoundOutcome(bool ok) const { ++h.outcomes; return ok; }
        bool SendRoundRewardState(bool past) const { ++h.states; return !past; }
    };
    MessagesSink Messages() { return {*this}; }
    bool ScheduleRoundDrain(float at) { ++drains; return at == time; }
};

struct edict_t { bool free{}; };
struct EHANDLE
{
    edict_t* ent;
    edict_t* Get() const { return ent; }
};
struct CBaseEntity
{
    struct State { float health{}; unsigned flags{}; } *pev;
    static CBaseEntity* Instance(edict_t*) { throw std::runtime_error("unexpected entity"); }
    void Killed(void*, int) { throw std::runtime_error("unexpected kill"); }
};
constexpr int gmsgTextMsg=1, gmsgTeamScore=2, WINSTATUS_CTS=3, FL_KILLME=4, GIB_NORMAL=5;
edict_t* FIND_ENTITY_BY_STRING(edict_t*, const char*, const char*) { return nullptr; }
int OFFSET(edict_t*) { throw std::runtime_error("unexpected offset"); }

struct Rules
{
    enum class Phase { Playing, Advancing, Completing };
    Phase m_phase{Phase::Playing};
    Host host;
    Host* gpGlobals{&host};
    struct Runtime { Host *session, *gameplay, *waveEvents; } runtimeFixture{&host,&host,&host};
    Runtime* m_runtime{&runtimeFixture};
    struct Engine { bool pfnFindEntityByString{true}, pfnEntOffsetOfPEntity{true}; } g_engfuncs;
    bool m_bFreezePeriod{}, m_bRoundTerminating{}, m_completionLocked{}, m_completing{},
        m_restarting{}, m_shortFinalDelay{}, rejected{};
    int m_aliveCt{1}, m_rewardRound{}, m_iNumCTWins{}, m_iNumTerroristWins{};
    float m_fRoundStartTime{};
    std::size_t m_roundIndex{}, m_displayRound{};
    std::optional<std::size_t> m_pendingRound;
    int duration{};

    bool Ready() const { return m_runtime != nullptr; }
    bool IsGameStarted() const { return true; }
    bool Check(ConfigError& error) const { return !rejected && error.message.empty(); }
    float GetRoundRemainingTime() const { return duration - (host.time - m_fRoundStartTime); }
    void CSOL_RejectGameRules(const char*) { rejected = true; }
    void TerminateRound(float delay, int status)
    {
        Require(status == WINSTATUS_CTS, "unexpected winner");
        host.delay = delay;
        ++host.ends;
        m_bRoundTerminating = true;
    }

    Rules(const MapTables& t, std::size_t index, float start, int seconds)
        : m_fRoundStartTime(start), m_roundIndex(index), m_displayRound(index), duration(seconds)
    {
        host.tables = &t;
    }
#include "survival_outcome.inc"
};
}

void CheckOutcome(const MapTables& t, int index, float start, int duration)
{
    using Rules = gates::Rules;
    const bool final = index + 1 == int(t.rounds.rows.size());
    Rules rules(t,index,start,duration);
    auto& h = rules.host;
    h.time = std::numeric_limits<float>::infinity();
    rules.CheckSurvivalTimeout();
    h.time = std::nextafter(start+duration,start);
    rules.CheckSurvivalTimeout();
    h.time = start+duration;
    rules.m_bRoundTerminating = true;
    rules.CheckSurvivalTimeout();
    rules.m_bRoundTerminating = false;
    rules.m_bFreezePeriod = true;
    rules.CheckSurvivalTimeout();
    rules.m_bFreezePeriod = false;
    rules.m_aliveCt = 0;
    rules.CheckSurvivalTimeout();
    rules.m_aliveCt = 1;
    rules.m_completionLocked = true;
    rules.CheckSurvivalTimeout();
    rules.m_completionLocked = false;
    Require(!h.sounds && !h.ends && !rules.m_pendingRound && !rules.rejected, "premature success");
    rules.CheckSurvivalTimeout();
    rules.CheckSurvivalTimeout();
    Require(!rules.rejected && rules.m_completionLocked && !rules.m_completing &&
        h.ends == 1 && h.finals == unsigned(final) && h.sounds == 1 && h.outcomes == 1 &&
        h.wins == 1 && h.losses == 1 && h.states == 1 && h.drains == 1 &&
        h.delay == (final ? 30.f : 7.f), "round outcome");
    if (final)
    {
        Require(rules.m_phase == Rules::Phase::Completing && !rules.m_pendingRound &&
            rules.m_displayRound == index, "final round advancement");
        Rules shortDelay(t,index,start,duration);
        shortDelay.m_shortFinalDelay = true;
        shortDelay.host.time = h.time;
        shortDelay.CheckSurvivalTimeout();
        shortDelay.CheckSurvivalTimeout();
        Require(!shortDelay.rejected && shortDelay.m_phase == Rules::Phase::Completing &&
            !shortDelay.m_pendingRound && shortDelay.m_displayRound == index &&
            shortDelay.host.finals == 1 && shortDelay.host.ends == 1 && shortDelay.host.delay == 5.f &&
            shortDelay.host.outcomes == 1 && shortDelay.host.drains == 1, "short final delay");
        Rules failed(t,index,start,duration);
        failed.host.rejectText = true;
        failed.host.time = h.time;
        failed.CheckSurvivalTimeout();
        Require(failed.rejected && !failed.host.ends && !failed.m_pendingRound &&
            failed.host.finals == 1 && !failed.host.outcomes, "missing final text accepted");
    }
    else
        Require(rules.m_phase == Rules::Phase::Advancing && rules.m_pendingRound == index+1 &&
            rules.m_displayRound == index+1 && rules.m_roundIndex == index, "pending round");
}

using Melee = gates::CSOLMonsterMeleeClocks;

// Feed every reachable predecessor/successor pair to the server's actual
// lease method. Also test under ordinary cooldown and against a retained skill.
void CheckLease(const MonsterType& previous, const MonsterType& next)
{
    gates::Lease lease;
    lease.BeginMeleeLease(previous.skill,previous.attackDamage);
    const bool from = previous.skill == 6 || previous.attackDamage == 0;
    const bool to = next.skill == 6 || next.attackDamage == 0;
    Require(lease.meleeDisabled == from, "previous lease");
    lease.melee.attack = {from ? Melee::DisabledInterval : 1.5f, 33.f, 22.f};
    lease.melee.avoidance = {.25f, 40.f, 24.f};
    lease.BeginMeleeLease(next.skill,next.attackDamage);
    Require(lease.meleeDisabled == to && lease.melee.avoidance.deadline == 40.f, "lease isolation");
    const auto& a = lease.melee.attack;
    if (from && !to)
        Require(a.interval == 0 && a.deadline == -1.f && a.stamp == -1.f, "blocked next attack");
    else
        Require(a.interval == (from ? Melee::DisabledInterval : 1.5f) && a.deadline == 33.f &&
            a.stamp == 22.f, "lost retained clock");
}

struct Stage
{
    const MonsterTypeTable& types;
    const SpawnPoints& points;
    std::set<int> monsters, skills, spawn, unavailable;
    std::set<std::pair<std::size_t, int>> seen;
    std::vector<std::pair<int, std::string>> warnings;
    int tick{};
    unsigned attempts{}, skipped{}, signals{}, bonus{}, attackers{}, harmless{};

    void CheckRow(const WaveRow& row, bool available)
    {
        if (row.IsEvent())
        {
            for (bool solid : {false,true})
            {
                Messages messages;
                messages.solid = solid;
                ConfigError error;
                const auto result = DispatchWaveEvent(row,messages,error);
                Require(result != WaveEventResult::Invalid && messages.sent == (result == WaveEventResult::Sent),
                    "invalid wave message");
            }
            return;
        }
        Require(row.weightTotal > 0, "invalid row weight");
        if (available) spawn.insert(row.spawnPoint);
        else unavailable.insert(row.spawnPoint);
        for (int k=0; k<row.weightTotal; ++k)
        {
            int id{};
            Require(SelectMonsterType(row,k,id), "unselectable row");
            const auto* type = types.Find(id);
            Require(type != nullptr, "missing type " + std::to_string(id));
            if (!available || !monsters.insert(id).second) continue;
            skills.insert(type->skill);
            Require(type->attackDamage >= 0, "negative damage");
            if (id == 2600)
            {
                ++bonus;
                Require(!type->attackDamage, "bonus monster can attack");
            }
            if (!Melee::DisabledFor(type->skill,type->attackDamage)) ++attackers;
            else ++harmless;
        }
    }

    static void Dispatch(void* ptr, const WaveRow& row, RowClock&)
    {
        auto& s = *static_cast<Stage*>(ptr);
        bool available = false;
        if (row.IsEvent())
        {
            ++s.signals;
            s.warnings.emplace_back(s.tick, row.eventMessage);
        }
        else
        {
            ++s.attempts;
            const auto* point = s.points.FindMonsterPoint(1,row.spawnPoint);
            if (!point) ++s.skipped;
            else
            {
                Require(point->maxSpawn == 0, "point needs quota simulation");
                available = true;
            }
        }
        // The opening and remaining rows can share one source record.
        if (s.seen.emplace(row.recordIndex, row.types.front()).second) s.CheckRow(row,available);
    }
};

void CheckEvents(const MapTables& tables, int ticket, int index, int source, const Stage& stage)
{
    auto plan = map_events::Reservations(tables, ticket, index, stage.points);
    const auto has = [&](int family)
    {
        return std::any_of(stage.monsters.begin(), stage.monsters.end(), [&](int id)
        { return stage.types.Find(id)->eventClass == family; });
    };
    const auto warning = [&](int time, const char* code)
    {
        return std::count(stage.warnings.begin(), stage.warnings.end(),
            std::pair{time * 2, std::string(code)}) == 1;
    };
    switch (ticket)
    {
    case 16074: case 60201: case 60202:
        if (source == 9) Require(warning(2,"7") && has(111), "shadow mother missing");
        if (source == 10) Require(warning(60,"4") && warning(120,"4") && has(150), "giant missing");
        if (source == 17) Require(warning(2,"11"), "uncontested warning changed");
        for (int n : {20,22,27,30,32,37,40,43,49,50})
            if (source == n)
                Require(warning(6,"11") && has(111) && has(131) && has(113) &&
                    warning(55,"10") && warning(130,"10"), "city event schedule or roster");
        if (source == 46) Require(stage.monsters.contains(103), "missing wave 103");
        break;
    case 16079:
        if (source == 20) Require(warning(0,"8"), "nightmare closing warning");
        break;
    case 16075:
        if (source == 8) Require(stage.monsters.contains(1040) && stage.monsters.contains(1003),
            "gate gravity and stealth lanes");
        if (source == 9)
        {
            plan.Advance(174.f);
            Require(plan.Protects(*stage.types.Find(1023)), "last recurring healer lost protection");
            plan.Advance(176.f);
            Require(!plan.Protects(*stage.types.Find(1023)), "warning lasted beyond the final attempt");
        }
        break;
    case 16080: case 60203:
        if (source == 1) Require(plan.Vacant(0) == 4 && plan.Claims(*stage.types.Find(1024)) &&
            warning(60,"2"), "thrower opening");
        if (source == 12) Require(warning(5,"18") && warning(70,"17") && warning(135,"19"),
            "reversed side and center warnings");
        if (source == 13) Require(warning(5,"27") && has(114), "tracker warning");
        break;
    case 16076: case 60204: case 60205:
        if (source == 27 || source == 38)
            Require(warning(0,"22") && stage.monsters.contains(2610) && stage.monsters.contains(2030),
                "trap first formation or recurring white lanes lost");
        if (source == 25 || source == 35 || source == 45)
            Require(plan.Protects(*stage.types.Find(2700)), "tracker is replaceable");
        break;
    default:
        Require(!plan.survival && !plan.Vacant(0) && !plan.Vacant(1), "unrelated ticket reserved seats");
    }
}

void Print(const std::set<int>& values)
{
    if (values.empty()) std::cout << '-';
    bool first = true;
    for (int v : values)
    {
        if (!first) std::cout << ',';
        std::cout << v;
        first = false;
    }
}

void Challenges()
{
    constexpr ResourceFileApi files{Load,Release};
    ResourceError error;
    ConfigError detail;
    MapResources map;
    unsigned rounds{}, checks{};
    for (const auto& c : ChallengeMaps)
    {
        const auto* legacy=FindClassicMap(c.voteId);
        Require(legacy && legacy->rounds==c.rounds && map.BeginMapFromCatalog(RulesProfile::Classic,
            c.bsp,files,error,c.voteId), "challenge missing in classic rules");
        const auto& classic=*map.Tables();
        Require(map.LoadedTicket()==c.voteId && classic.rulesProfile==RulesProfile::Classic &&
            classic.mapId==c.mapId && classic.difficultyLimit==1 && classic.rounds.rows.size()==c.rounds &&
            classic.triggerRules.has_value()==legacy->pursuit && classic.chaosRoutes.has_value()==(c.mapId==85),
            "classic identity, grade and route ownership");
        for (unsigned i=0;i<c.rounds;++i) {
            RoundSettings settings;
            Require(ReadRoundSettings(classic.rounds,i,settings,detail) &&
                classic.rounds.source.records.at(i+7).fields.at(0)==std::to_string(i+c.firstRound),
                "classic source physical round changed");
        }
        if (c.mapId == 74) {
            const auto& waves = classic.waves;
            Require(waves.source.records.size() == 219 && waves.rows.size() == 209,
                "classic city must keep the original file and remove exactly nine unreachable rows");
            std::size_t indexed{};
            for (const auto& [id, points] : waves.groups)
                for (const auto& [point, indices] : points)
                    for (auto i : indices) {
                        const auto& row = waves.rows.at(i);
                        Require(WaveKey(row.waveId) == id && row.spawnPoint == point && point != 36 && point != 37 &&
                            waves.source.records.at(row.recordIndex).fields.at(0) == std::to_string(row.waveId),
                            "city event index and runtime rows diverged");
                        ++indexed;
                    }
            Require(indexed == waves.rows.size(), "a city row is absent from the point index");
        }
        DifficultyResources initial,replay;
        const auto selected=TicketGrade(c.voteId,1,true);
        Require(selected==1 && initial.BeginClassic(classic,selected,error) && !initial.Table() &&
            initial.PrepareSelection(selected,replay,detail) && replay.Classic() &&
            map.ApplyDifficulty(initial,detail) && map.ApplyDifficulty(replay,detail) &&
            map.Reload(files,error) && map.LoadedTicket()==c.voteId &&
            map.Tables()->rounds.rows.size()==c.rounds, "classic challenge replay");
        if (!map.BeginMapFromCatalog(RulesProfile::StandardVer2, c.bsp, files, error, c.voteId))
            throw std::runtime_error(error.path + " " + error.detail.message);
        auto verify = [&]() {
            const auto& t = *map.Tables();
            Require(map.LoadedTicket() == c.voteId && t.mapName == c.bsp && t.mapId == c.mapId &&
                t.rounds.rows.size() == c.rounds && t.rounds.source.records.size() == 7u+c.rounds &&
                t.difficultyLimit && *t.difficultyLimit >= c.grade, "wrong identity, grade or schedule");
            Require(t.triggerRules.has_value() == (c.mapId > 76) &&
                t.chaosRoutes.has_value() == (c.mapId == 85) &&
                (!t.chaosRoutes || !t.chaosRoutes->routes.empty()), "pursuit and chaos routing");
            for (unsigned i=0; i<c.rounds; ++i)
            {
                RoundSettings settings;
                Require(ReadRoundSettings(t.rounds,i,settings,detail) &&
                    t.rounds.source.records.at(i+7).fields.at(0) == std::to_string(i+c.firstRound),
                    "source physical round changed");
            }
        };
        verify();
        for (unsigned request=0; request<=7; ++request)
        {
            const auto selected = TicketGrade(*map.LoadedTicket(),request);
            DifficultyResources difficulty, replay;
            Require(selected == c.grade && difficulty.BeginMap(c.bsp,selected,files,error) &&
                map.ApplyDifficulty(difficulty,detail) && map.AppliedDifficulty()==selected &&
                difficulty.PrepareSelection(selected,replay,detail) && map.CheckDifficulty(replay,detail),
                "new game or replay did not use the fixed row");
            const auto& types = map.Tables()->monsterTypes.rows;
            const auto before = types;
            Require(!before.empty() && map.ApplyDifficulty(replay,detail),"reapply grade");
            for (std::size_t i=0; i<types.size(); ++i)
                Require(types[i].health==before[i].health && types[i].speed==before[i].speed,
                    "replay multiplied difficulty twice");
            ++checks;
        }
        Require(map.Reload(files,error) && !map.AppliedDifficulty(), "reload selection");
        verify();
        Require(map.BeginMapFromCatalog(RulesProfile::StandardVer2, c.bsp, files, error,c.mapId) &&
            map.LoadedTicket()==c.mapId && TicketGrade(*map.LoadedTicket(),2)==2 &&
            map.Tables()->rounds.rows.size()==(c.mapId<=76?5:c.rounds), "base map inherited challenge");
        rounds+=c.rounds;
        std::cout << c.voteId << ' ' << c.bsp << " first=" << int(c.firstRound)
            << " rounds=" << int(c.rounds) << " grade=" << int(c.grade) << std::endl;
    }
    Require(rounds==191 && checks==64,"challenge coverage");
}

void Audit(const SurvivalMapVariant& map, RulesProfile profile=RulesProfile::StandardVer2)
{
    auto& points = maps.at(map.bsp);
    const int count = map.rounds ? map.rounds : (map.voteId == 16074 || map.voteId == 16076 ? 50 : 20);
    const int offset = map.firstRound ? map.firstRound - 1 : 0;
    MapResources resources;
    ResourceError error;
    constexpr ResourceFileApi files{Load,Release};
    if (!resources.BeginMapFromCatalog(profile,map.bsp,files,error,map.voteId))
        throw std::runtime_error(error.path + " " + error.detail.message);
    const auto& t = *resources.Tables();
    Require(t.scenarioType == 0 && t.mapId == map.mapId && t.mapName == map.bsp &&
        !t.triggerRules && t.rounds.rows.size() == count, "survival variant");
    ConfigError problem;
    std::int32_t seconds{}, reward{};
    Require(ReadRoundTime(t.rounds,seconds,problem) && seconds == (map.mapId == 76 ? 120 : 180),
        "round time");
    Require(ReadRewardRound(t.rounds,reward,problem) && reward == 0, "reward metadata");
    TriggerRound round;
    RoundClock clock;
    Require(round.BeginMap(), "begin map");
    Signals signals;
    float now = 100.f;
    std::set<int> previous;
    const auto initialWaves = t.rounds.rows.front().waves;
    for (const auto& [key,point] : points.Monsters())
        Require(point.maxSpawn == 0 && point.consumed == 0, "quota required");
    for (int i=0; i<count; ++i)
    {
        const int number = i+1;
        std::cout << "stage " << map.voteId << ' ' << number << ' ' << seconds << ' ';
        const auto& row = t.rounds.rows.at(i);
        RoundSettings settings;
        Require(ReadRoundSettings(t.rounds,i,settings,problem) &&
            t.rounds.source.records.at(row.recordIndex).fields.at(0) == std::to_string(number + offset),
            "round ordinal");
        Require(clock.BeginRound(i,count,now,i==0), "round clock");
        bool committed{};
        Require(round.BeginOrdinary(t.waves,row,now,20.f,points,signals,problem,&committed) && committed &&
            !round.Group(), "activation");
        // Record unresolved keys and still exercise the remaining programs.
        const auto missing = round.Waves().MissingWaves();
        const std::set<int> missingIds(missing.begin(),missing.end());
        std::vector<std::uint16_t> expected;
        for (int id : row.waves) expected.push_back(WaveKey(id));
        Require(!expected.empty() && signals.active == expected, "wave order");
        auto& schedule = round.Schedule();
        Require(CheckWaveSchedule(schedule,now+19.5f,now+19.5f) == ScheduleStep::Frozen,
            "spawn during freeze");
        Stage stage{t.monsterTypes,points};
        Require(settings.playerSpawn == 0, "unexpected player spawn group");
        CheckOutcome(t,i,now+20.f,seconds);
        for (int tick=0; tick<seconds*2; ++tick)
        {
            const float time = now+20.f+tick*.5f;
            Require(CheckWaveSchedule(schedule,time,time) == ScheduleStep::Dispatch, "active clock");
            stage.tick = tick;
            const auto result = round.Waves().Tick(schedule.elapsed,Stage::Dispatch,&stage);
            Require(result.valid && FinishWaveSchedule(schedule,time), "dispatch or schedule");
            Require(CheckWaveSchedule(schedule,time+.25f,time+.25f)==ScheduleStep::Waiting, "half-second gate");
        }
        CheckEvents(t, map.voteId, i, number + offset, stage);
        const auto end = clock.Snapshot(now+20.f+seconds);
        Require(end && end->round == number && end->total == count && end->elapsed == now+20.f+seconds-100.f,
            "elapsed game time");
        std::cout << expected.size() << ' ' << stage.seen.size() << ' ' << stage.attempts << ' '
            << stage.signals << ' ' << stage.bonus << ' ' << stage.attackers << ' ' << stage.harmless
            << ' ' << stage.spawn.size() << ' ' << int(settings.music) << ' ' << settings.playerSpawn << ' ';
        Print(stage.skills);
        std::cout << ' ';
        Print(stage.unavailable);
        std::cout << ' ';
        Print(stage.monsters);
        std::cout << ' ';
        Print(missingIds);
        Require(stage.attempts > stage.skipped && !stage.monsters.empty(), "no usable monster rows");
        if (map.mapId == 76)
        {
            const bool rewardOnly = number == 11 || number == 21 || number == 31 || number == 41;
            Require((stage.bonus != 0) == (rewardOnly || number == 49), "trap reward roster");
            if (rewardOnly) Require(stage.monsters.size() == 1 && !stage.attackers, "attacking bonus round");
            else Require(stage.attackers != 0, "no trap attackers");
            if (number == 25 || number == 35 || number == 45)
            {
                // The rare skill-7 waves are sparse by design. A blanket
                // minimum spawn rate would reject the original table.
                const auto* jumper = t.monsterTypes.Find(2700);
                const unsigned expectedCount = number == 25 ? 2 : number == 35 ? 14 : 28;
                Require(jumper && jumper->skill == 7 && jumper->attackDamage > 0 &&
                    stage.monsters.contains(2700) && stage.signals == 1 &&
                    stage.attempts - stage.skipped == expectedCount, "trap skill-7 wave");
            }
        }
        unsigned recoveries{}, pairs{};
        for (int a : previous)
            for (int b : stage.monsters)
            {
                const auto& former = *t.monsterTypes.Find(a);
                const auto& next = *t.monsterTypes.Find(b);
                CheckLease(former,next);
                ++pairs;
                if (Melee::DisabledFor(former.skill,former.attackDamage) &&
                    !Melee::DisabledFor(next.skill,next.attackDamage)) ++recoveries;
            }
        previous = stage.monsters;
        if (!stage.unavailable.empty() || !missingIds.empty()) ++unresolvedStages;
        std::cout << ' ' << stage.skipped << ' ' << pairs << ' ' << recoveries << '\n';
        now += 20.f+seconds+7.f;
    }
    Require(resources.Reload(files,error) && resources.Tables()->rounds.rows.size() == count,
        "same-map reload");
    const auto& restart = *resources.Tables();
    Require(restart.mapId == map.mapId && restart.rounds.rows.front().waves == initialWaves &&
        restart.mapName == map.bsp && round.BeginMap() && round.Waves().ActiveWaves().empty(),
        "stale variant or wave");
    Require(clock.BeginRound(0,count,now,true) && clock.Snapshot(now)->elapsed == 0, "new challenge time");
    Require(round.BeginOrdinary(restart.waves,restart.rounds.rows.front(),now,20.f,points,signals,problem)
        && !signals.active.empty(), "restart activation");
}
}

int main(int argc, char** argv)
{
    const bool challenges = argc == 3 && std::string_view(argv[2]) == "--challenges";
    const bool classic = argc == 3 && std::string_view(argv[2]) == "--classic-challenges";
    if (argc != 2 && !challenges && !classic) return 2;
    try
    {
        game = argv[1];
        if (challenges) { Challenges(); return 0; }
        const std::map<std::string, std::size_t> sizes{{"zs_lostcity",58}, {"zs_2gate",75}, {"zs_trap",60}};
        std::map<std::string, int> lastIndex;
        for (std::string line; std::getline(std::cin, line);)
        {
            std::istringstream input(line);
            std::string name, trailing;
            int id{}, team{}, quota{}, index{};
            Require((input >> name >> index >> team >> id >> quota) && !(input >> trailing),
                "incomplete or malformed spawn record");
            Require(sizes.contains(name) && index > lastIndex[name] && team == 1 &&
                id >= 0 && id <= 32767 && quota == 0, "unsupported spawn record");
            auto& points = maps[name];
            Require(!points.FindMonsterPoint(team,id), "duplicate spawn point");
            points.RegisterMonsterPoint({{}, {}, team,id,std::size_t(index)},quota);
            lastIndex[name] = index;
        }
        Require(std::cin.eof() && !std::cin.bad(), "failed to read spawn records");
        for (const auto& [name, count] : sizes)
            Require(maps.at(name).Monsters().size() == count, "incomplete monster points for " + name);
        if (classic) {
            for (const auto& map : ChallengeMaps)
                if (map.mapId >= 74 && map.mapId <= 76) Audit(map, RulesProfile::Classic);
            return unresolvedStages ? 3 : 0;
        }
        for (const auto& map : ClassicSurvivalMaps) Audit(map);
        for (const auto& map : LegacyDifficultyMaps) Audit(map);
        for (const auto& map : ChallengeMaps)
            if (map.mapId >= 74 && map.mapId <= 76) Audit(map);
        if (unresolvedStages)
        {
            std::cerr << unresolvedStages << " stages with unresolved references\n";
            return 3;
        }
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
