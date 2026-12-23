// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "machineguns.hpp"
#include <algorithm>

namespace csol::machineguns
{
enum class RotarySequence : int { Idle, Draw, Reload, Starting, Firing, Stopping, Restarting, Aborting };
struct RotaryAction
{
    RotarySequence sequence;
    float duration{};
    bool fire{};
    bool stopEvent{};
};

// MP 110EB9B0 / 110F1060. The transition that reaches Firing can also
// discharge the first round. Both sides use their own clock representation.
constexpr bool IsCoasting(RotarySequence sequence)
{
    return sequence == RotarySequence::Stopping || sequence == RotarySequence::Aborting;
}
constexpr bool IsStarting(RotarySequence sequence)
{
    return sequence == RotarySequence::Starting || sequence == RotarySequence::Restarting;
}
constexpr RotaryAction Trigger(RotarySequence sequence, bool elapsed, bool loaded)
{
    using enum RotarySequence;
    if (!loaded)
        return sequence == Firing ? RotaryAction{Stopping,1.f,false,true} : RotaryAction{sequence};
    switch (sequence)
    {
    case Idle: case Aborting: return {Starting,1.f};
    case Stopping: return {Restarting,.75f};
    case Starting: case Restarting: return elapsed ? RotaryAction{Firing,0,true} : RotaryAction{sequence};
    case Firing: return {Firing,0,true};
    case Draw: return {Idle};
    case Reload: return {elapsed ? Idle : Reload};
    }
    return {sequence};
}
constexpr RotaryAction Release(RotarySequence sequence, bool elapsed)
{
    using enum RotarySequence;
    if (IsStarting(sequence)) return {Aborting,1.f};
    if (sequence == Firing) return {Stopping,1.f,false,true};
    if (sequence == Draw || ((sequence == Reload || IsCoasting(sequence)) && elapsed)) return {Idle};
    return {sequence};
}
constexpr bool CanReload(RotarySequence sequence, bool elapsed)
{
    return sequence < RotarySequence::Reload || (IsCoasting(sequence) && elapsed);
}
constexpr RotarySequence DecodeSequence(int value)
{
    return value >= 0 && value <= static_cast<int>(RotarySequence::Aborting)
        ? static_cast<RotarySequence>(value) : RotarySequence::Idle;
}

constexpr float Spread(const Variant& variant, float accuracy, bool grounded, float speedSquared, bool movingShot)
{
    if (Rotary(variant))
    {
        if (!grounded) return .05f + .1f * accuracy;
        return speedSquared > 0.f ? .04f + .02f * accuracy : .025f + .01f * accuracy;
    }
    // MP 11138A33 / client 0272E843. The MG3 checks moving shot before ground contact.
    if (movingShot) return .04f * accuracy;
    if (!grounded) return .065f + .75f * accuracy;
    // Both originals round sqrt(double(speedSquared)) to float before comparing.
    // The first float above 140^2 (one ULP = 2^-9) still rounds back to 140.
    constexpr float lastSteady = 140.f * 140.f + 0x1p-9f;
    return speedSquared > lastSteady ? .045f + .095f * accuracy : .04f * accuracy;
}
constexpr float AccuracyAfterTrigger(const Variant& variant, int previous)
{
    // Original count is integral. At each cap, greater counts give the same value.
    const bool rotary = Rotary(variant);
    const int count = std::clamp(previous,0,rotary ? 7 : 4) + (rotary ? 0 : 1);
    return std::min(rotary ? 2.5f : 1.f, .4f + static_cast<float>(count*count*count) / (rotary ? 160.f : 170.f));
}
constexpr int WeaponStateDelay = 1, WeaponStateDirection = 2;
// MG3 snapshot only. Older servers omit this bit. Bits 4 and 8 encode timers.
constexpr int WeaponStateMovingShot = 16;
constexpr int MaximumNetworkShots = 255;
struct Kick
{
    float pitch, yaw, pitchGrowth, yawGrowth, pitchLimit, yawLimit;
    int turnOdds;
};
constexpr Kick Recoil(const Variant& variant, bool grounded, bool moving, bool ducking)
{
    if (Rotary(variant))
    {
        if (!grounded) return {1.f,.4f,.2f,.15f,3.f,2.f,0};
        if (moving) return {.3f,.075f,.05f,.02f,2.5f,1.5f,0};
        if (ducking) return {.175f,.04f,.03f,.01f,1.5f,1.f,0};
        return {.2f,.05f,.035f,.015f,2.f,1.25f,0};
    }
    if (!grounded) return {1.8f,.65f,.45f,.125f,5.f,3.5f,8};
    if (moving) return {1.25f,.5f,.375f,.065f,4.f,3.f,8};
    if (ducking) return {.7f,.3f,.225f,.02f,3.5f,2.f,9};
    return {.825f,.35f,.35f,.035f,4.f,3.5f,9};
}
}
