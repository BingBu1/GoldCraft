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
    // Host challenges retain their own ballot identity. A source table
    // may be shared without changing the physical map or its other tickets.
    const char* source{};
    std::uint8_t grade{}, sourceRounds{}, firstRound{}, rounds{};
    constexpr const char* Tables() const { return source ? source : tableName; }
    // The live city wave table has the same rows in the same order, except
    // for nine rows pointing to absent monster spawns 36 and 37.
    constexpr const char* Waves() const { return grade && mapId == 74 ? bsp : Tables(); }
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

// Shared host schedules. The modern table name and fixed grade only
// apply to modern rooms. firstRound is one-based in either source.
inline constexpr SurvivalMapVariant ChallengeMaps[]{
    {60201, "zs_lostcitythirty",     74, "zs_lostcity", "zs_lostcity_classic", 5, 50,  1, 30},
    {60202, "zs_lostcitythirtyhard", 74, "zs_lostcity", "zs_lostcity_classic", 6, 50, 11, 30},
    {60203, "zs_2gatehardagain",     75, "zs_2gate",    "zs_2gate_hard",       6, 20,  1, 20},
    {60204, "zs_trapmax",            76, "zs_trap",     "zs_trap_classic",     4, 50,  1, 50},
    {60205, "zs_trapagain",          76, "zs_trap",     "zs_trap_classic",     5, 50,  1, 50},
    {60206, "zs_lastcluemax",        77, "zs_lastclue", "zs_lastclue",         6,  2,  1,  2},
    {60207, "zs_chaosmax",           85, "zs_chaos",    "zs_chaos",            6,  7,  1,  7},
    {60208, "zs_deadend_max",        98, "zs_deadend",  "zs_deadend",          6,  2,  1,  2},
};

constexpr const SurvivalMapVariant* FindChallenge(int ticket)
{
    for (const auto& map : ChallengeMaps)
        if (map.voteId == ticket) return &map;
    return nullptr;
}

constexpr std::uint16_t TicketGrade(int ticket, std::uint16_t requested, bool classic = false)
{
    if (classic) return requested; // the classic loader validates its own single selection
    const auto* challenge = FindChallenge(ticket);
    return challenge ? challenge->grade : requested;
}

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
    return FindChallenge(voteId);
}
}
