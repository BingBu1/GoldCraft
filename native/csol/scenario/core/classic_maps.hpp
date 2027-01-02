// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace csol::scenario
{
// The ticket selects a schedule. The stem selects the installed classic
// tables, including the spawn fallback, route data and boss configuration.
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
    // Host challenges reuse the verified classic source. The two city
    // slices are applied after the full table's event corrections.
    {60201, "zs_lostcity",     30, false},
    {60202, "zs_lostcity",     30, false},
    {60203, "zs_2gatehard",    20, false},
    {60204, "zs_trap",         50, false},
    {60205, "zs_trap",         50, false},
    {60206, "zs_lastclue",      2, true},
    {60207, "zs_chaos",         7, true},
    {60208, "zs_deadend",       2, true},
    {60209, "zs_trapgate",     20, false},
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
        (std::string_view(map.stem) != "zs_chaos" || check("rrr_")) &&
        (std::string_view(map.stem) != "zs_decoy" || check("evt_"));
}
}
