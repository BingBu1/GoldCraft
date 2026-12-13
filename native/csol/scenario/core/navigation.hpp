// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "config.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace csol::scenario
{
struct NavPoint { float x{}, y{}, z{}; };
struct NavHidingSpot
{
    std::uint32_t id{};
    NavPoint position;
    std::uint8_t flags{};
};
struct NavApproach
{
    std::uint32_t here{}, previous{}, next{};
    std::uint8_t previousHow{}, nextHow{};
};
struct NavEncounterSpot { std::uint32_t id{}; std::uint8_t position{}; };
struct NavEncounter
{
    std::uint32_t from{}, to{};
    std::uint8_t fromDirection{}, toDirection{};
    std::vector<NavEncounterSpot> spots;
};
struct NavAreaRecord
{
    std::uint32_t id{};
    std::uint8_t attributes{};
    NavPoint low, high;
    float northEastZ{}, southWestZ{};
    std::array<std::vector<std::uint32_t>, 4> connections;
    std::vector<NavHidingSpot> hidingSpots;
    std::vector<NavApproach> approaches;
    std::vector<NavEncounter> encounters;
    std::uint16_t place{};
};
struct NavigationFile
{
    std::uint32_t bspSize{};
    std::vector<std::string> places;
    std::vector<NavAreaRecord> areas;
    std::size_t trailingBytes{};
};

// Broad phase only. The SDK still decides overlap. A sorted prefix maximum
// also covers reversed corners without changing the engine's extents.
template<class Overlaps, class Emit>
void VisitNavigationOverlaps(std::span<const NavAreaRecord> areas, Overlaps overlaps, Emit emit)
{
    struct Interval { float low, high; std::size_t index; };
    std::vector<Interval> intervals;
    intervals.reserve(areas.size());
    for (const auto& area : areas)
        intervals.push_back({(std::min)(area.low.x, area.high.x),
            (std::max)(area.low.x, area.high.x), intervals.size()});
    std::sort(intervals.begin(), intervals.end(),
        [](const Interval& a, const Interval& b) { return a.low < b.low; });
    for (std::size_t i = 1; i < intervals.size(); ++i)
        intervals[i].high = (std::max)(intervals[i].high, intervals[i - 1].high);

    std::vector<std::size_t> matches;
    for (std::size_t i = 0; i < areas.size(); ++i)
    {
        const auto& area = areas[i];
        auto candidate = std::upper_bound(intervals.begin(), intervals.end(), area.low.x,
            [](float value, const Interval& entry) { return value < entry.high; });
        matches.clear();
        for (; candidate != intervals.end() && candidate->low < area.high.x; ++candidate)
        {
            const auto j = candidate->index;
            if (i != j && overlaps(i, j)) matches.push_back(j);
        }
        // SDK overlap lists are traversed in file order, including equal extents.
        std::sort(matches.begin(), matches.end());
        for (const auto j : matches) emit(i, j);
    }
}

// The first-season source map uses v5. Older location-file conversion is a
// separate format: report it explicitly instead of reading v1..4 as v5.
// Errors retain the byte offset in this binary format.
bool ReadNavigationV5(std::span<const std::byte> bytes, NavigationFile& output,
    ConfigError& error);
}
