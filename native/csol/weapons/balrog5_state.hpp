// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "balrog_state.hpp"

namespace csol::balrog::gun5
{
// HW37A7FD43 ->37A77970/37A90300, MP10FFD8B0/10FFDF30.
inline constexpr int Id = 177, BId = 243, Clip = 40, Reserve = 240, Weight = 25;
inline constexpr int AmmoCost = 200, AmmoBuyAmount = 30;
inline constexpr float MaxSpeed = 230.f;
inline constexpr char Ammo[] = "556aap", Event[] = "events/balrog5.sc";
struct Identity
{
    int id;
    std::string_view classname, viewModel, playerModel, worldModel;
};
inline constexpr Identity Identities[]{
    {Id, "weapon_balrog5", "models/v_balrog5.mdl", "models/p_balrog5.mdl", "models/w_balrog5.mdl"},
    {BId, "weapon_balrog5b", "models/v_balrog5b.mdl", "models/p_balrog5b.mdl", "models/w_balrog5b.mdl"}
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
inline const std::array<float, 7>& Recoil(bool grounded, float speed, bool zoomed, bool ducking) noexcept
{
    return Balrog5Base.stackKickBackByPosture[!grounded ? 0 : speed > 0 ? 1 :
        zoomed ? 4 : ducking ? 2 : 3];
}


// MP10FF8940..10FF8DC2. The deadline branch uses CycleTimeZoom even
// without zoom. In the ordinary branch only exact ZoomFov selects its pair.
inline FirearmPrimaryParameters Primary(const BaseProperties& properties,
    const FirearmPrimaryInput& input) noexcept
{
    unsigned pair{};
    bool zoom{};
    if (input.field2eb0GreaterThanGlobal) { pair = 1; zoom = true; }
    else if (input.byte192dNonzero)
    {
        zoom = input.fov != properties.normalFov;
        pair = zoom ? 4 : 0;
    }
    else
    {
        zoom = input.fov == properties.zoomFov;
        pair = !input.grounded ? 1 : input.speed > 130.f ? 2 :
            zoom ? 4 : input.ducking ? 3 : 0;
    }
    const auto& spread = properties.stackSpread;
    const float product = static_cast<float>(static_cast<double>(spread[pair * 2 + 1]) * input.accuracy);
    return {static_cast<float>(static_cast<double>(spread[pair * 2]) + product),
        zoom ? properties.cycleTimeZoom : properties.cycleTime};
}

// MP10FFD276..10FFD2CA: these original classes and every nonzero player
// result may update the direct-trace stack. No health/team gate is added.
constexpr bool StackTarget(int isPlayer, int classification) noexcept
{
    if (isPlayer) return true;
    switch (classification)
    {
    case 17: case 20: case 27: case 30: case 34: case 33: return true;
    default: return false;
    }
}

struct State
{
    std::int32_t shots{};
    float accuracy{Balrog5Base.stackAccuracy[0]};
    Balrog5Stack stack;

    // MP10FFCFB0..10FFD0CD increments before checking for an empty clip.
    // The original x87 divide and add each have their own float store.
    bool BeginTrigger(int clip, const BaseProperties& properties = Balrog5Base) noexcept
    {
        shots = NextShot(shots);
        const auto factor = static_cast<std::uint32_t>(shots);
        const auto cube = factor * factor * factor;
        const auto& values = properties.stackAccuracy;
        const float divided = static_cast<float>(static_cast<double>(
            static_cast<float>(std::bit_cast<std::int32_t>(cube))) / values[1]);
        accuracy = static_cast<float>(static_cast<double>(divided) + values[2]);
        if (accuracy > values[3]) accuracy = values[3];
        return clip > 0;
    }

    // Called only after the original direct trace and qualification. A host
    // token includes the edict serial; a miss leaves the existing stack alone.
    bool Hit(std::uint64_t token, int isPlayer, int classification) noexcept
    { return StackTarget(isPlayer, classification) && stack.Hit(token); }
};
}
