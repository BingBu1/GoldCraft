// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <optional>

namespace csol::scenario::custom
{
struct HordeControls
{
    double intervalSeconds{}, probability{}, durationSeconds{};
    int extraZombies{};
};

struct MonsterPopulationControls
{
    // A missing phase limit leaves native wave accounting in charge.
    // In particular, a disabled day/night clock never disables the lottery.
    std::optional<int> base;
    int perPlayer{};
    std::optional<HordeControls> horde;
};
}
