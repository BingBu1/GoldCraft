// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "spawn_points.hpp"

namespace csol::scenario::map_events
{
// The two 2024 BSPs and their SP file agree on point 122. The later
// Dead End BSP still has the rest of that group but omits just this point.
inline bool RestoreDeadEndPoint(SpawnPoints& points)
{
    if (points.FindMonsterPoint(1, 122)) return false;
    const auto matches = [&](int id, std::array<float, 3> origin)
    {
        const auto* marker = points.FindMonsterPoint(1, id);
        return marker && marker->point.origin == origin;
    };
    if (!matches(121, {1464, -832, 240}) || !matches(123, {1424, -912, 240}) ||
        !matches(124, {1504, -912, 240})) return false;
    points.RegisterMonsterPoint({{1528, -1024, 288}, {0, 90, 0}, 1, 122}, 0);
    return true;
}
}
