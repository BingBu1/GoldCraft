// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "balrog_state.hpp"
#include <cmath>

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace csol::balrog::gun7
{
inline constexpr int Id = 172, BId = 242, Clip = 120, Reserve = 240, Weight = 25;
inline constexpr int AmmoCost = 200, AmmoBuyAmount = 30, ArmedFlag = 2;
inline constexpr float MaxSpeed = 215.f, ZoomInterval = .15f;
inline constexpr char Ammo[] = "762NatoBoxEX";
inline constexpr char Event[] = "events/balrog7.sc";
// Original HW37A7F986 ->37A77970/37A90300; MP11003950/11003E70.
struct Identity
{
    int id;
    std::string_view classname, viewModel, playerModel, worldModel;
};
inline constexpr Identity Identities[]{
    {Id, "weapon_balrog7", "models/v_balrog7.mdl", "models/p_balrog7.mdl", "models/w_balrog7.mdl"},
    {BId, "weapon_balrog7b", "models/v_balrog7b.mdl", "models/p_balrog7b.mdl", "models/w_balrog7b.mdl"}
};
constexpr const Identity* Find(int id) noexcept
{
    for (const auto& identity : Identities) if (identity.id == id) return &identity;
    return nullptr;
}
constexpr const Identity* Find(std::string_view name) noexcept
{
    for (const auto& identity : Identities) if (identity.classname == name) return &identity;
    return nullptr;
}

using PrimaryInput = FirearmPrimaryInput;
using PrimaryParameters = FirearmPrimaryParameters;

// MP10FFE1A0 chooses these values BEFORE 11003270 increments the shot count.
// Keep the two raw source conditions explicit until their host producer and
// prediction synchronization are proved. The five pairs are base/mod, jump,
// move, duck and zoom; the moving comparison is strictly greater than195.
inline PrimaryParameters Primary(const BaseProperties& properties, const PrimaryInput& input) noexcept
{
    const bool normal = input.fov == properties.normalFov;
    unsigned pair{};
    if (input.field2eb0GreaterThanGlobal) pair = 1;
    else if (input.byte192dNonzero) pair = normal ? 0 : 4;
    else if (!input.grounded) pair = 1;
    else if (input.speed > 195.f) pair = 2;
    else if (input.fov == properties.zoomFov) pair = 4;
    else if (input.ducking) pair = 3;
    const auto& spread = properties.balrog7Spread;
    const float product = static_cast<float>(static_cast<double>(spread[pair * 2 + 1]) * input.accuracy);
    return {static_cast<float>(static_cast<double>(spread[pair * 2]) + product),
        normal ? properties.cycleTime : ZoomInterval};
}

inline const std::array<float, 7>& Recoil(const BaseProperties& properties,
    bool grounded, float speed, bool zoomed, bool ducking) noexcept
{
    // MP11003829: moving precedes zoom and duck; unlike spread this speed
    // comparison is >0. An idle zoom posture takes the fifth array.
    return properties.kickBackByPosture7[!grounded ? 0 : speed > 0 ? 1 :
        zoomed ? 4 : ducking ? 2 : 3];
}

struct Trigger
{
    bool fire{}, explosion{};
    float accuracy{};
};
struct State
{
    std::int32_t shots{};
    float accuracy{Balrog7Base.balrog7Accuracy[0]};
    Balrog7Charge charge;

    // MP11003285..1100338F updates accuracy even on an empty attempt.
    // The integer cube wraps; x87 division stores a float before addition.
    Trigger BeginTrigger(int clip, const BaseProperties& properties = Balrog7Base) noexcept
    {
        shots = NextShot(shots);
        const auto factor = static_cast<std::uint32_t>(shots);
        const auto cube = factor * factor * factor;
        const auto& values = properties.balrog7Accuracy;
        const float divided = static_cast<float>(static_cast<double>(
            static_cast<float>(std::bit_cast<std::int32_t>(cube))) / values[1]);
        accuracy = static_cast<float>(static_cast<double>(divided) + values[2]);
        if (accuracy > values[3]) accuracy = values[3];
        return {clip > 0, charge.armed, accuracy};
    }

    // Call only after the shot's ballistics, before the original event with
    // bparam1=bparam2=0. A threshold draw occurs only when this returns true.
    bool ShotCompleted() noexcept { return charge.ShotCompleted(); }
    void SetNextThreshold(int next) noexcept { charge.threshold = next; }

    void Deploy(int nextThreshold, const BaseProperties& properties = Balrog7Base) noexcept
    {
        shots = 0;
        accuracy = properties.balrog7Accuracy[0];
        charge.Reset(nextThreshold);
    }
    void ReloadCompleted(int nextThreshold, const BaseProperties& properties = Balrog7Base) noexcept
    { Deploy(nextThreshold, properties); }
    // MP10FFE5F0 resets the charge on every Idle invocation, including while
    // the animation timer is still positive; it leaves accuracy/shots intact.
    void Idle(int nextThreshold) noexcept { charge.Reset(nextThreshold); }
};
}
