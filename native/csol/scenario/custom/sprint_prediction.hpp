// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cmath>

namespace csol::scenario::custom
{
inline constexpr char SprintPhysicsKey[] = "cso_spr";
inline float ScenarioGroundSpeed(float weaponSpeed, bool ducking, bool running) noexcept
{
    return running && !ducking ? weaponSpeed * 1.5f : weaponSpeed;
}

// Run once on the command copy handed to PM, on both sides. The authoritative
// clientmaxspeed already includes the weapon and status. Never raise it here.
template<class Move> inline void ApplySprintMovement(Move& move) noexcept
{
    if (move.dead || move.spectator || move.movetype != 3 || !(move.clientmaxspeed > 0) ||
        !std::isfinite(move.clientmaxspeed)) return;
    if (move.clientmaxspeed > move.maxspeed) move.maxspeed = move.clientmaxspeed;
    // The stock CS keyboard axes top out at 400 even when the weapon allows
    // more. Preserve partial input, and let native PM normalize diagonals.
    if (move.clientmaxspeed <= 400.f) return;
    auto& cmd = move.cmd;
    const float length2 = cmd.forwardmove * cmd.forwardmove + cmd.sidemove * cmd.sidemove;
    if (length2 < 400.f * 400.f || length2 >= move.clientmaxspeed * move.clientmaxspeed) return;
    const float scale = move.clientmaxspeed / std::sqrt(length2);
    cmd.forwardmove *= scale;
    cmd.sidemove *= scale;
}
}
