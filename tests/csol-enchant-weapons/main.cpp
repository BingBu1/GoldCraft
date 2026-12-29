// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/scenario/custom/ammo_enchant.hpp"
#include "../../native/csol/weapons/balrog_state.hpp"
#include "../../native/guest/cof/famas_reload.hpp"
#include "../../native/guest/cof/g43_control.hpp"
#include "../../native/guest/cof/m16_control.hpp"
#include "../../native/guest/cof/server/player_animation.hpp"
#include "../../native/guest/cof/shotgun_frame.hpp"
#include "../../native/guest/cof/round_reload.hpp"
#include "../../native/guest/cof/shotgun_shot.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace
{
using namespace guest::cof;
unsigned checks{};
void Check(bool ok, int line)
{
    if (!ok) { std::fprintf(stderr, "failed at line %d\n", line); std::exit(1); }
    ++checks;
}
#define CHECK(expr) Check((expr), __LINE__)

struct Observation
{
    MagazineReload transferred{};
    int calls{};
    static void Record(void* p, const MagazineReload& state) noexcept
    {
        auto& observer = *static_cast<Observation*>(p);
        observer.transferred = state;
        ++observer.calls;
    }
};

void MagazineTransfer()
{
    for (int capacity : {5, 8, 10, 13, 15, 18, 20, 30, 35, 80, 120})
    for (int clip = 0; clip <= capacity + 2; ++clip)
    for (int reserve : {0, 1, capacity / 2, capacity, 320})
    for (bool free : {false, true})
    {
        MagazineReload state{clip, reserve, 10, true};
        Observation seen;
        auto commit = [&](float now, unsigned flags)
        {
            return CommitMagazineReload(state, capacity, flags, now, Observation::Record, &seen, free);
        };
        CHECK(commit(9.99f, 0).status == ReloadCommitStatus::Pending);
        CHECK(commit(10, 0x20).status == ReloadCommitStatus::Pending);
        CHECK(!seen.calls && state.clip == clip && state.reserve == reserve && state.loading);
        const int space = std::max(0, capacity - clip);
        const int rounds = free ? space : std::min(space, reserve);
        const auto result = commit(10, 0);
        CHECK(result.status == ReloadCommitStatus::Committed && result.rounds == rounds);
        CHECK(state.clip == clip + rounds && state.reserve == reserve - (free ? 0 : rounds));
        CHECK(!state.loading && seen.calls == 1 && seen.transferred.loading);
        CHECK(seen.transferred.clip == state.clip && seen.transferred.reserve == state.reserve);
        CHECK(commit(10.2f, 0).status == ReloadCommitStatus::Pending && seen.calls == 1);
        MagazineReload famas{clip, reserve, 10, true};
        CHECK(CommitFamasReload(famas, capacity, 0, 10).rounds == space);
        CHECK(famas.clip == std::max(clip, capacity) && famas.reserve == reserve && !famas.loading);
    }
    for (bool free : {false, true})
    {
        MagazineReload invalid{1, -1, 0, true};
        CHECK(CommitMagazineReload(invalid, 5, 0, 0, nullptr, nullptr, free).status == ReloadCommitStatus::Invalid);
        CHECK(invalid.clip == 1 && invalid.reserve == -1 && invalid.loading);
        invalid.reserve = 1;
        CHECK(CommitMagazineReload(invalid, 5, 0, std::numeric_limits<float>::quiet_NaN(),
            nullptr, nullptr, free).status == ReloadCommitStatus::Invalid);
        CHECK(CommitMagazineReload(invalid, 0, 0, 10, nullptr, nullptr, free).status == ReloadCommitStatus::Invalid);
    }
}

struct Clock
{
    float now{5};
    bool active{true};
    int events{}, requests{}, ends{}, aborted{}, scheduled{};
    unsigned pressed{};
    static Clock& Get(void* p) noexcept { return *static_cast<Clock*>(p); }
    static bool Current(void* p) noexcept { return Get(p).active; }
    static float Time(void* p) noexcept { return Get(p).now; }
    template<class T> static bool Event(void* p, const T&) noexcept { ++Get(p).events; return true; }
    static bool Control(void* p, const ShotgunControlEvent& event) noexcept
    {
        auto& s = Get(p);
        using E = ShotgunControlEventKind;
        if (event.kind == E::ScheduleShellInsert) ++s.scheduled;
        if (event.kind == E::PlayerReloadEndLoaded || event.kind == E::PlayerReloadEndEmpty) ++s.ends;
        if (event.kind == E::PlayerReloadEndAbort) ++s.aborted;
        return true;
    }
};

void ReloadStart()
{
    MagazineSequenceTimes times;
    times.present = ~std::uint64_t{};
    times.duration.fill(1);
    for (bool free : {false, true})
    for (int reserve : {0, 1, 50})
    for (int kind = 0; kind < 7; ++kind)
    {
        constexpr int capacities[] = {15, 8, 18, 30, 30, 10, 20};
        const int capacity = capacities[kind];
        for (int clip : {0, 1, capacity - 1, capacity, capacity + 1})
        {
            Clock clock;
            M16ControlState rifle;
            auto& state = rifle.action;
            state.clip = clip; state.reserve = reserve;
            bool started{};
            if (kind < 3)
            {
                constexpr Pistol pistols[] = {Pistol::Glock, Pistol::P345, Pistol::VP70};
                const MagazineActionHost host{&clock, Clock::Current, Clock::Event<MagazineEvent>};
                started = StartMagazineReload(pistols[kind], state, 5, times, host, .5f, free)
                    == MagazineActionResult::Applied;
            }
            else if (kind < 5)
            {
                const MagazineActionHost host{&clock, Clock::Current, Clock::Event<MagazineEvent>};
                started = StartAutomaticMagazineReload(kind == 3 ? server::LongGun::TMP : server::LongGun::MP5,
                    state, 5, times, host, .5f, free) == MagazineActionResult::Applied;
            }
            else if (kind == 5)
            {
                const G43ControlHost host{&clock, Clock::Current, Clock::Time, Clock::Event<G43ControlEvent>};
                started = StartG43MagazineReload(state, times, host, .5f, free) == G43ControlResult::Applied;
            }
            else
            {
                const M16ControlHost host{&clock, Clock::Current, Clock::Time, Clock::Event<M16ControlEvent>};
                started = StartM16MagazineReload(rifle, times, host, .5f, free) == M16ControlResult::Applied;
            }
            CHECK(started == (clip < capacity && (free || reserve > 0)));
            CHECK(state.reserve == reserve && state.loading == started);
            CHECK(state.clip == (started ? 0 : clip) && clock.events == (started ? 2 : 0));
            if (!started) continue;
            CHECK(state.primary == 5.5f && state.secondary == 5.5f && state.ownerAttack == 5.5f);
            // The enchant can be changed during the animation. Commit must
            // re-evaluate the allowance instead of keeping the start value.
            MagazineReload commit{state.clip, state.reserve, state.ownerAttack, state.loading};
            const int loaded = free ? std::min(reserve, capacity) : capacity;
            CHECK(CommitMagazineReload(commit, capacity, 0, 5.5f, nullptr, nullptr, !free).rounds == loaded);
            CHECK(commit.reserve == reserve - (free ? loaded : 0));
        }
    }
}

void AutoReload()
{
    for (bool free : {false, true})
    for (bool pending : {false, true})
    for (bool blocked : {false, true})
    for (int reserve : {0, 1})
    {
        Clock clock;
        MagazineActionState state;
        state.reserve = reserve;
        state.pendingReload = pending;
        state.primary = blocked ? 5.01f : 5.f;
        const bool eligible = !blocked && (reserve || free);
        CHECK(EmptyReloadReady(state, 5, free) == eligible);
        const M16InputHost host{&clock, Clock::Current, Clock::Time,
            [](void*, M16InputOwner& o) noexcept { o = {}; return true; },
            [](void* p, M16InputEvent e) noexcept
            { if (e == M16InputEvent::Reload) ++Clock::Get(p).requests; return true; }};
        int empty{};
        CHECK(DispatchM16FrameInput(state, empty, host, free) == M16ControlResult::Applied);
        CHECK(clock.requests == (eligible && !pending));
        clock.active = false;
        CHECK(DispatchM16FrameInput(state, empty, host, free) == M16ControlResult::Cancelled);
        CHECK(clock.requests == (eligible && !pending));
    }
}

void TubeReload()
{
    for (bool free : {false, true})
    for (int reserve : {0, 1, 15})
    for (int clip : {0, 1, ShotgunCapacity - 1, ShotgunCapacity})
    for (bool interrupt : {false, true})
    {
        Clock clock;
        ShotgunShotState shot{};
        auto& state = shot.action;
        state.clip = clip; state.reserve = reserve;
        const ShotgunControlHost control{&clock, Clock::Current, Clock::Time, Clock::Control, ShotgunCapacity, free};
        const auto begin = StartShotgunReload(state, control, .5f);
        if (clip == ShotgunCapacity || (!free && !reserve))
        {
            CHECK(begin == ShotgunControlResult::Ineligible && !state.reloadStage && !state.inserted);
            continue;
        }
        CHECK(begin == ShotgunControlResult::Applied && state.reloadStage == 1 && !state.inserted);
        const ShotgunFrameHost host{&clock, Clock::Current, Clock::Time,
            [](void* p, ShotgunFrameOwner& o) noexcept { o = {}; o.pressed = Clock::Get(p).pressed; return true; },
            [](void* p, ShotgunFrameEvent e, int) noexcept
            { if (e == ShotgunFrameEvent::Reload) ++Clock::Get(p).requests; return true; },
            [](void*, float& duration) noexcept { duration = 1; return true; },
            Clock::Control, ShotgunCapacity, free};
        float deadline{};
        int loaded{};
        while (state.reloadStage && loaded <= ShotgunCapacity)
        {
            clock.now = state.idle + .1f;
            clock.pressed = interrupt && loaded ? 1 : 0;
            const int requests = clock.requests;
            CHECK(AdvanceShotgunDerivedFrame(shot, deadline, host) == ShotgunControlResult::Applied);
            if (!state.reloadStage) break;
            CHECK(clock.requests == requests + 1);
            CHECK(StartShotgunReload(state, control) == ShotgunControlResult::Applied);
            CHECK(state.reloadStage == 2 && clock.scheduled == loaded + 1);
            InsertShotgunShell(state, free);
            ++loaded;
            CHECK(state.reloadStage == 1 && state.inserted && state.clip == clip + loaded);
            CHECK(state.reserve == reserve - (free ? 0 : loaded));
        }
        CHECK(loaded == (interrupt ? 1 : std::min(ShotgunCapacity - clip, free ? ShotgunCapacity : reserve)));
        CHECK(!state.reloadStage && !state.inserted && clock.ends + clock.aborted == 1);
        CHECK(clock.aborted == (interrupt && clip > 0));
    }
}

void IndividualReload()
{
    for (int clip : {0, 1, 3, 4, 5, 6})
    for (int reserve : {0, 1, 7})
    for (bool free : {false, true})
    for (bool cancel : {false, true})
    {
        SingleRoundReload reload{};
        int actualClip = clip, actualReserve = reserve;
        const bool loaded = clip < 5 && (reserve || free);
        CHECK(reload.Insert(actualClip, actualReserve, 5, free) == loaded);
        CHECK(actualClip == clip + loaded && actualReserve == reserve - (loaded && !free));
        // Losing the remaining reserve or the free reload perk cannot invent a
        // completion, nor undo a previous round already committed to the clip.
        actualReserve = 0;
        CHECK(!reload.Insert(actualClip, actualReserve, 5, false));
        CHECK(reload.Finish(cancel) == (loaded && !cancel));
        CHECK(!reload.Finish(false));
        // An unrelated skill raising the clip before the first insert does not
        // count as this weapon completing its own reload.
        actualClip = 5;
        CHECK(!reload.Insert(actualClip, actualReserve, 5, true));
        CHECK(!reload.Finish(false) && actualClip == 5 && actualReserve == 0);
    }
    SingleRoundReload partial{};
    int clip = 0, reserve = 2;
    CHECK(partial.Insert(clip, reserve, 5, false));
    CHECK(partial.Insert(clip, reserve, 5, false));
    CHECK(clip == 2 && !reserve && partial.Finish(false));
    CHECK(!partial.Finish(false));
}

void RateAndBcs()
{
    using csol::scenario::enchant::CombinedTime;
    CHECK(CombinedTime(.8f, .5f) == .4f);
    CHECK(CombinedTime(.5f, .5f) == 1.f / 3);
    CHECK(CombinedTime(.2f, .5f) == .2f);
    CHECK(CombinedTime(.8f, 1.f) == .8f);
    CHECK(CombinedTime(1.f, .5f) == .5f);
    using namespace csol::balrog;
    Balrog3State ordinary, paid;
    ordinary.shots = paid.shots = int(Balrog3Base.bcsLimit);
    int clip = 3, reserve = 0;
    const auto dry = ordinary.BeginTrigger(clip, reserve);
    CHECK(dry.fire && !dry.bcs);
    ordinary.Consume(clip, reserve);
    CHECK(clip == 2 && !reserve);
    const auto bcs = paid.BeginTrigger(clip, 1);
    CHECK(bcs.fire && bcs.bcs);
    reserve = 1;
    paid.Consume(clip, reserve);
    CHECK(clip == 2 && !reserve);
    CHECK(!paid.BeginTrigger(0, 1).fire);
}
}

int main()
{
    MagazineTransfer();
    ReloadStart();
    AutoReload();
    TubeReload();
    IndividualReload();
    RateAndBcs();
    std::printf("PASS: %u checks, magazine transfers, reload starts, automatic reload, tube and cylinder inserts, timing and BCS\n", checks);
}
