// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "game_rules_gate.h"
#include <algorithm>
#include <cstdint>

namespace csol::scenario
{
// Local scenario rules requested by the host. Ordinary CS/ZP still use
// their configured mp_startmoney and mp_maxmoney values.
inline constexpr int InitialMoney = 7500;
inline constexpr int MaximumMoney = 32000;
}

std::int16_t CSOL_ClassicClearedRounds();

inline int CSOL_AccountStartMoney(int nativeMoney)
{
    if (!CSOL_UsesScenarioRules()) return nativeMoney;
    // MP 10270D00, 101A6E13 and 101A9677. This is the replacement balance
    // on entry, independent of money and levels carried by existing players.
    const int clears = CSOL_ClassicClearedRounds();
    if (!clears) return csol::scenario::InitialMoney;
    return (std::clamp)(csol::scenario::InitialMoney + 1000 * clears, 800, csol::scenario::MaximumMoney);
}

inline int CSOL_AccountMaxMoney(int nativeMoney)
{
    return CSOL_UsesScenarioRules() ? csol::scenario::MaximumMoney : nativeMoney;
}
