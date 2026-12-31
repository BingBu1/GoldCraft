// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../../scenario/core/classic_survival.hpp"
#include <cstddef>
#include <iterator>
#include <string_view>

namespace csol::client::challenge_text
{
// Only these host-defined v4 cards put the modern grade on the first
// physical line. All remaining lines describe the shared route or stages.
inline constexpr std::wstring_view ClassicIntro = L"本服自定义，经典难度。";
inline constexpr std::size_t Count = std::size(scenario::ChallengeMaps);
inline constexpr std::size_t Index(int ticket)
{
    return std::size_t(ticket) - scenario::ChallengeMaps[0].voteId;
}
static_assert([] {
    for (std::size_t i=0; i<Count; ++i)
        if (Index(scenario::ChallengeMaps[i].voteId) != i) return false;
    return true;
}());
}
