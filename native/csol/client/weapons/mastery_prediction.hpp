// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../../scenario/custom/weapon_mastery.hpp"
#include "enchant_prediction.hpp"
#include <weaponinfo.h>
#include <in_buttons.h>
#include <algorithm>

namespace csol::client
{
inline scenario::custom::MasteryTiming masteryTiming{};
inline bool masteryPolicyReceived{};

inline void ResetMasteryPrediction()
{
    masteryTiming = {};
    masteryPolicyReceived = false;
}

inline unsigned MasteryTier(const weapon_data_t& data)
{
    return masteryPolicyReceived ? scenario::custom::DecodeMasteryTier(data.m_fReloadTime) : 0;
}

inline float MasteryReloadTime(const weapon_data_t& data, float duration)
{
    return duration * enchantPrediction.Reload(data.m_iId, masteryTiming.Reload(MasteryTier(data)));
}

inline float MasteryShotTime(const weapon_data_t& data, float duration)
{
    return duration * enchantPrediction.Shot(data.m_iId, masteryTiming.Shot(MasteryTier(data)));
}

inline float ScalePredictedTimer(float timer, double elapsed, float scale, float minimum, float tail = 0)
{
    if (scale == 1 || timer <= minimum) return timer;
    const auto duration = static_cast<float>(timer + elapsed) - tail;
    return std::max(minimum, static_cast<float>(duration * scale + tail - elapsed));
}

inline bool StockShotgunReloadClosing(int id, const weapon_data_t& before, const weapon_data_t& after, int sequence)
{
    // ReGameDLL's M3_PUMP and XM1014_PUMP are both sequence 4. The
    // reload close returns to stage zero, as does an interrupting shot.
    constexpr int xm1014 = 5;
    constexpr int m3 = 21;
    constexpr int pumpSequence = 4;
    return (id == xm1014 || id == m3) && before.m_fInSpecialReload && !after.m_fInSpecialReload &&
        sequence == pumpSequence;
}

// Stock HUD_PostRunCmd has already advanced all of its clocks by command.msec.
// Only scale clocks written by the committed action in that command.
template<class LocalState, class UserCommand>
void ApplyStockMasteryPrediction(const LocalState& from, LocalState& to, const UserCommand& cmd)
{
    const int id = from.client.m_iId;
    if (id <= 0 || id >= LegacyWeaponLimit || to.client.m_iId != id ||
        from.client.deadflag || from.client.health <= 0 || from.client.m_flNextAttack > 0)
        return;
    const auto& previous = from.weapondata[id];
    auto& current = to.weapondata[id];
    if (previous.m_iId != id) return;
    const auto tier = MasteryTier(previous);
    if (!tier && !enchantPrediction.Matches(id)) return;

    const auto elapsed = static_cast<double>(cmd.msec) / 1000.0;
    const auto reload = enchantPrediction.Reload(id, masteryTiming.Reload(tier));
    const auto scale = [&](float& timer, float factor, float floor, float tail = 0)
    {
        timer = ScalePredictedTimer(timer, elapsed, factor, floor, tail);
    };
    if (!previous.m_fInReload && current.m_fInReload)
    {
        scale(to.client.m_flNextAttack, reload, -0.001f);
        scale(current.m_flTimeWeaponIdle, reload, -0.001f, 0.5f);
        return;
    }
    if (previous.m_fInSpecialReload == 0 && current.m_fInSpecialReload == 1)
    {
        scale(to.client.m_flNextAttack, reload, -0.001f);
        scale(current.m_flTimeWeaponIdle, reload, -0.001f);
        scale(current.m_flNextPrimaryAttack, reload, -1.0f);
        scale(current.m_flNextSecondaryAttack, reload, -0.001f);
        return;
    }
    if (previous.m_fInSpecialReload == 1 && current.m_fInSpecialReload == 2)
    {
        scale(current.m_flTimeWeaponIdle, reload, -0.001f);
        scale(current.m_flNextReload, reload, -0.001f);
        return;
    }

    if (StockShotgunReloadClosing(id, previous, current, to.client.weaponanim))
    {
        scale(current.m_flTimeWeaponIdle, reload, -0.001f);
        return;
    }

    // The stock knife has no clip. Swing and stab both arm the two attack clocks.
    // Drawing or putting away the shield also arms them, but changes weapon state.
    constexpr int knife = 29;
    if (id == knife)
    {
        const float interval = masteryTiming.Shot(tier);
        if (current.m_iWeaponState == previous.m_iWeaponState &&
            current.m_flNextPrimaryAttack > 0 && current.m_flNextSecondaryAttack > 0 &&
            (previous.m_flNextPrimaryAttack <= 0 || previous.m_flNextSecondaryAttack <= 0) &&
            current.m_flNextPrimaryAttack > previous.m_flNextPrimaryAttack - elapsed &&
            current.m_flNextSecondaryAttack > previous.m_flNextSecondaryAttack - elapsed &&
            (cmd.buttons & (IN_ATTACK | IN_ATTACK2)))
        {
            scale(current.m_flNextPrimaryAttack, interval, -1.0f);
            scale(current.m_flNextSecondaryAttack, interval, -0.001f);
        }
        return;
    }
    if (!previous.m_fInReload && !previous.m_fInSpecialReload && previous.m_iClip <= 0) return;
    // The native reload transfer can occur in the same command as PrimaryAttack.
    // Measure from that replenished clip so the shot still owns its interval.
    const bool transferred = (previous.m_fInReload && !current.m_fInReload) ||
        (previous.m_fInSpecialReload == 2 && current.m_fInSpecialReload != 2);
    const auto loaded = transferred
        ? std::max(0.0f, from.client.vuser4[1] - to.client.vuser4[1]) : 0.0f;
    if (previous.m_iClip + loaded <= current.m_iClip || current.m_iClip < 0) return;
    const auto shot = enchantPrediction.Shot(id, masteryTiming.Shot(tier));
    const float deadline = current.m_flNextPrimaryAttack;
    if (deadline == std::max(-1.0f, static_cast<float>(previous.m_flNextPrimaryAttack - elapsed))) return;
    scale(current.m_flNextPrimaryAttack, shot, -1.0f);
    if (current.m_flNextSecondaryAttack == deadline)
        scale(current.m_flNextSecondaryAttack, shot, -0.001f);
}
}
