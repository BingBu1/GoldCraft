// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <cstddef>

enum class CSOLSpecialKind : std::size_t { Scp682, SirenHead, Count };
inline constexpr std::array<const char*, static_cast<std::size_t>(CSOLSpecialKind::Count)> CSOLSpecialClassnames{
    "monster_scp682", "monster_siren_head"
};
