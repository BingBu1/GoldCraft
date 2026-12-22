// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "oberon_combat.hpp"
#include <array>

#pragma clang fp contract(off)

namespace csol::scenario::boss_hit
{
// MP 113E7B24..113E7B63: 11530060(pev->angles) yaw-only forward, then
// (forward * 20 + origin) with a further +20 on Z (both 20s are 1179027C).
inline std::array<float, 3> Position(const std::array<float, 3>& origin, float yaw)
{
    const auto forward = oberon::Forward(yaw);
    const float scale = 20.0f;
    return {forward[0] * scale + origin[0], forward[1] * scale + origin[1], (0.0f * scale + origin[2]) + scale};
}
}
