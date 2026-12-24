// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>

namespace csol::scenario
{
// Physical storage for the largest random horde. Mode 15 normally admits
// only 45 wave monsters. Independent special slots do not spend this budget.
inline constexpr std::size_t WaveMonsterCapacity = 200;
}
