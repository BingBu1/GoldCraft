// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "raid_rules.hpp"
#include "../../../scenario/custom/siren_wave.hpp"
#include <algorithm>
#include <bit>

namespace csol::siren_wave
{
// Both the infected and the salvaged weapon send the same two wavefronts.
// Trace only at release and stop if an engine callback invalidates the source.
inline void Cast(int message, edict_t* source, const Vector& center, float yaw,
                 const std::array<Vector, Horns>& horns, const raid::Horns& state,
                 const auto& current, const float* aimPitch = nullptr)
{
    // The player pulse damages all visible ordinary infected in the fan.
    // Bodies must not stop the wave at the muzzle. BSP and glass still do.
    const auto blockers = aimPitch ? ignore_monsters : dont_ignore_monsters;
    const auto targets = WorldOutline({center.x,center.y,center.z}, yaw, aimPitch);
    std::array<std::array<unsigned char, Samples>, Horns> reach{};
    for (int h = 0; h < Horns; ++h)
    {
        if (!std::isfinite(horns[h].LengthSquared())) return;
        if (!state.Intact(h)) continue;
        TraceResult throat{};
        UTIL_TraceLine(center, horns[h], blockers, dont_ignore_glass, source, &throat);
        if (!current()) return;
        if (throat.fStartSolid || throat.fAllSolid || throat.flFraction < 1) continue;
        for (int i = 0; i < Samples; ++i)
        {
            TraceResult tr{};
            UTIL_TraceLine(horns[h], Vector(targets[i].data()), blockers, dont_ignore_glass, source, &tr);
            if (!current()) return;
            if (!tr.fAllSolid && !tr.fStartSolid)
                reach[h][i] = static_cast<unsigned char>(255.f * std::clamp(tr.flFraction,0.f,state.Range(1.f)));
        }
    }
    MESSAGE_BEGIN(MSG_PAS, message, center);
    for (const Vector& p : {center, horns[0], horns[1]})
        for (int axis = 0; axis < 3; ++axis) WRITE_LONG(std::bit_cast<std::int32_t>(p[axis]));
    WRITE_LONG(std::bit_cast<std::int32_t>(yaw));
    for (const auto& limits : reach)
        for (int limit : limits) WRITE_BYTE(limit);
    if (aimPitch) WRITE_LONG(std::bit_cast<std::int32_t>(*aimPitch));
    MESSAGE_END();
}
}
