// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

namespace csol::scenario
{
// A ballot selects a ruleset. Both versions run on the original BSP and use
// its original map ID for combat, rewards and difficulty limits.
struct ClassicSurvivalMap
{
    std::uint16_t voteId;
    const char* tableName;
    int mapId;
    const char* bsp;
};

inline constexpr ClassicSurvivalMap ClassicSurvivalMaps[]{
    {16074, "zs_lostcity_classic", 74, "zs_lostcity"},
    {16075, "zs_2gate_classic",   75, "zs_2gate"},
    {16076, "zs_trap_classic",    76, "zs_trap"},
};

constexpr const ClassicSurvivalMap* FindClassicSurvival(int voteId)
{
    for (const auto& map : ClassicSurvivalMaps)
        if (map.voteId == voteId) return &map;
    return nullptr;
}
}
