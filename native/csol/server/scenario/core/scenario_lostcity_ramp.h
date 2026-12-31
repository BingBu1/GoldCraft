// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "scenario_nav_search.h"
#include <algorithm>
#include <cstdint>
#include <string_view>

namespace csol::scenario::lostcity
{
// Local ReHLDS collision adaptation. Area IDs are specific to this NAV.
// Check the entire file once at load time, including its unparsed trailer.
inline bool Matches(std::string_view name, std::uint32_t bspSize, std::span<const unsigned char> nav)
{
    if (name != "zs_lostcity" || bspSize != 2093360 || nav.size() != 65761) return false;
    std::uint64_t fingerprint = 14695981039346656037ull;
    for (const auto byte : nav) fingerprint = (fingerprint ^ byte) * 1099511628211ull;
    return fingerprint == 0x954608308c923cacull;
}

// The 32-wide hull rests on the upper plate past the last connected NAV
// row. Queries there otherwise select the cabinet, its jump strip or a gap.
// Move only a copy used by the path finder, never the entity or attack point.
inline bool Project(Vector& point, bool playerOrigin)
{
    if (point.x < -225 || point.x >= 256 || point.y < 425 ||
        point.y >= (point.x < 136 ? 528 : 560)) return false;
    const float floor = std::min(400.0f, 377.63f + point.x * (3.0f / 14.0f));
    if (point.y < 432 && floor < 372) return false;
    const float height = point.z - floor;
    // Incoming goals are standing/crouched player origins. Starts are feet.
    if (height < (playerOrigin ? 17 : -1) || height > (playerOrigin ? 37 : 1)) return false;
    if (point.y >= 528)
    {
        point.x = std::max(point.x, 155.0f);
        point.y = std::min(point.y, 540.0f);
    }
    else if (point.x < 155 && point.y >= 500) point.y = 499;
    return true;
}

// Upward only. The street-to-crate rise is 64 (normal jump apex 56.25),
// the side landings are too short, and area 712 is a 1.32-unit sliver.
// Do not edit the graph, its reverse links, or another agent's search.
inline constexpr CSOLNavBlockedEdge UnsafeAscent[]{{700, 702}, {739, 741}, {739, 742}, {699, 712}};
}
