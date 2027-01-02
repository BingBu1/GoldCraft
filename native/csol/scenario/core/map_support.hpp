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
        ((name == "zs_trap" || name == "zs_trapgate") && subtype == 0) ||
        (name == "zs_2gate" && subtype == 0) ||
        (name == "zs_lastclue" && subtype == 1) ||
        (name == "zs_chaos" && subtype == 4) ||
        // Host event maps keep the original five stages and select their
        // own last boss through stage six in the map's TRG and WAVE tables.
        ((name == "zs_nightmare" || name == "zs_nightmare_event" ||
          name == "zs_nightmare_lightzombie") && subtype == 1) ||
        // Season 2 map106 (maplist col58=1, col67=2). The BSP holds only the
        // season-1 marker/trigger classes; Dione 30300 is the zs_trace subset.
        (name == "zs_trace" && subtype == 1) ||
        // 117 has its own two-stage tables, action markers and Angra (30700).
        (name == "zs_angra" && subtype == 1) ||
        // Season 2 map113 (col58=1, col67=2): Revenant 30600 with its
        // fireball/blaze/inferno/inferno_sky, revenant_groggy/spring_cooler,
        // trigger_speed and ze_counter. mount_weapon and particle_emitter are
        // not rebuilt (docs/2026-11-10_实现-亡灵地狱火与眩晕机关-report.md).
        (name == "zs_decoy" && subtype == 1) ||
        // Season 5 maps 146/147/148 (subtype 1), chained by trigger_nextmap.
        // zs_destination client icons, the client MPToCL 96/203 consumers
        // are not rebuilt (docs/2026-11-16_取证-灾难先兆三图接入-report.md).
        (name == "zs_evacuate1" && subtype == 1) ||
        (name == "zs_evacuate2" && subtype == 1) ||
        (name == "zs_evacuate3" && subtype == 1) ||
        (name == "at_attack" && subtype == 1);
}
}
