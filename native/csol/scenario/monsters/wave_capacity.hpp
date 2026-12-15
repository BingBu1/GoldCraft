// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>

namespace csol::scenario
{
// Custom wave limit. Ordinary monsters may fill the pool. Higher priorities
// retain the existing eviction policy, without reserving idle slots.
inline constexpr std::size_t WaveMonsterCapacity = 200;
}
