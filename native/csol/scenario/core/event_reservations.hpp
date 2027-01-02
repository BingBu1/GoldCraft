// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "map_resources.hpp"
#include "../monsters/trapgate.hpp"
#include "spawn_points.hpp"
#include "../monsters/wave_reservations.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cstdint>

namespace csol::scenario::map_events
{
// FinishRow tests the end after a dispatch. The last attempt may be
// later than the end column when the interval does not divide the span.
inline int LastAttempt(const WaveRow& row)
{
    if (row.interval <= 0) return row.startTime;
    if (!row.endTime) return std::numeric_limits<int>::max();
    const auto span = static_cast<std::int64_t>(row.endTime) - row.startTime;
    if (span <= 0) return row.startTime;
    const auto count = (span + row.interval - 1) / row.interval;
    return static_cast<int>(std::min<std::int64_t>(std::numeric_limits<int>::max(),
        row.startTime + count * row.interval));
}

// Resolve warnings from the selected source round (including host slices).
// No CSV scans, allocations or point lookups in the admission hot path.
inline WaveReservations Reservations(const MapTables& map, int ticket,
    std::size_t index, const SpawnPoints& points)
{
    using Seats = WaveReservations;
    Seats out;
    out.classic = map.rulesProfile == RulesProfile::Classic;
    if (map.scenarioType || index >= map.rounds.rows.size()) return out;
    switch (ticket)
    {
    case 16074: case 16075: case 16076: case 16079: case 16080:
    case 60201: case 60202: case 60203: case 60204: case 60205:
    case TrapgateTicket: break;
    default: return out;
    }
    out.survival = true;
    const auto& round = map.rounds.rows[index];
    const auto visit = [&](auto handle)
    {
        for (auto i = round.waves.begin(); i != round.waves.end(); ++i)
        {
            if (std::find(round.waves.begin(), i, *i) != i) continue;
            const auto group = map.waves.groups.find(WaveKey(*i));
            if (group == map.waves.groups.end()) continue;
            for (const auto& [point, rows] : group->second)
                for (auto row : rows) handle(map.waves.rows[row]);
        }
    };
    std::array<bool, Seats::Count> wanted{};
    visit([&](const WaveRow& row)
    {
        if (!row.IsEvent() || row.types.empty() || row.types.front() != 9999) return;
        int message{};
        const auto& s = row.eventMessage;
        if (std::from_chars(s.data(), s.data() + s.size(), message).ec != std::errc{}) return;
        if (ticket == TrapgateTicket)
        {
            // Custom warning IDs are isolated from newer dialogue with
            // unrelated meanings. The same alert may call two families.
            switch (message)
            {
            case 40: wanted[Seats::Beast] = true; break;
            case trapgate::WarningBase + 1909: wanted[Seats::Thrower] = out.throwing = true; break;
            case trapgate::WarningBase + 2199: wanted[Seats::Giant] = true; break;
            case trapgate::WarningBase + 2222:
                wanted[Seats::Heavy] = out.heavyMother = wanted[Seats::Shadow] = true;
                break;
            case trapgate::WarningBase + 2224:
                wanted[Seats::Heavy] = out.heavyMother = wanted[Seats::Shaman] = out.shamanMother = true;
                break;
            case trapgate::WarningBase + 2225: wanted[Seats::Tracker] = true; break;
            }
        }
        switch (message)
        {
        case 1: wanted[Seats::Shaman] = out.shamanMother = true; break;
        case 2: case 16: wanted[Seats::Thrower] = out.throwing = true; break;
        case 3: case 4: wanted[Seats::Giant] = true; break;
        case 5: wanted[Seats::Mist] = true; break;
        case 7: wanted[Seats::Shadow] = true; break;
        case 9: case 10: case 22: wanted[Seats::Gravity] = true; break;
        case 11: wanted[Seats::Shadow] = wanted[Seats::Mist] = true; break;
        case 12: wanted[Seats::Heavy] = wanted[Seats::Shaman] = true; break;
        case 14: wanted[Seats::Shadow] = wanted[Seats::Heavy] = wanted[Seats::Mist] = true; break;
        case 15: wanted[Seats::Heavy] = wanted[Seats::Mist] = wanted[Seats::Shaman] = true; break;
        case 21: wanted[Seats::Heavy] = true; break;
        case 23: wanted[Seats::Crusher] = true; break;
        case 25: wanted[Seats::Reward] = true; break;
        case 26: wanted[Seats::Heavy] = out.heavyMother = true; break;
        case 27: wanted[Seats::Tracker] = true; break;
        }
    });

    struct Pack
    {
        int first{std::numeric_limits<int>::max()}, last{};
        unsigned size{};
    };
    std::array<std::array<Pack, Seats::Count>, 2> packs{};
    visit([&](const WaveRow& row)
    {
        if (row.IsEvent() || !points.FindMonsterPoint(1, row.spawnPoint)) return;
        // Count a point only once even if several positive-weight candidates
        // are variants of the same formation.
        std::array<unsigned, 2> seen{};
        unsigned candidates{};
        for (std::size_t i = 0; i < row.types.size(); ++i)
        {
            if (row.weights[i] <= 0) continue;
            const auto* type = map.monsterTypes.Find(row.types[i]);
            if (!type) continue;
            const auto group = out.Kind(*type);
            if (!wanted[group]) continue;
            seen[type->priority] |= 1u << group;
            candidates += row.weights[i];
        }
        // A mixed draw can only send one of its possible families. Allow
        // each family a first opening, without reserving the entire row
        // for every possible outcome.
        const bool mixed = candidates != static_cast<unsigned>(row.weightTotal) ||
            std::popcount(seen[0]) + std::popcount(seen[1]) != 1;
        for (unsigned p = 0; p < seen.size(); ++p)
            for (auto bits = seen[p]; bits; bits &= bits - 1)
            {
                const auto kind = std::countr_zero(bits);
                auto& pack = packs[p][kind];
                // Both scheduled one-shot beasts can be alive together.
                // Repeating formations still reserve just the opening pack.
                if (ticket == TrapgateTicket && kind == Seats::Beast && !mixed && !row.interval)
                {
                    pack.first = std::min(pack.first, row.startTime);
                    ++pack.size;
                    pack.last = std::max(pack.last, row.startTime);
                    continue;
                }
                if (row.startTime < pack.first)
                {
                    pack.first = row.startTime;
                    pack.size = 0;
                }
                if (row.startTime == pack.first && !mixed) ++pack.size;
                pack.last = std::max(pack.last, LastAttempt(row));
            }
    });
    for (unsigned p = 0; p < packs.size(); ++p)
        for (unsigned i = 1; i < Seats::Count; ++i)
        {
            const auto& pack = packs[p][i];
            if (pack.first != std::numeric_limits<int>::max())
                out.Reserve(static_cast<Seats::Group>(i), p, std::max(pack.size, 1u), pack.last);
        }
    return out;
}
}
