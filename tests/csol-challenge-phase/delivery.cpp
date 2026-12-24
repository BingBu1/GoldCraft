// SPDX-License-Identifier: GPL-3.0-or-later
// Use the actual GoldCraft phase clock, snapshot codecs and GameRules methods.
// The boundary callbacks below record delivery, music, environment and stamina.
#include "../../native/csol/scenario/custom/challenge_cycle.hpp"
#include "../../native/csol/scenario/custom/phase_snapshot.hpp"
#include "../../native/csol/scenario/custom/settings.hpp"
#include "../../native/csol/scenario/custom/monster_population.hpp"
#include <algorithm>
#include <array>
#include <cstring>
#include <iostream>
#include <memory>
#include <string_view>
#include <vector>

namespace csol::scenario::custom { constexpr int UnmodifiedMonsterBuff{}; }
namespace custom = csol::scenario::custom;
namespace csol::music { enum class NightChoice { First, Second }; }
namespace
{
unsigned checks{}, failures{};
void Check(bool ok, const char* name)
{
    ++checks;
    if (!ok) { ++failures; std::cerr << "FAIL " << name << '\n'; }
}
struct ClockGlobals { float time{}; int maxClients{5}; } globals, *gpGlobals = &globals;
constexpr int FL_FAKECLIENT = 1, FL_DORMANT = 2, FL_KILLME = 4;
constexpr int MSG_ONE = 1;
struct edict_t;
struct Vars { int flags{}, slot{}; };
struct CBaseEntity
{
    virtual ~CBaseEntity() = default;
    static CBaseEntity* Instance(edict_t*);
};
struct CBasePlayer : CBaseEntity
{
    bool has_disconnected{};
    Vars state{};
    Vars* pev{&state};
    edict_t* entity{};
    edict_t* edict() { return entity; }
};
struct edict_t { bool free{}; Vars v{}; CBasePlayer* player{}; unsigned serial{1}; };
CBaseEntity* CBaseEntity::Instance(edict_t* e) { return e->player; }
struct EHANDLE
{
    edict_t* entity;
    unsigned serial;
    explicit EHANDLE(CBasePlayer* p) : entity(p->edict()), serial(entity->serial) {}
    template<class T> T* Get() const
    {
        return entity->free || entity->serial != serial ? nullptr : entity->player;
    }
};
std::array<CBasePlayer, 6> players;
std::array<edict_t, 6> edicts;
edict_t* INDEXENT(int i) { return &edicts.at(i); }
struct Engine { bool pfnGetInfoKeyBuffer{true}, pfnInfoKeyValue{true}; } g_engfuncs;
char version[]{ "1" }, absent[]{ "" };
int invalidateOnRead{}, invalidateOnValue{};
char* GET_INFO_BUFFER(edict_t* e)
{
    if (e->v.slot == invalidateOnRead) ++e->serial;
    return e->v.slot == 1 ? version : absent;
}
const char* GET_KEY_VALUE(char* info, const char* name)
{
    Check(std::string_view(name) == "csol_time2", "read the negotiated client key");
    if (invalidateOnValue) { ++edicts.at(invalidateOnValue).serial; invalidateOnValue = 0; }
    return info;
}
int Q_strcmp(const char* a, const char* b) { return std::strcmp(a, b); }
struct Packet
{
    int slot{};
    std::array<std::byte, custom::PhaseMessageSize> bytes{};
    custom::PhaseSnapshot Value() const { return custom::DecodePhase(bytes).value(); }
};
std::vector<Packet> packets;
unsigned offset{};
void MESSAGE_BEGIN(int mode, int id, void*, Vars* who)
{
    Check(mode == MSG_ONE && id == 80 && who && who->slot > 0, "reliable per-player phase message");
    packets.push_back({who->slot}); offset = 0;
}
void WRITE_BYTE(unsigned n) { packets.back().bytes.at(offset++) = std::byte(n); }
void MESSAGE_END()
{
    Check(offset == custom::PhaseMessageSize && custom::DecodePhase(packets.back().bytes).has_value(),
        "complete, valid phase packet");
}
int choices{};
int RANDOM_LONG(int lo, int hi)
{
    Check(lo == 0 && hi == 1, "night music has two choices");
    return choices++ & 1;
}
void CSOL_RejectGameRules(const char* why) { Check(false, why); }
struct Authority { bool active{true}; bool Allowed() const { return active; } };
struct MapOwner
{
    std::uint64_t round{1};
    std::uint64_t RoundGeneration() const { return round; }
    std::shared_ptr<Authority> access = std::make_shared<Authority>();
    auto EntityAccess() const { return access; }
    custom::Phase last{custom::Phase::Ended};
    void SetMonsterPhaseBuff(custom::Phase phase, int, float) { last = phase; }
    void SetMonsterPhase(custom::Phase phase, int, float) { last = phase; }
};
struct Sound
{
    bool night{};
    unsigned stops{}, starts{};
    bool SetNight(std::uint64_t, bool on, csol::music::NightChoice = {})
    {
        if (on && !night) ++starts;
        if (!on && night) ++stops;
        night = on; return true;
    }
    bool SetDusk(std::uint64_t) { return !night; }
};
struct Session
{
    MapOwner map;
    Sound music;
    MapOwner& Map() { return map; }
    Sound* Music() { return &music; }
};
// Distinct values make it observable which real CVAR the phase selected.
bool populationEnabled = true, hordesEnabled = true;
bool CSOL_CustomFeatureEnabled(custom::Feature feature)
{
    return feature == custom::Feature::ZombiePopulation ? populationEnabled :
        feature == custom::Feature::RandomHorde && hordesEnabled;
}
std::optional<double> LiveNumber(custom::Setting key)
{
    using S = custom::Setting;
    switch (key) {
    case S::MiddayZombieBase: return 11;
    case S::DuskZombieBase: return 23;
    case S::NightZombieBase: return 37;
    case S::ZombiesPerPlayer: return 2;
    case S::HordeIntervalSeconds: return 45;
    case S::HordeProbability: return .75;
    case S::HordeDurationSeconds: return 10;
    case S::HordeExtraZombies: return 8;
    default: return {};
    }
}
#include "actual_population_rules.inc"
struct Population
{
    std::uint64_t cycle{};
    custom::Phase phase{custom::Phase::Ended};
    void SetPopulationPhase(custom::Phase next, std::uint64_t id) { phase = next; cycle = id; }
};
struct Environment
{
    custom::PhaseView observed{};
    template<class T> bool Update(const T&, std::uint64_t challenge, custom::PhaseView time, float)
    { observed = time; return challenge != 0; }
};
struct Runtime
{
    std::shared_ptr<Session> session = std::make_shared<Session>();
    std::shared_ptr<Population> gameplay = std::make_shared<Population>();
    std::shared_ptr<Environment> environment = std::make_shared<Environment>();
    std::uint64_t Generation() const { return 101; }
};
int CSOL_ReadMonsterPhaseBuff(custom::Phase phase) { return int(phase); }
custom::Phase stamina{};
bool activeStamina{};
bool CSOL_SetChallengeStaminaPhase(const std::shared_ptr<Runtime>&, custom::Phase phase, bool enabled)
{ stamina = phase; activeStamina = enabled; return true; }
struct Rules
{
    enum class Phase { Playing, Failed, Completing, Complete, FreePlay };
    Phase m_phase{Phase::Playing};
    bool m_bFreezePeriod{}, m_bRoundTerminating{}, m_timeSending{}, m_timeSentPreparing{};
    int m_timeMessage{80};
    std::uint32_t m_timeRevision{};
    std::uint64_t m_timeRound{1}, m_timePublishedRound{}, m_timePublishedCycle{},
        m_timeMusicCycle{}, m_timeMusicChallenge{}, m_timeSentCycle{}, m_timeSentRound{};
    csol::music::NightChoice m_timeMusicChoice{};
    custom::Phase m_timePublishedPhase{custom::Phase::Ended}, m_timeSentPhase{custom::Phase::Ended};
    custom::TimeCycleControls m_timeControls{true, {8, 5}};
    custom::PhaseDisplayOwner m_timeDisplayOwner;
    custom::ChallengeCycle m_timeCycle;
    std::shared_ptr<Runtime> m_runtime = std::make_shared<Runtime>();
    bool Ready() const { return m_runtime && m_runtime->session->map.access->Allowed(); }
    custom::RoundKey Key() const { return {m_runtime->Generation(), m_timeRound}; }
    bool ReadCustomTime(custom::ChallengePhaseView& out)
    {
        const auto view = m_timeCycle.View(Key());
        if (!view) return false;
        out = *view; return true;
    }
#include "actual_phase_rules.inc"
};
void TestDelivery()
{
    using P = custom::Phase;
    for (int i = 1; i <= globals.maxClients; ++i) {
        auto& e = edicts[i]; e.player = &players[i]; e.v.slot = i;
        players[i].entity = &e; players[i].state.slot = i;
    }
    edicts[3].v.flags = FL_FAKECLIENT;
    players[4].has_disconnected = true;
    players[5].state.flags = FL_DORMANT;
    Rules r;
    auto& session = *r.m_runtime->session;
    Check(r.m_timeCycle.Configure(r.m_timeControls.duration) && r.m_timeCycle.Stage(r.Key(), false),
        "prepare one challenge");
    custom::PhasePresentation current, legacy;
    auto step = [&](float now, P expected, float remaining, bool entry, std::uint64_t cycle) {
        const auto n = packets.size();
        globals.time = now;
        Check(r.AdvanceCustomTime(), "server advances the real clock");
        Check(packets.size() == n + 2, "exactly one message to each connected human");
        if (packets.size() != n + 2) return;
        const auto& a = packets[n];
        const auto& b = packets[n + 1];
        Check(a.slot == 1 && b.slot == 2, "no packet for a bot, disconnected or dormant player");
        const auto first = a.Value(), other = b.Value();
        Check(first.phase == expected && first.remaining == remaining && first.nightEntry == entry,
            "current client gets exact clock and entry flag");
        Check(first.challenge == other.challenge && first.revision == other.revision &&
            other.phase == (expected == P::Dawn ? P::Ended : expected) && !other.nightEntry &&
            other.remaining == ((expected == P::Night || expected == P::Dawn) ? 0 : remaining),
            "older client has its prior 19-byte phase protocol");
        Check(current.Receive(a.bytes, now) && legacy.Receive(b.bytes, now), "both views advance");
        Check(!current.Receive(a.bytes, now), "retransmission cannot repeat the entry tip");
        Check(r.m_runtime->environment->observed.phase == expected &&
            r.m_runtime->environment->observed.cycle == cycle &&
            r.m_runtime->gameplay->cycle == cycle, "same environment and population cycle");
        const auto population = CSOL_ReadMonsterPopulation(r.m_runtime->gameplay->phase);
        if (expected == P::Ended) {
            Check(population && !population->base && population->horde,
                "the clock-off reader has no phase cap and no influence on lottery availability");
        } else {
            const int base = expected == P::Night ? 37 : expected == P::Dusk ? 23 : 11;
            Check(population && population->base == base && population->perPlayer == 2,
                "dawn and noon use the daylight population, dusk and night keep distinct values");
            Check(population && population->horde.has_value(),
                "each timed phase permits random hordes");
        }
        Check(activeStamina == (expected != P::Ended) &&
            (expected != P::Dawn || stamina == P::Noon), "dawn uses daylight stamina");
    };
    step(0, P::Noon, 8, false, 0);
    step(8, P::Dusk, 5, false, 0);
    step(13, P::Night, 270, true, 0);
    const auto firstOwner = packets.back().Value().challenge;
    const auto start = packets.size();
    for (int i = 1; i < 240; ++i) {
        globals.time = 13 + i / 4.0f;
        Check(r.AdvanceCustomTime(), "ordinary frames in first night");
    }
    Check(packets.size() == start && choices == 1 && session.music.starts == 1,
        "no repeated tips, selections or packets during night");
    Check(r.PublishCustomTime(&players[1]) && packets.size() == start + 1 &&
        packets.back().slot == 1 && !packets.back().Value().nightEntry &&
        packets.back().Value().remaining == 210.25f, "midnight join gets the remaining time without entry tip");
    ++r.m_timeRound; ++session.map.round;
    Check(r.m_timeCycle.Stage(r.Key(), false), "same map next stage");
    step(73, P::Night, 210, false, 0);
    Check(choices == 1 && packets.back().Value().challenge == firstOwner,
        "stage change does not rearm the night");
    step(283, P::Dawn, 30, false, 0);
    Check(session.music.stops == 1 && !session.music.night, "dawn retires night music");
    step(313, P::Noon, 8, false, 1);
    Check(packets.back().Value().challenge > firstOwner, "new display owner for both client versions");
    step(321, P::Dusk, 5, false, 1);
    step(326, P::Night, 270, true, 1);
    Check(choices == 2 && session.music.starts == 2, "second night tips and music rearm");
    const auto old = packets.back().Value().challenge;
    step(639, P::Night, 270, true, 2);
    Check(choices == 3 && session.music.starts == 3 && session.music.stops == 2 &&
        packets.back().Value().challenge > old, "missed day still retires previous night and enters the next");
    const auto n = packets.size();
    invalidateOnRead = 1;
    Check(r.PublishCustomTime(&players[1]) && packets.size() == n, "slot reuse while reading info buffer");
    invalidateOnRead = 0; invalidateOnValue = 1;
    Check(r.PublishCustomTime(&players[1]) && packets.size() == n, "slot reuse while reading capability");
    g_engfuncs.pfnInfoKeyValue = false;
    Check(r.PublishCustomTime(&players[1]) && packets.size() == n + 1 &&
        packets.back().Value().remaining == 0 && !packets.back().Value().nightEntry,
        "no key service sends the compatible presentation");
    g_engfuncs.pfnInfoKeyValue = true;
    r.m_phase = Rules::Phase::Complete;
    step(640, P::Ended, 0, false, 2);
    Check(!session.music.night && !activeStamina, "challenge completion tears down active night");
    ++r.m_timeRound; ++session.map.round;
    Check(r.m_timeCycle.Stage(r.Key(), true), "same map replay");
    r.m_phase = Rules::Phase::Playing;
    step(641, P::Noon, 8, false, 0);
    step(654, P::Night, 270, true, 0);
    Check(choices == 4 && session.music.starts == 4, "replay starts a fresh night in cycle zero");
    hordesEnabled = false;
    const auto withoutHorde = CSOL_ReadMonsterPopulation(P::Night);
    Check(withoutHorde && withoutHorde->base == 37 && !withoutHorde->horde,
        "disabling hordes retains ordinary night population");
    populationEnabled = false;
    for (const auto phase : {P::Noon, P::Dusk, P::Night, P::Dawn, P::Ended})
        Check(!CSOL_ReadMonsterPopulation(phase), "disabled population never overrides map limits");
    hordesEnabled = true;
    for (const auto phase : {P::Noon, P::Dusk, P::Night, P::Dawn, P::Ended})
    {
        const auto h = CSOL_ReadMonsterPopulation(phase);
        Check(h && !h->base && h->horde && h->horde->probability == .75 &&
            h->horde->intervalSeconds == 45 && h->horde->durationSeconds == 10 &&
            h->horde->extraZombies == 8, "admin horde values work without phase population");
    }
    populationEnabled = true;
}
}

int main()
{
    TestDelivery();
    std::cout << checks << " checks, " << failures << " failures\n";
    return failures ? 1 : 0;
}
