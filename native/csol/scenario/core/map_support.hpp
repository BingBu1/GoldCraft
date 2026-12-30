// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string_view>

namespace csol::scenario
{
// Concrete map lifecycles available for explicit server map selection. The
// automatic map-vote allowlist is separate until live acceptance is complete.
constexpr bool HasMapGameplay(std::string_view name, int subtype)
{
    return (name == "zs_deadend" && subtype == 1) ||
        (name == "zs_lostcity" && subtype == 0) ||
        (name == "zs_trap" && subtype == 0) ||
        (name == "zs_2gate" && subtype == 0) ||
        (name == "zs_chaos" && subtype == 4) ||
        (name == "zs_lastclue" && subtype == 1) ||
        (name == "zs_angra" && subtype == 1) ||
        ((name == "zs_nightmare" || name == "zs_nightmare_event" ||
          name == "zs_nightmare_lightzombie") && subtype == 1);
}
}
