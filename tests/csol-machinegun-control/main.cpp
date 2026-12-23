// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/weapons/machinegun_control.hpp"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <source_location>
#include <string>
#include <string_view>

namespace mg = csol::machineguns;
using mg::RotarySequence;
using enum RotarySequence;

namespace
{
int checks{};

void Check(bool ok, int id = 0, std::source_location at = std::source_location::current())
{
    if (!ok)
    {
        std::fprintf(stderr, "Machinegun %d failed at line %u\n", id, at.line());
        std::exit(EXIT_FAILURE);
    }
    ++checks;
}

bool SameKick(const mg::Kick& a, const mg::Kick& b)
{
    return a.pitch == b.pitch && a.yaw == b.yaw && a.pitchGrowth == b.pitchGrowth &&
           a.yawGrowth == b.yawGrowth && a.pitchLimit == b.pitchLimit &&
           a.yawLimit == b.yawLimit && a.turnOdds == b.turnOdds;
}

void CheckPose(const mg::Variant& v, bool rotary)
{
    constexpr mg::Kick belt[]{
        {.825f,.35f,.35f,.035f,4.f,3.5f,9}, {.7f,.3f,.225f,.02f,3.5f,2.f,9},
        {1.25f,.5f,.375f,.065f,4.f,3.f,8}, {1.8f,.65f,.45f,.125f,5.f,3.5f,8}
    };
    constexpr mg::Kick barrel[]{
        {.2f,.05f,.035f,.015f,2.f,1.25f,0}, {.175f,.04f,.03f,.01f,1.5f,1.f,0},
        {.3f,.075f,.05f,.02f,2.5f,1.5f,0}, {1.f,.4f,.2f,.15f,3.f,2.f,0}
    };
    // Index bits: ducking, moving, airborne. Movement overrides crouch.
    constexpr int pose[]{0,1,2,2,3,3,3,3};
    for (int mask = 0; mask != 8; ++mask)
    {
        const auto got = mg::Recoil(v, !(mask & 4), mask & 2, mask & 1);
        Check(SameKick(got, (rotary ? barrel : belt)[pose[mask]]), v.id);
    }
    for (float a : {0.f, .2f, .5f, 1.f, 2.5f})
    {
        const float still = rotary ? .025f + .01f*a : .04f*a;
        const float moving = rotary ? .04f + .02f*a : .045f + .095f*a;
        const float airborne = rotary ? .05f + .1f*a : .065f + .75f*a;
        Check(mg::Spread(v, a, true, 0.f, false) == still, v.id);
        Check(mg::Spread(v, a, true, .001f, false) == (rotary ? moving : still), v.id);
        Check(mg::Spread(v, a, true, 19600.f, false) == (rotary ? moving : still), v.id);
        Check(mg::Spread(v, a, true, 19601.f, false) == moving, v.id);
        const float low = std::nextafter(19600.f, 19601.f);
        const float high = std::nextafter(low, 19601.f);
        Check(static_cast<float>(std::sqrt(double(low))) == 140.f &&
            static_cast<float>(std::sqrt(double(high))) > 140.f, v.id);
        Check(mg::Spread(v, a, true, low, false) == (rotary ? moving : still), v.id);
        Check(mg::Spread(v, a, true, high, false) == moving, v.id);
        Check(mg::Spread(v, a, false, 0.f, false) == airborne, v.id);
        Check(mg::Spread(v, a, false, 19601.f, false) == airborne, v.id);
        Check(mg::Spread(v, a, true, 0.f, true) == still, v.id);
        Check(mg::Spread(v, a, true, high, true) == (rotary ? moving : still), v.id);
        Check(mg::Spread(v, a, false, high, true) == (rotary ? airborne : still), v.id);
    }
    // The MG3 increments first. M134 uses the count before the shot.
    constexpr int cubes[]{0,1,8,27,64,125,216,343};
    for (int n = 0; n <= 255; ++n)
    {
        const float expected = rotary
            ? (n >= 7 ? 2.5f : .4f + cubes[n] / 160.f)
            : (n >= 4 ? 1.f : .4f + cubes[n+1] / 170.f);
        Check(mg::AccuracyAfterTrigger(v, n) == expected, v.id);
    }
}

void CheckVariants()
{
    struct Expected
    {
        int id;
        const char *name, *model;
        std::array<int,3> damage;
        bool rotary, christmas;
        float reloadSpeed;
    };
    constexpr Expected data[]{
        {45,"weapon_mg3","mg3",{34,34,81},false,false,220.f},
        {77,"weapon_mg3xmas","mg3_xmas",{34,80,96},false,true,220.f},
        {59,"weapon_m134","m134",{38,38,38},true,false,80.f},
        {76,"weapon_m134xmas","m134_xmas",{38,72,72},true,true,38.f}
    };
    Check(std::size(mg::Variants) == std::size(data));
    for (auto [id,name,model,damage,rotary,christmas,reloadSpeed] : data)
    {
        const auto* variant = mg::Find(id);
        Check(variant && variant == &mg::FromEvent(rotary, christmas), id);
        const auto& v = *variant;
        Check(std::string_view(v.classname) == name && v.damage == damage, id);
        Check(mg::Rotary(v) == rotary && mg::Christmas(v) == christmas, id);
        Check(v.viewModel == std::string("models/v_") + model + ".mdl", id);
        Check(v.playerModel == std::string("models/p_") + model + ".mdl", id);
        Check(v.worldModel == std::string("models/w_") + model + ".mdl", id);
        Check(v.hudFile == std::string("sprites/csol/") + name + "_v2.txt", id);
        Check(mg::CycleTime(v) == (rotary ? .06f : .09f), id);
        Check(mg::ReloadTime(v) == (rotary ? 5.f : 4.7f), id);
        Check(mg::RangeModifier(v) == (rotary ? .94f : .98f), id);
        Check(mg::InitialAccuracy(v) == (rotary ? 0.f : .2f), id);
        Check(mg::DeployTime(v) == (rotary ? 1.f : .75f), id);
        Check(mg::DeployIdle(v) == (rotary ? 1.f : 1.5f), id);
        Check(mg::DrawAnimation(v) == (rotary ? 1 : 4), id);
        Check(mg::ReloadAnimation(v) == (rotary ? 2 : 3), id);
        const float speeds[]{160.f,160.f,reloadSpeed,60.f,60.f,160.f,60.f,160.f};
        for (int sequence = 0; sequence != 8; ++sequence)
            Check(mg::MaxSpeed(v, sequence) == (rotary ? speeds[sequence] : 220.f), id);
        CheckPose(v,rotary);
    }
    for (int invalid : {-1,0,44,46,58,60,75,78,255})
        Check(mg::Find(invalid) == nullptr, invalid);
    Check(mg::Clip == 200 && mg::Reserve == 200 && mg::AmmoCost == 60 && mg::AmmoBuyAmount == 30);
    Check(mg::ShotDistance == 8192.f && mg::ShotPenetrations == 2);
    Check(mg::PenetrationDistance == 4000.f && mg::PenetrationPower == 35);
    Check(mg::SpinAudibleDistance == 512.f && mg::SpinSoundBytes == 3);
    constexpr int volume[]{255,191,127,63,0};
    for (int i = 0; i != 5; ++i) Check(mg::SpinVolume(128.f * i) == volume[i]);
    for (int invalid : {std::numeric_limits<int>::min(),-1,8,255,std::numeric_limits<int>::max()})
        Check(mg::DecodeSequence(invalid) == Idle);
}
}

int main()
{
    CheckVariants();
    // Original x86 MP 110EB9B0 and 110F1060 share these transition rules.
    struct Step
    {
        RotarySequence before;
        bool held, elapsed, loaded;
        mg::RotaryAction expected;
    };
    constexpr std::array steps{
        Step{Idle, true, false, true, {Starting, 1.f}},
        Step{Idle, true, false, false, {Idle}},
        Step{Draw, true, true, true, {Idle}},
        Step{Reload, true, false, true, {Reload}},
        Step{Reload, true, true, true, {Idle}},
        Step{Starting, true, false, true, {Starting}},
        Step{Starting, true, true, true, {Firing, 0.f, true}},
        Step{Starting, false, false, true, {Aborting, 1.f}},
        Step{Starting, false, true, true, {Aborting, 1.f}},
        Step{Firing, true, false, true, {Firing, 0.f, true}},
        Step{Firing, true, false, false, {Stopping, 1.f, false, true}},
        Step{Firing, false, false, true, {Stopping, 1.f, false, true}},
        Step{Stopping, false, false, true, {Stopping}},
        Step{Stopping, false, true, true, {Idle}},
        Step{Stopping, true, false, true, {Restarting, .75f}},
        Step{Restarting, true, false, true, {Restarting}},
        Step{Restarting, true, true, true, {Firing, 0.f, true}},
        Step{Restarting, false, true, true, {Aborting, 1.f}},
        Step{Aborting, false, false, true, {Aborting}},
        Step{Aborting, false, true, true, {Idle}},
        Step{Aborting, true, false, true, {Starting, 1.f}},
    };
    for (std::size_t i = 0; i < steps.size(); ++i)
    {
        const auto& [before, held, elapsed, loaded, want] = steps[i];
        const auto got = held ? mg::Trigger(before, elapsed, loaded) : mg::Release(before, elapsed);
        if (got.sequence != want.sequence || got.duration != want.duration ||
            got.fire != want.fire || got.stopEvent != want.stopEvent)
        {
            std::fprintf(stderr, "M134 transition %zu diverged\n", i);
            return 1;
        }
    }

    constexpr std::array phases{Idle, Draw, Reload, Starting, Firing, Stopping, Restarting, Aborting};
    constexpr std::array permittedBefore{true, true, false, false, false, false, false, false};
    constexpr std::array permittedAfter{true, true, false, false, false, true, false, true};
    for (std::size_t i = 0; i < phases.size(); ++i)
    {
        Check(mg::DecodeSequence(static_cast<int>(i)) == phases[i]);
        if (mg::CanReload(phases[i], false) != permittedBefore[i] ||
            mg::CanReload(phases[i], true) != permittedAfter[i])
        {
            std::fprintf(stderr, "M134 reload phase %zu diverged\n", i);
            return 1;
        }
    }
    std::printf("Passed %zu rotary transitions, %zu reload checks and %d variant/ballistic checks\n",
                steps.size(), 2 * phases.size(), checks);
}
