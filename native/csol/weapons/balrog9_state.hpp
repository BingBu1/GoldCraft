// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <cstdint>
#include <string_view>

namespace csol::balrog::knife9
{
// Host IDs reserve separate inventory records; original CKnife is29.
// These never replace the original selector or directory item identity.
struct Identity {int hostId,itemId,selector;std::string_view classname,viewModel,playerModel;};
inline constexpr Identity Identities[]{
    {1020,504,17,"weapon_balrog9","models/v_balrog9.mdl","models/p_balrog9.mdl"},
    {1021,689,30,"weapon_balrog9b","models/v_balrog9b.mdl","models/p_balrog9b.mdl"}};
constexpr const Identity* Find(int host) noexcept
{for(const auto& id:Identities)if(id.hostId==host)return &id;return nullptr;}
constexpr const Identity* Find(std::string_view name) noexcept
{for(const auto& id:Identities)if(id.classname==name)return &id;return nullptr;}
inline constexpr std::string_view WorldModel="models/w_knife.mdl";
// MP110B2440 and b9-charge-original-replay-20261201.json. These are helper
// phases, not native weapon IDs or guessed durations for the outer CKnife loop.
struct Clock
{
    float value{}, delta{};
    void Set(float now, float duration) noexcept
    {
        const float next = static_cast<float>(static_cast<double>(now) + duration);
        delta = next - value;
        value = next;
    }
};
struct Transition
{
    int animation{-1};
    std::uint8_t clockMask{};
    float duration{};
};

struct State
{
    std::int32_t phase{};
    std::array<Clock, 3> clocks{}; // primary, secondary, idle

    // Caller sets the returned animation with body0 before fetching clocks.
    // Phase1 alone reads Param_5. The getter/animation/time callbacks and the
    // outer held/released-input dispatch remain actual host responsibilities.
    Transition BeginSecondary() noexcept
    {
        switch (phase)
        {
        case 0: phase = 1; return {7, 7, .73f};
        case 1: phase = 2; return {9, 3, 0.f};
        case 2: phase = 3; return {8, 7, .3f};
        case 3: phase = 4; return {10, 0, 0.f};
        default: return {};
        }
    }
    static float SecondaryDuration(Transition step, float param5) noexcept
    { return step.animation == 9 ? param5 - .73f : step.duration; }
    void SetClock(unsigned index, float now, float duration) noexcept
    { clocks[index].Set(now, duration); }
};
}
