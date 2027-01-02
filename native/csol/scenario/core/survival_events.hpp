// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "map_resources.hpp"

#include <algorithm>
#include <initializer_list>
#include <utility>

namespace csol::scenario::map_events
{
// The CSV and record indices remain the source of round stats. Correct the
// executable schedule once, before any host challenge slices its source rounds.
inline bool Has(const RoundRow& round, int id)
{
    return std::find(round.waves.begin(), round.waves.end(), id) != round.waves.end();
}

inline bool HasClass(const MapTables& map, const RoundRow& round, int eventClass)
{
    for (int id : round.waves)
    {
        const auto wave = map.waves.groups.find(WaveKey(id));
        if (wave == map.waves.groups.end()) continue;
        for (const auto& [point, rows] : wave->second)
        {
            if (point == 9999) continue;
            for (auto index : rows)
            {
                const auto& row = map.waves.rows[index];
                for (std::size_t i = 0; i < row.types.size(); ++i)
                    if (row.weights[i] > 0)
                        if (const auto* kind = map.monsterTypes.Find(row.types[i]);
                            kind && kind->eventClass == eventClass) return true;
            }
        }
    }
    return false;
}

inline void City(MapTables& map)
{
    if (map.rounds.rows.size() != 50) return;
    auto& waves = map.waves;
    // 812 is also used alone. Only a simultaneous warning in the *active*
    // round needs to play first, so defer that decision to activation.
    for (auto& row : waves.rows)
        if (row.waveId == 812 && row.IsEvent() && row.startTime == 2 &&
            !row.interval && row.eventMessage == "11") row.queueWarning = true;

    const auto repair = [&](int stage, int warning, int wanted, int donor)
    {
        auto& round = map.rounds.rows[stage - 1];
        if (Has(round, warning) && waves.groups.contains(donor) && !Has(round, donor) &&
            !HasClass(map, round, wanted))
            round.waves.insert(std::find(round.waves.begin(), round.waves.end(), warning), donor);
    };
    repair(9, 807, 111, 15);   // shadow mother
    repair(10, 804, 150, 100); // giant at 60 and 120
    for (int stage : {17, 20})
    {
        auto& round = map.rounds.rows[stage - 1];
        if (!Has(round, 811)) continue;
        // Same actor and points 64/63, now at both 811 calls (55 and 130).
        for (int from : {27, 28})
            if (!Has(round, from + 2) && waves.groups.contains(from + 2))
                std::replace(round.waves.begin(), round.waves.end(), from, from + 2);
    }
    for (int stage : {22, 27, 32, 37, 40, 43, 49, 50})
    {
        repair(stage, 812, 111, 15);
        repair(stage, 812, 131, 14);
        repair(stage, 811, 113, 29);
    }
    repair(43, 815, 121, 16);
    auto& r46 = map.rounds.rows[45];
    if (Has(r46, 101) && Has(r46, 102) && !Has(r46, 103) &&
        !waves.groups.contains(1033) && waves.groups.contains(103))
        std::replace(r46.waves.begin(), r46.waves.end(), 1033, 103);
}

inline void Gate(MapTables& map, bool nightmare)
{
    if (map.rounds.rows.size() != 20) return;
    const auto* gravity = map.monsterTypes.Find(1040);
    auto& waves = map.waves;
    const auto original = waves.rows.size();
    for (std::size_t i = 0; i < original; ++i)
    {
        auto& row = waves.rows[i];
        const int p = row.spawnPoint;
        if (row.IsEvent())
        {
            if (!nightmare || !row.eventMessage.empty()) continue;
            // Wave 22 takes the two sets of outer lanes in reverse order
            // from wave 9. Its third phase still enters the central hall.
            if (row.waveId == 22)
            {
                if (row.startTime == 5) row.eventMessage = "18";
                if (row.startTime == 70) row.eventMessage = "17";
                if (row.startTime == 135) row.eventMessage = "19";
            }
            else if (row.waveId == 23 && row.startTime == 5) row.eventMessage = "27";
            continue;
        }
        // Only these overlapping rows are starved by the older point clock.
        // Keep the original point, weight and clock for each of them.
        if ((row.waveId == 3 && p >= 20 && p <= 23 && row.startTime == 90) ||
            (row.waveId == 12 && p == 8 && row.startTime == 7) ||
            (row.waveId == 14 && ((p >= 12 && p <= 15 && row.startTime == 30) ||
                                  (p >= 16 && p <= 19 && row.startTime == 31))))
            row.independentClock = true;
        // Use the black formation only for the 80s warning. Replacing
        // every repeat would starve the priority-one host wave at 120s.
        if (!nightmare && row.waveId == 7 && p >= 16 && p <= 19 &&
            row.startTime == 80 && row.endTime == 170 && row.interval == 10 &&
            row.types.size() == 1 && row.types[0] == 1003 && gravity && gravity->eventClass == 113)
        {
            auto first = row;
            first.types[0] = 1040;
            first.endTime = first.startTime;
            first.interval = 0;
            first.independentClock = true;
            row.startTime += row.interval;
            waves.groups[7][p].push_back(waves.rows.size());
            waves.rows.push_back(std::move(first));
        }
    }
}

inline void Trap(MapTables& map)
{
    if (map.rounds.rows.size() != 50) return;
    const auto* gravity = map.monsterTypes.Find(2610);
    if (!gravity || gravity->eventClass != 113) return;
    auto& waves = map.waves;
    // Use the four black mothers from wave 31 for the announced opening
    // only. Retain the original number of attempts and every later white
    // spawn. Each one-shot has its own clock, including on restart.
    const auto count = waves.rows.size();
    for (std::size_t i = 0; i < count; ++i)
    {
        auto& row = waves.rows[i];
        if (row.waveId != 18 || row.spawnPoint < 48 || row.spawnPoint > 51 ||
            row.startTime != row.spawnPoint - 43 || row.endTime != 120 || row.interval != 4 ||
            row.types.size() != 1 || row.types[0] != 2030) continue;
        auto first = row;
        first.types[0] = 2610;
        first.endTime = first.startTime;
        first.interval = 0;
        first.independentClock = true;
        row.startTime += row.interval;
        waves.groups[18][first.spawnPoint].push_back(waves.rows.size());
        waves.rows.push_back(std::move(first));
    }
}

inline void PrepareSurvival(MapTables& map, int ticket)
{
    if (!map.rulesProfile || map.scenarioType != 0) return;
    switch (ticket)
    {
    case 60201: case 60202:
        // The classic 50-round wave file contains nine references to two
        // absent BSP points. Match the existing challenge schedule without
        // reading a modern file or changing the original ticket's indices.
        if (map.rulesProfile == RulesProfile::Classic)
        {
            auto& waves = map.waves;
            // WaveRunner scans rows directly. Keep the event lookup index in
            // sync with that schedule while preserving source record indices.
            const auto removed = std::erase_if(waves.rows, [](const WaveRow& row)
            {
                if (row.spawnPoint != 36 && row.spawnPoint != 37) return false;
                return row.waveId == 7 || row.waveId == 8 || row.waveId == 16 ||
                    row.waveId == 19 || (row.waveId == 25 && row.spawnPoint == 36);
            });
            if (removed)
            {
                waves.groups.clear();
                for (std::size_t i = 0; i < waves.rows.size(); ++i)
                {
                    const auto& row = waves.rows[i];
                    waves.groups[WaveKey(row.waveId)][row.spawnPoint].push_back(i);
                }
            }
        }
        [[fallthrough]];
    case 16074: City(map); break;
    case 16079:
        if (map.rounds.rows.size() == 20 && Has(map.rounds.rows.back(), 20))
            for (auto& row : map.waves.rows)
                if (row.waveId == 20 && row.IsEvent() && !row.startTime && row.eventMessage.empty())
                    row.eventMessage = "8";
        break;
    case 16075: Gate(map, false); break;
    case 16080: case 60203: Gate(map, true); break;
    case 16076: case 60204: case 60205: Trap(map); break;
    }
}
}
