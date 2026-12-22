// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>

namespace csol::machineguns
{
// Host protocol for the four machine guns only. Keep the old primary/rotary
// fields readable by older clients and leave mastery in m_fReloadTime.
inline constexpr int PrecisePrimary = 4, CommandEndSpin = 8;
inline constexpr float StepSeconds(unsigned msec)
{
    // Match the double multiply, then the float frametime in SV_RunCmd.
    return static_cast<float>(msec * .001);
}

template<class Data>
void PackPrimary(Data& w, float primary)
{
    // delta.lst truncates primary to ms. A positive residual indistinguishable
    // from zero can cause an extra shot. Each half survives factor 1000.
    const auto bits = std::bit_cast<std::uint32_t>(std::max(-.001f,primary));
    w.m_flPumpTime = float(bits & 65535u) / 64.f;
    w.m_fNextAimBonus = float(bits >> 16) / 64.f;
    w.m_iWeaponState |= PrecisePrimary;
}

template<class Data>
void PackTimers(Data& w, float primary, float endRemaining, bool haveEnd)
{
    PackPrimary(w,primary);
    if (haveEnd && std::isfinite(endRemaining) && endRemaining <= 6.f)
    {
        // A 22-bit signed timer at factor 1000 has space for 6s * 256.
        w.m_flNextReload = std::max(0.f,endRemaining) * 256.f;
        w.m_iWeaponState |= CommandEndSpin;
    }
}

template<class Data>
bool UnpackTimers(Data& w)
{
    // Deltas can refresh the command-end clock without resending the
    // primary timer flag. Each clock is valid independently.
    const auto half = [](float v) { return v >= 0 && v <= 65535.f / 64.f; };
    if ((w.m_iWeaponState & PrecisePrimary) && half(w.m_flPumpTime) && half(w.m_fNextAimBonus))
    {
        const auto lo = static_cast<std::uint32_t>(w.m_flPumpTime * 64.f + .5f);
        const auto hi = static_cast<std::uint32_t>(w.m_fNextAimBonus * 64.f + .5f);
        const float primary = std::bit_cast<float>(lo | (hi << 16));
        if (std::isfinite(primary) && std::abs(primary - w.m_flNextPrimaryAttack) <= .001001f)
            w.m_flNextPrimaryAttack = primary;
    }
    if ((w.m_iWeaponState & CommandEndSpin) && w.m_flNextReload >= 0 && w.m_flNextReload <= 1536.f)
        w.fuser3 = w.m_flNextReload / 256.f;
    else w.m_iWeaponState &= ~CommandEndSpin;
    return (w.m_iWeaponState & (PrecisePrimary | CommandEndSpin)) != 0;
}

template<class Data>
void StorePredictedTimers(Data& w)
{
    // A descendant can become the base for another command or a delta.
    // Keep the advertised fields in sync, without upgrading legacy states.
    if (w.m_iWeaponState & PrecisePrimary) PackPrimary(w,w.m_flNextPrimaryAttack);
    if (w.m_iWeaponState & CommandEndSpin) w.m_flNextReload = std::max(0.f,w.fuser3) * 256.f;
}
}
