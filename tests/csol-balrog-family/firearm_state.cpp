// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/weapons/balrog7_state.hpp"
#include "../../native/csol/weapons/balrog1_state.hpp"
#include "../../native/csol/weapons/balrog5_state.hpp"
#include "../../native/csol/weapons/balrog9_state.hpp"
#include <bit>
#include <cstdio>
#include <limits>

namespace {
unsigned checks{}, failures{};
void Check(bool value) { ++checks; failures += !value; }
std::uint32_t Bits(float value) { return std::bit_cast<std::uint32_t>(value); }
}

int main(int argc, char** argv)
{
    namespace bg = csol::balrog;
    namespace g7 = bg::gun7;
    if (argc == 2 && std::string_view(argv[1]) == "--original15")
    {
        for (int family : {1, 5})
        for (float accuracy : {0.f, .24f, .8f, .9f})
        for (bool deadline : {false, true})
        for (bool byte : {false, true})
        for (bool grounded : {false, true})
        for (bool ducking : {false, true})
        for (float speed : {0.f, 130.f, 131.f})
        for (float fov : {90.f, 65.f, 74.f})
        {
            const bg::FirearmPrimaryInput input{accuracy, fov, speed, deadline, byte, grounded, ducking};
            const auto shot = family == 1 ? bg::gun1::Primary(bg::Balrog1Base, input) : bg::gun5::Primary(bg::Balrog5Base, input);
            std::printf("G %d %08x %d %d %d %d %.0f %.0f %08x %08x\n", family, Bits(accuracy),
                deadline, byte, grounded, ducking, speed, fov, Bits(shot.spread), Bits(shot.interval));
        }
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--original9")
    {
        for (int phase : {0, 1, 2, 3, 4, 5, 255})
        for (float now : {0.f, 10.f, 1000.f})
        for (float old : {0.f, 100.f})
        {
            bg::knife9::State state;
            state.phase = phase;
            for (auto& clock : state.clocks) clock = {old, old};
            const auto step = state.BeginSecondary();
            const auto duration = state.SecondaryDuration(step, 1.35f);
            for (unsigned i = 0; i != state.clocks.size(); ++i)
                if (step.clockMask & (1u << i)) state.SetClock(i, now, duration);
            std::printf("N %d %.0f %.0f %d %d", phase, now, old, state.phase, step.animation);
            for (const auto& clock : state.clocks) std::printf(" %08x %08x", Bits(clock.value), Bits(clock.delta));
            std::puts("");
        }
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--original")
    {
        for (float accuracy : {0.f, .24f, .8f, .9f})
        for (bool deadline : {false, true})
        for (bool byte : {false, true})
        for (bool grounded : {false, true})
        for (bool ducking : {false, true})
        for (float speed : {0.f, 195.f, 196.f})
        for (float fov : {90.f, 65.f, 74.f})
        {
            const g7::PrimaryInput input{accuracy, fov, speed, deadline, byte, grounded, ducking};
            const auto shot = g7::Primary(bg::Balrog7Base, input);
            std::printf("P %08x %d %d %d %d %.0f %.0f %08x %08x\n", Bits(accuracy),
                deadline, byte, grounded, ducking, speed, fov, Bits(shot.spread), Bits(shot.interval));
        }
        for (std::int32_t shots : {0, 1, 3, 10, -1, std::numeric_limits<std::int32_t>::max()})
        for (int clip : {0, 1, 120})
        for (bool armed : {false, true})
        {
            g7::State state{shots};
            state.charge.armed = armed;
            const auto result = state.BeginTrigger(clip);
            std::printf("T %d %d %d %d %d %d %08x\n", shots, clip, armed,
                state.shots, result.fire, result.explosion, Bits(result.accuracy));
        }
        return 0;
    }
    Check(g7::Id == 172 && g7::BId == 242 && g7::Clip == 120 && g7::Reserve == 240);
    Check(g7::AmmoCost == 200 && g7::AmmoBuyAmount == 30 && g7::MaxSpeed == 215.f);
    Check(g7::Find(172) && g7::Find(242) && !g7::Find(0) && !g7::Find(195));
    Check(g7::Find("weapon_balrog7")->id == 172);
    Check(g7::Find("weapon_balrog7b")->id == 242);
    Check(bg::gun1::Clip == 10 && bg::gun1::Reserve == 50 && bg::gun1::Weight == 7);
    Check(std::string_view(bg::gun1::Ammo) == "50bcs" && bg::gun1::AmmoCost == 90);
    Check(bg::gun5::Clip == 40 && bg::gun5::Reserve == 240 && bg::gun5::MaxSpeed == 230.f);
    for (int category : {0, 2, 17, 20, 27, 30, 33, 34, 35})
    {
        const bool target = category == 17 || category == 20 || category == 27 || category == 30 || category == 33 || category == 34;
        Check(bg::gun5::StackTarget(0, category) == target);
        Check(bg::gun5::StackTarget(-1, category));
    }
    bg::gun5::State stack;
    Check(!stack.Hit(7, 0, 2) && stack.stack.target == 0);
    Check(!stack.Hit(7, 0, 17) && stack.stack.target == 7);
    for (unsigned i = 1; i <= 15; ++i)
    {
        Check(stack.Hit(7, 0, 17) == (i == 15));
        Check(stack.stack.level == i / 3 && stack.stack.hits == i % 3);
    }
    Check(stack.Hit(7, 0, 17) && stack.stack.level == 5);
    Check(!stack.Hit(8, 0, 17) && stack.stack.level == 0 && stack.stack.hits == 0);
    const auto oldShot = stack.shots;
    Check(!stack.BeginTrigger(0) && stack.shots == oldShot + 1 && stack.accuracy > 0);
    for (int threshold : {7, 9, 11})
    {
        g7::State state;
        state.Deploy(threshold);
        Check(state.accuracy == .24f && !state.charge.armed);
        int explosions{};
        for (int round = 0; round != 4; ++round)
        for (int i = 0; i != threshold; ++i)
        {
            const auto shot = state.BeginTrigger(120);
            Check(shot.fire);
            Check(shot.explosion == (i == 0 && round > 0));
            explosions += shot.explosion;
            const bool draw = state.ShotCompleted();
            Check(draw == (i == threshold - 1));
            if (draw) state.SetNextThreshold(threshold);
        }
        Check(explosions == 3);
        const auto shots = state.shots;
        const auto accuracy = state.accuracy;
        state.Idle(11);
        Check(state.shots == shots && state.accuracy == accuracy);
        Check(state.charge.shots == 0 && state.charge.threshold == 11 && !state.charge.armed);
        state.charge.armed = true;
        const auto empty = state.BeginTrigger(0);
        Check(!empty.fire && empty.explosion && state.shots == shots + 1);
        Check(state.charge.armed);
        state.ReloadCompleted(7);
        Check(state.shots == 0 && state.accuracy == .24f && !state.charge.armed);
    }
    for (bool grounded : {false, true})
    for (bool moving : {false, true})
    for (bool zoomed : {false, true})
    for (bool ducking : {false, true})
    {
        const unsigned expected = !grounded ? 0 : moving ? 1 : zoomed ? 4 : ducking ? 2 : 3;
        Check(&g7::Recoil(bg::Balrog7Base, grounded, moving ? 1.f : 0.f, zoomed, ducking) ==
            &bg::Balrog7Base.kickBackByPosture7[expected]);
    }
    for (float speed : {195.f, 196.f})
    {
        const auto p = g7::Primary(bg::Balrog7Base, {.accuracy=.24f,.fov=90,.speed=speed,.grounded=true});
        Check(p.spread == (speed == 195 ? .021f : .035f + .03f * .24f));
        Check(p.interval == .115f);
    }
    // An intermediate FOV changes rate, but only exact ZoomFov changes the
    // ordinary stationary spread. Original 10FFE1A0's two comparisons differ.
    Check(g7::Primary(bg::Balrog7Base, {.accuracy=.24f,.fov=74,.grounded=true}).spread == .021f);
    Check(g7::Primary(bg::Balrog7Base, {.accuracy=.24f,.fov=74,.grounded=true,.ducking=true}).spread ==
        float(double(.01f) + float(double(.02f) * .24f)));
    std::printf("{\"checks\":%u,\"failures\":%u}\n", checks, failures);
    return failures ? 1 : 0;
}
