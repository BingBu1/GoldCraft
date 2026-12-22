// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cmath>
#include <cstdint>

#pragma clang fp contract(off)

// Original player poison status (MP 39f962f3...): player+200F damage byte,
// +2010 remaining seconds, +3034/+3035/+3036 client screen flags. The status
// label (type 9) and the life/protection gates belong to the host runtime.
namespace csol::scenario::poison
{
struct State
{
    std::uint8_t damage{};    // +200F
    std::uint8_t remaining{}; // +2010
    bool screen4B{}, screen52{}, screen57{}; // +3034/+3035/+3036
};

// 113BBFFE: cvttss2si then movzx al. Out-of-range or NaN produce the x86
// integer-indefinite value 0x80000000, whose low byte is 0.
inline std::uint8_t LevelByte(float value)
{
    if (!(value > -2147483904.0f && value < 2147483648.0f)) return 0;
    return static_cast<std::uint8_t>(static_cast<std::uint32_t>(static_cast<std::int32_t>(value)));
}

// 114EEA40(damage, seconds). Returns true when the original adds the status
// entry 107CE1F0(style 0, type 9, FLT_MAX, extraKey +2014): only when the
// damage byte is nonzero and no poison was remaining before this call.
inline bool Apply(State& state, std::uint8_t damage, std::uint8_t seconds)
{
    if (damage == 0) return false;
    const bool label = state.remaining == 0;
    state.remaining = state.remaining > seconds ? state.remaining : seconds; // cmova
    state.damage = damage;
    return label;
}

struct Step
{
    bool entered{};     // passed +2010 != 0 and the 107D0820 protection gate
    bool floored{};     // 114FF315: health reached <= 0 and was set to 1
    bool removeLabel{}; // 107D19B0(+2014) on the floor or expiry branch
    float health{};
};

// 114FF1B6..114FF3A8 for a player with +21F2 == 0 on an even status tick.
// The +21F2 regeneration branch (114FF204..114FF2FE) is not modelled here.
inline Step Tick(State& state, float health, bool protectedByBuff)
{
    Step step{.health = health};
    if (state.remaining == 0 || protectedByBuff) return step;
    step.entered = true;
    step.health = health - static_cast<float>(state.damage);
    if (step.health <= 0.0f) // comiss 0, health; jb keeps unordered/positive health
    {
        step.floored = step.removeLabel = true;
        state.damage = state.remaining = 0; // word +200F
        step.health = 1.0f;
        state.screen4B = state.screen52 = false; // word +3034
        state.screen57 = false;                  // byte +3036
    }
    else if (--state.remaining == 0)
    {
        step.removeLabel = true;
        state.damage = 0; // word +200F; +2010 is already 0
    }
    return step;
}
}
