// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <optional>

namespace csol::scenario
{
// A host rule selection, not maplist's subtype or the public 0/1/2 mode.
// MP114349AB checks BonusWeapon/FrozenWrath/AbilityMode before the ordinary
// 11434C23 -> 10820780 constructor. This profile selects that ordinary branch.
// PlayRoomZBS (48), VoxelScenarioTX (53) and the three event rules are separate.
enum class RulesProfile : std::uint8_t { StandardVer2 = 15, Classic = 0x8f };

constexpr std::optional<int> OriginalServiceMode(RulesProfile profile)
{
    if (profile == RulesProfile::StandardVer2 || profile == RulesProfile::Classic) return 15;
    return {};
}
}
