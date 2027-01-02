// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace csol::scenario
{
struct MonsterType;
struct ConfigError;
struct MonsterAppearance
{
    std::uint16_t index{};
    std::string_view name;
    std::string_view model;
    std::array<float, 3> mins{};
    std::array<float, 3> maxs{};
    bool healthSummary{};
    // Original appearance record +0x2c and its death-sound entry. The death
    // timer is independent of animation length; zero seconds is valid.
    float deathSeconds{};
    std::string_view deathSound;
    // Original appearance +0x20/+0x24/+0x28. These are independent of
    // the collision hull (notably Deimos and Oberon).
    float feetZ{};
    float centroidZ{};
    float eyesZ{};
    // Original appearance +0x34. Null in 140 of the 143 ordered rows.
    std::string_view ambientSound{};
};

inline constexpr std::size_t MonsterAppearanceCount = 143;
std::span<const MonsterAppearance, MonsterAppearanceCount> MonsterAppearances();
// Keep the original 143-entry API and order. Server-only aliases use
// independent model slots, including in the cold resource audit.
inline constexpr std::size_t ServerAppearanceCount = MonsterAppearanceCount + 2;
std::span<const MonsterAppearance, ServerAppearanceCount> ServerMonsterAppearances();
// Original mode15 catalog: exact, case-sensitive name; first match wins.
// A numeric string is a name, not an index. Unknown names have no fallback.
const MonsterAppearance* FindMonsterAppearance(std::string_view name);
// MP 11380280, mode15. This is a statistics predicate, not skill/Boss AI
// selection. Unknown appearances fail instead of becoming ordinary kills.
bool MonsterStatisticsBoss(const MonsterType* type, int cachedMapId, int currentMapId,
    bool& output, ConfigError& error);
}
