// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "balrog_state.hpp"

namespace csol::balrog::gun1
{
// HW37A80637 ->37A77970/37A90300. This ammo identity is independent of
// the standard .50AE ammunition and must not inherit its reserve or price.
inline constexpr int Id = 191, BId = 244, Clip = 10, Reserve = 50, Weight = 7;
inline constexpr int AmmoCost = 90, AmmoBuyAmount = 10;
inline constexpr float MaxSpeed = 250.f;
inline constexpr char Ammo[] = "50bcs", Event[] = "events/balrog1.sc";
struct Identity {int id;std::string_view classname,viewModel,playerModel,worldModel;};
inline constexpr Identity Identities[]{
    {Id,"weapon_balrog1","models/v_balrog1.mdl","models/p_balrog1.mdl","models/w_balrog1.mdl"},
    {BId,"weapon_balrog1b","models/v_balrog1b.mdl","models/p_balrog1b.mdl","models/w_balrog1b.mdl"}};
constexpr const Identity* Find(int id) noexcept
{for(const auto& value:Identities)if(value.id==id)return &value;return nullptr;}
constexpr const Identity* Find(std::string_view name) noexcept
{for(const auto& value:Identities)if(value.classname==name)return &value;return nullptr;}
using State = Balrog1State;

// MP10FED040..10FED24D: (1-accuracy) is rounded by SUBSS before the
// selected original jump/move/duck/stand coefficient is multiplied in x87.
inline FirearmPrimaryParameters Primary(const BaseProperties& properties,
    const FirearmPrimaryInput& input) noexcept
{
    const unsigned pose = input.field2eb0GreaterThanGlobal ? 0 :
        input.byte192dNonzero ? 3 : !input.grounded ? 0 :
        input.speed > 0.f ? 1 : input.ducking ? 2 : 3;
    const float complement = 1.f - input.accuracy;
    return {static_cast<float>(static_cast<double>(properties.spread[pose]) * complement),
        properties.cycleTime};
}
}
