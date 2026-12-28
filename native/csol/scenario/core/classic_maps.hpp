// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>

namespace csol::scenario
{
// A classic room uses the parameters embedded in the original map. The 5-round
// edits and later event / easy tickets do not identify the same table set.
struct ClassicMap
{
    int ticket;
    const char* stem;
    unsigned rounds;
    bool pursuit;
};

inline constexpr ClassicMap ClassicMaps[]{
    {16074, "zs_lostcity",     50, false},
    {16075, "zs_2gate",        20, false},
    {16076, "zs_trap",         50, false},
    {16079, "zs_lostcityhard", 20, false},
    {16080, "zs_2gatehard",    20, false},
    {77,    "zs_lastclue",      2, true},
    {85,    "zs_chaos",         7, true},
    {98,    "zs_deadend",       2, true},
    {101,   "zs_nightmare",     5, true},
    {106,   "zs_trace",         2, true},
    {113,   "zs_decoy",         2, true},
};

constexpr const ClassicMap* FindClassicMap(int ticket)
{
    for (const auto& map : ClassicMaps)
        if (map.ticket == ticket) return &map;
    return nullptr;
}

inline constexpr const char* ClassicDropPath = "maps/classic/zbs_dropitem.cso";

template<class Exists>
bool ClassicFilesPresent(const ClassicMap& map, Exists exists)
{
    if (!exists(ClassicDropPath)) return false;
    const auto check = [&](const char* prefix)
    {
        return exists((std::string("maps/classic/zbs_") + prefix + map.stem + ".cso").c_str());
    };
    return check("") && check("wave_") && check("zt_") && check("sp_") &&
        (!map.pursuit || (check("sk_") && check("trg_") && check("map_trg_"))) &&
        (map.ticket != 85 || check("rrr_")) && (map.ticket != 113 || check("evt_"));
}
}
