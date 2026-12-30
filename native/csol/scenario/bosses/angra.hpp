// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include "boss_skills.hpp"
#include "../core/schedule.hpp"

namespace csol::scenario::angra
{
inline constexpr int Record = 30700;

// MP 113B9390. Retain the shared cooldown, health and range gates.
constexpr bool Allowed(int type, bool flying)
{
    return flying ? type != 55 : type < 56 || type > 60;
}

constexpr bool WaveSkill(int type) { return type == 250 || type == 251; }

// MP 113E4D6E / 113E4DB9. The manager still owns the active wave and
// arrivals. A new wave may wake it before the next skill is selected.
inline bool SetWaveClock(int type, float now, WaveSchedule& schedule, BossSkillClocks& clocks)
{
    if (!WaveSkill(type)) return false;
    schedule.nextThink = type == 250 ? now + 99999.0f : now;
    clocks.end.deadline = clocks.end.startedAt = -1.0f;
    clocks.selection.deadline = clocks.selection.startedAt = -1.0f;
    return true;
}

// MP 113BA130, 113B9AF0. All distances are GoldSrc units.
constexpr float FlightScale(int type)
{ return type == 58 ? 3.5f : type == 59 ? 2.7f : type == 60 ? 1.5f : 3.0f; }
constexpr bool Landing(float reference, float z, float vz)
{ return reference + 196.84999f > z && vz <= 0.0f; }
constexpr int NextSequence(int current)
{
    switch (current)
    {
    case 1: return 2;
    case 9: case 17: case 24: return 23;
    case 15: case 16: case 18: return 19;
    case 19: return 24;
    case 20: return 21;
    case 27: return 28;
    default: return -1;
    }
}
constexpr int Repetitions(int type)
{
    switch (type)
    {
    case 48: return 1;
    case 50: case 51: case 60: return 3;
    case 52: return 10;
    case 53: return 11;
    case 54: return 8;
    default: return 0;
    }
}
inline constexpr std::array<float,4> SpineIntervals{0.0f, 0.45f, 1.8f, 0.45f};
struct Spine { float yaw, distance, delay; };
constexpr Spine SpineAt(int type, int repeat, int group, int step)
{
    const int yaw = type == 50 ? 25 * (group - 1) :
        15 * (group * 4 + 2 + (repeat > 1 ? step : -step));
    return {float(yaw), float(6 + step * 4) * 39.37f,
        float(step) * 0.3f + (((group ^ step) & 1) ? 0.8f : 0.6f)};
}
constexpr float BreathRange(int type, int repeat)
{ return (type == 53 ? 35.0f - 2.0f * repeat : 34.0f - 3.6f * repeat) * 39.37f; }
constexpr float WindImpulse(float distance, float side)
{ return (2.5f - std::clamp(distance * 0.0012700026f, 0.0f, 1.0f)) * side; }
constexpr float QuakeFalloff(float distance, float range)
{ return range > 0.0f ? std::max(0.5f, 1.0f - distance / range) : 0.5f; }

struct Buttons
{
    unsigned mask{};
    constexpr int Press(int action, int button)
    {
        if ((action != 30 && action != 33) || (button != 1 && button != 2)) return 0;
        mask |= 1u << (button - 1);
        return mask == 3 ? 408 + (action == 30) : 0;
    }
    constexpr bool Complete() const { return mask == 3; }
};
}
