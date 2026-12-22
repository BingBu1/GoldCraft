// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

namespace csol::scenario
{
// A ballot selects a ruleset. Every variant runs on the full map BSP and
// keeps its base map ID for combat, rewards and difficulty limits.
struct SurvivalMapVariant
{
    std::uint16_t voteId;
    const char* tableName;
    int mapId;
    const char* bsp;
};

inline constexpr SurvivalMapVariant ClassicSurvivalMaps[]{
    {16074, "zs_lostcity_classic", 74, "zs_lostcity"},
    {16075, "zs_2gate_classic",   75, "zs_2gate"},
    {16076, "zs_trap_classic",    76, "zs_trap"},
};

// The old Easy/Hard BSPs are placeholders. Their independent CSOL round,
// wave and monster tables are loaded alongside the full base BSP instead.
// IDs use the same private namespace as classic survival and the original
// MapLoading identities 86/79 and 87/80.
inline constexpr SurvivalMapVariant LegacyDifficultyMaps[]{
    {16086, "zs_lostcity_easy", 74, "zs_lostcity"},
    {16079, "zs_lostcity_hard", 74, "zs_lostcity"},
    {16087, "zs_2gate_easy",    75, "zs_2gate"},
    {16080, "zs_2gate_hard",    75, "zs_2gate"},
};

constexpr bool IsLegacyDifficultyVoteId(int voteId)
{
    for (const auto& map : LegacyDifficultyMaps)
        if (map.voteId == voteId) return true;
    return false;
}

constexpr const SurvivalMapVariant* FindSurvivalMapVariant(int voteId)
{
    for (const auto& map : ClassicSurvivalMaps)
        if (map.voteId == voteId) return &map;
    for (const auto& map : LegacyDifficultyMaps)
        if (map.voteId == voteId) return &map;
    return nullptr;
}
}
