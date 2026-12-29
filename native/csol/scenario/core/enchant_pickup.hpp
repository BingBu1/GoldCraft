// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace csol::scenario::enchant::pickup
{
inline constexpr int MaxCores = 6;
inline constexpr int MaxBags = 6;
inline constexpr float Height = 20.0f;
inline constexpr char CoreClass[] = "zbs_enchant_core";
inline constexpr char BountyClass[] = "zbs_enchant_bounty";

enum class Kind { None, Core, Bounty };
struct Color { int r, g, b; };
inline constexpr Color CoreColor{63, 231, 255};
inline constexpr Color BountyColor{255, 183, 37};

// Only use the normal renderer fields of our own pickups. No player or
// weapon data is repurposed. Match the specific model AND all three bytes.
constexpr Kind Visual(bool halo, bool box, int red, int green, int blue)
{
    if (halo && red == CoreColor.r && green == CoreColor.g && blue == CoreColor.b)
        return Kind::Core;
    if (box && red == BountyColor.r && green == BountyColor.g && blue == BountyColor.b)
        return Kind::Bounty;
    return Kind::None;
}
}
