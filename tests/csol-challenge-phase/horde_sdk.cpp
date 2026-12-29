// SPDX-License-Identifier: GPL-3.0-or-later
// Actual GameRules, wave controller, factory and messages on controlled engine edges.
#define CSOL_PHASE_SDK_LIBRARY
#include "sdk.cpp"
#include "../../native/csol/scenario/custom/horde_tips.hpp"

namespace
{
using namespace phase_sdk;
void LongWave(std::map<std::string, std::string>& files)
{
    PopulationResources(files);
    files["maps/zbs_wave_zs_deadend.cso"] = difficulty_test::Encrypt(
        "waveID,spawnPoint,startTime,endTime,intervalTime,zombi,zombiRatio,eventmessage\r\n"
        "1,1,0,1200,1,1,1,\r\n");
}

void DenseWave(std::map<std::string, std::string>& files)
{
    PopulationResources(files);
    std::string table = "waveID,spawnPoint,startTime,endTime,intervalTime,zombi,zombiRatio,eventmessage\r\n";
    for (int point = 1; point <= 6; ++point)
        table += "1," + std::to_string(point) + ",0,1200,1,1,1,\r\n";
    files["maps/zbs_wave_zs_deadend.cso"] = difficulty_test::Encrypt(table);
}

void ScriptAndBlockedWave(std::map<std::string, std::string>& files)
{
    PopulationResources(files);
    files["maps/zbs_wave_zs_deadend.cso"] = difficulty_test::Encrypt(
        "waveID,spawnPoint,startTime,endTime,intervalTime,zombi,zombiRatio,eventmessage\r\n"
        "1,1,0,1200,1,1,1,\r\n"
        "1,2,16,16,0,1,1,\r\n");
}

void RunHorde(std::string_view mode)
{
    const bool phases = mode == "phases";
    Settings(phases);
    Case c(mode == "dense" ? DenseWave : mode == "script" ? ScriptAndBlockedWave : LongWave);
    NativeActor(c);
    Restart(c);
    auto& map = c.f.session->Map();
    auto& pool = c.f.session->Monsters();
    auto& points = map.SpawnPoints().Points();
    const auto* marker = points.FindMonsterPoint(TERRORIST, 1);
    Require(marker != nullptr, "map contains the fixture marker");
    const auto spawn = marker->point;
    const auto tipId = c.f.engine.messages.at("HudTextArgs");
    const auto tips = [&]()
    {
        std::vector<std::string> result;
        for (const auto& p : c.packets)
        {
            if (p.id != tipId || p.bytes.size() < 9) continue;
            const std::string_view text(reinterpret_cast<const char*>(p.bytes.data()), p.bytes.size() - 3);
            if (!text.starts_with("TIPS  ")) continue;
            Require(p.destination == MSG_ALL && p.receiver == 0 && p.bytes[p.bytes.size()-3] == std::byte{} &&
                p.bytes[p.bytes.size()-2] == std::byte{1} && p.bytes.back() == std::byte{} &&
                p.bytes.size() <= 192, "one reliable zero-argument HUD hint for the whole team");
            result.emplace_back(text);
        }
        return result;
    };
    auto& engine = c.f.engine;
    const auto retire = [&](std::size_t left)
    {
        for (std::size_t i = 0; i < pool.Capacity && pool.ActiveCount() > left; ++i)
            if (auto* m = pool.At(i); m && pool.Borrowed(*m))
                Require(pool.BeginDeath(*m, gpGlobals->time + 1, points) && pool.Free(*m), "release slot through death");
        Require(pool.ActiveCount() == left, "retire exactly the requested number");
    };
    Tick(c, 120);
    auto& waves = map.Round().Waves();
    const Vector outside = c.player.pev->origin;
    c.player.pev->origin = Vector(4, 0, 0);
    for (int i = 0; i < gpGlobals->maxClients && waves.ActiveWaves().empty(); ++i)
        Tick(c, 120 + float(i + 1) / 1024);
    c.player.pev->origin = outside;
    Require(waves.ActiveWaves().size() == 1, "player scan activates authored repeating wave");
    points.RegisterMonsterPoint(spawn, mode == "blocked" || mode == "script" || mode == "expire" ? 1 : 1000);
    if (mode == "dense" || mode == "script")
        for (int id = 2; id <= (mode == "dense" ? 6 : 2); ++id)
        {
            auto extra = spawn;
            extra.id = id;
            extra.origin[0] = float(id - 1) * 88;
            points.RegisterMonsterPoint(extra, 1000);
        }
    hordeDraws = 0;
    hordeDraw = .049f;
    g_engfuncs.pfnRandomFloat = [](float lo, float hi)
    {
        if (lo == 0 && hi == 1) { ++hordeDraws; return hordeDraw; }
        return lo + (hi - lo) * .5f;
    };
    auto tick = [&](int second)
    {
        Tick(c, 120.625f + second);
        // Move existing occupants clear, while still exercising the real occupancy refresh and point quota.
        for (std::size_t i = 0; i < pool.Capacity; ++i)
            if (auto* monster = pool.At(i); monster && pool.Borrowed(*monster))
                monster->pev->origin = Vector(300 + float(i % 20) * 64, 200 + float(i / 20) * 64, 128);
        Require(pool.ActiveCount() == pool.CategoryCount(0), "this fixture only schedules ordinary monsters");
        if (second == 39 || second % 15 == 0 || pool.ActiveCount() >= 199)
            std::cout << "elapsed=" << second << " active=" << pool.ActiveCount() << " draws=" << hordeDraws
                << " tips=" << tips().size() << '\n';
    };
    if (mode == "dense")
    {
        for (int i = 0; i < 15; ++i) tick(i);
        Expect(pool.ActiveCount() == 39 && hordeDraws == 0 && tips().empty(), "six repeating rows share the normal cap");
        tick(15);
        Expect(hordeDraws == 1 && tips().size() == 1 && pool.ActiveCount() == 45,
            "six simultaneous ordinary spawns use a single draw and tip");
        for (int i = 16; i < 45; ++i) tick(i);
        Expect(pool.ActiveCount() == 200 && tips().size() == 1 && hordeDraws == 1,
            "six real points reach 200 but never 201 in the default 30 seconds");
        retire(199); tick(45);
        Expect(pool.ActiveCount() == 199, "no horde refill at the default deadline");
        retire(38); tick(46);
        Expect(pool.ActiveCount() == 39, "one regular refill across six points");
        return;
    }
    if (mode == "rotation")
    {
        // Drive real wave spawns on a short fixture clock. Cosmetic draws
        // must leave the engine's horde lottery untouched.
        engine.Set("csol_custom_horde_interval_seconds", "2");
        engine.Set("csol_custom_horde_duration_seconds", "2");
        constexpr auto count = custom::HordeTips.size();
        for (int i = 0; i <= int(count * 8 + 2); ++i)
        {
            tick(i);
            if (pool.ActiveCount() > 10) retire(0);
        }
        const auto lines = tips();
        Expect(lines.size() == 2 * count + 1 && hordeDraws == lines.size(),
            "one draw and one reliable line per successful event");
        for (std::size_t i = 0; i < lines.size(); ++i)
        {
            const auto& text = lines[i];
            const auto begin = lines.begin() + i - i % count;
            Expect((!i || lines[i - 1] != text) &&
                std::find(begin, lines.begin() + i, text) == lines.begin() + i &&
                std::count_if(custom::HordeTips.begin(), custom::HordeTips.end(),
                    [&](const auto& tip) { return tip.wire == text; }) == 1,
                "each horde line occurs once per rotation, without boundary repeats");
        }
        return;
    }
    if (mode == "phases")
    {
        engine.Set("csol_custom_horde_interval_seconds", "2");
        engine.Set("csol_custom_horde_duration_seconds", "2");
        tick(0); tick(1); tick(2);
        Expect(Read(c).time.phase == custom::Phase::Dusk && tips().size() == 1 && hordeDraws == 1,
            "noon cooldown reaches its first deadline during dusk");
        tick(3); tick(4); tick(5); tick(6);
        Expect(Read(c).time.phase == custom::Phase::Night && tips().size() == 2 && hordeDraws == 2,
            "dusk expiry and cooldown survive entry to night");
        engine.Set("csol_custom_horde_duration_seconds", "300");
        tick(275);
        Expect(Read(c).time.phase == custom::Phase::Dawn && tips().size() == 2 && hordeDraws == 2,
            "dawn preserves a running horde without another tip");
        engine.Set("csol_custom_horde_duration_seconds", "2");
        tick(276);
        Expect(Read(c).time.phase == custom::Phase::Dawn && tips().size() == 3 && hordeDraws == 3,
            "a missed deadline makes a single draw during dawn");
        // A missed authored deadline advances the row to the next second.
        // It is not a spawn or lottery opportunity (WaveRunner::AdvanceRow).
        tick(304);
        Expect(hordeDraws == 3 && tips().size() == 3, "a missed interval never rolls or catches up");
        tick(305);
        Expect(Read(c).time.phase == custom::Phase::Noon && tips().size() == 4 && hordeDraws == 4,
            "a new cycle can trigger at noon");
        engine.Set("csol_custom_time_cycle", "0"); tick(306);
        engine.Set("csol_custom_time_cycle", "1"); tick(307);
        Expect(tips().size() == 4 && hordeDraws == 4, "time toggles never reannounce");
        return;
    }
    if (mode == "off") engine.Set("csol_custom_random_horde", "0");
    if (mode == "override") engine.Set("csol_custom_horde_interval_seconds", "60");
    if (mode == "miss") hordeDraw = .05f;
    for (int i = 0; i < 15; ++i) tick(i);
    Expect(hordeDraws == 0 && tips().empty(), "no early draw, independent of the day/night clock");
    tick(15);
    if (mode == "off" || mode == "override" || mode == "miss")
    {
        const bool miss = mode == "miss";
        for (int i = 16; i < 60; ++i)
        {
            Expect(hordeDraws == (miss ? (i - 1) / 15 : 0) && tips().empty(),
                "disabled, override or exact five-percent boundary respects the next opportunity");
            tick(i);
        }
        Expect(pool.ActiveCount() == 39 && tips().empty() && hordeDraws == (miss ? 3 : 0),
            "regular waves stop at 39 and do not announce a miss");
        hordeDraw = .049f;
        tick(60);
        const bool off = mode == "off";
        Expect(hordeDraws == (off ? 0 : miss ? 4 : 1) && pool.ActiveCount() == (off ? 39 : 40) &&
            tips().size() == (off ? 0 : 1), "fourth default draw or first manual draw at 60 seconds");
        return;
    }
    Expect(hordeDraws == 1, "one chance at fifteen seconds with both time and population disabled");
    if (mode == "script")
    {
        tick(16);
        Expect(pool.ActiveCount() == 2 && tips().empty(), "a one-shot on the other point is not a horde spawn");
        retire(0); tick(17);
        Expect(pool.ActiveCount() == 1 && tips().size() == 1, "only the repeating row announces the horde");
        return;
    }
    if (mode == "expire")
    {
        for (int i = 16; i <= 45; ++i) tick(i);
        retire(0); tick(46);
        Expect(pool.ActiveCount() == 1 && tips().empty(), "expiry cancels an entirely blocked announcement");
        tick(59);
        Expect(hordeDraws == 1 && tips().empty(), "skipped frames do not draw immediately");
        tick(60);
        Expect(hordeDraws == 2 && tips().empty(), "a second event waits behind the blocked point");
        engine.Set("csol_custom_random_horde","0"); retire(0);tick(61);
        Expect(hordeDraws == 2 && tips().empty(), "disabling cancels a blocked second event");
        engine.Set("csol_custom_random_horde","1");tick(62);tick(76);
        Expect(hordeDraws == 2 && tips().empty(), "re-enabling starts a fresh interval");
        retire(0);tick(77);
        Expect(hordeDraws == 3 && tips().size() == 1, "a new event runs after re-enabled cooldown");
        return;
    }
    if (mode == "blocked")
    {
        Expect(pool.ActiveCount() == 1 && tips().empty(), "a blocked spawn cannot announce a horde");
        retire(0); tick(16);
        Expect(pool.ActiveCount() == 1 && tips().size() == 1, "announce the first successful spawn after quota returns");
        tick(17);
        Expect(tips().size() == 1 && hordeDraws == 1, "no second tip while the point is full");
        return;
    }
    Expect(pool.ActiveCount() == 16 && tips().size() == 1, "the first real horde spawn is announced");
    if (mode == "full")
    {
        engine.Set("csol_custom_horde_duration_seconds", "240");
        for (int i = 16; i <= 222; ++i) tick(i);
        Expect(pool.ActiveCount() == 200 && hordeDraws == 1 && tips().size() == 1,
            "200 real wave spawns, no 201st and no repeated tip");
        engine.Set("csol_custom_random_horde", "0"); tick(223);
        Expect(pool.ActiveCount() == 200, "disabling never despawns survivors");
        retire(40); tick(224);
        Expect(pool.ActiveCount() == 40, "no refill over the restored ordinary budget");
        retire(38); tick(225);
        Expect(pool.ActiveCount() == 39, "ordinary refill resumes below the original cap");
        return;
    }
    for (int i = 16; i < 45; ++i) tick(i);
    Expect(pool.ActiveCount() == 45 && tips().size() == 1, "all thirty seconds use authored wave cadence");
    tick(45);
    Expect(pool.ActiveCount() == 45, "at exact expiry over-limit survivors remain, with no new borrow");
    retire(38); tick(46);
    Expect(pool.ActiveCount() == 39, "natural deaths restore ordinary refill");
    tick(59);
    Expect(tips().size() == 1 && hordeDraws == 1, "another draw waits fifteen seconds from expiry");
    tick(60);
    const auto lines = tips();
    Expect(pool.ActiveCount() == 40 && hordeDraws == 2 && lines.size() == 2 && lines[0] != lines[1],
        "the next event has one different joke");
}
}

int main(int argc, char** argv)
{
    try
    {
        sdk_test::Require(argc == 2, "one horde SDK group");
        const std::string_view mode(argv[1]);
        sdk_test::Require(mode == "default" || mode == "off" || mode == "miss" || mode == "phases" ||
            mode == "full" || mode == "override" || mode == "blocked" || mode == "script" || mode == "expire" || mode == "dense" ||
            mode == "rotation", "known horde SDK group");
        RunHorde(mode);
    }
    catch (const std::exception& error) { ++sdk_test::failures; std::cerr << "ERROR " << error.what() << '\n'; }
    std::cout << "behaviorChecks=" << kick_test::behaviorChecks << " checks=" << sdk_test::checks
        << " failures=" << sdk_test::failures << '\n';
    return sdk_test::failures ? 1 : 0;
}
