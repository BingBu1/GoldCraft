// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "scenario_arms.hpp"
#include "machinegun_prediction.hpp"

namespace csol::scenario_arms
{
struct Buttons
{
    bool primary{}, secondary{}, reload{}, canShoot{};
};
struct Action
{
    int animation{-1};
    bool fire{}, grenade{}, left{}, empty{};
    float spread{};
};

// Keep state on the engine snapshot. Replaying the same usercmd never spends
// a second grenade in an out-of-band counter, nor advances a global clock.
template<class WeaponData, class ClientData>
Action Simulate(const Weapon& gun, WeaponData& w, ClientData& player, Buttons buttons,
    Motion motion, float cycle, float reloadTime, int randomSequence, bool freeReload = false)
{
    Action result;
    if (player.m_flNextAttack > 0) return result;
    const bool dual = gun.id == DualMP7, svd = gun.id == Svd;
    if (!HasSecondary(gun.id)) buttons.secondary = false;
    if (w.m_fInReload)
    {
        const int space = std::max(0, gun.clip - w.m_iClip);
        const int moved = freeReload ? space : std::clamp(int(player.vuser4[1]), 0, space);
        w.m_iClip += moved;
        if (!freeReload) player.vuser4[1] -= moved;
        w.m_fInReload = 0;
    }
    const auto reload = [&] {
        if (w.m_iClip >= gun.clip || (!freeReload && player.vuser4[1] <= 0)) return;
        w.m_fInReload = 1;
        player.m_flNextAttack = reloadTime;
        w.m_flTimeWeaponIdle = reloadTime + .5f;
        result.animation = gun.reloadAnim;
        if (gun.id == AK || gun.id == WaterGun)
        {
            if (gun.id == AK) player.fov = 90;
            w.fuser1 = InitialAccuracy(gun.id);
            w.m_fInZoom = 0;
            w.m_iWeaponState &= ~Delayed;
        }
    };
    if (buttons.secondary && w.m_flNextSecondaryAttack <= 0)
    {
        if (gun.id == AK)
        {
            player.fov = player.fov == 90 || player.fov == 0 ? 55 : 90;
            w.m_flNextSecondaryAttack = .3f;
        }
        else if (svd && buttons.canShoot && ValidGrenades(w.iuser1))
        {
            if (ConsumeGrenade(w.iuser1, true))
            {
                result.grenade = true;
                result.animation = GrenadeAnimation;
                w.m_flNextPrimaryAttack = w.m_flNextSecondaryAttack = SvdGrenadeCycle;
                w.m_flTimeWeaponIdle = FireIdle(Svd);
            }
            else
            {
                result.empty = true;
                w.m_flNextSecondaryAttack = Empty(Svd);
            }
        }
    }
    else if (buttons.primary && w.m_flNextPrimaryAttack <= 0)
    {
        if (!buttons.canShoot) return result;
        result.spread = Spread(gun.id, w.fuser1, motion, true);
        if (!svd)
        {
            w.m_fInZoom = std::min(255, w.m_fInZoom + 1);
            w.fuser1 = Accuracy(gun.id, w.m_fInZoom);
            w.m_iWeaponState |= Delayed;
        }
        if (w.m_iClip <= 0)
        {
            result.empty = true;
            w.m_flNextPrimaryAttack = Empty(gun.id);
            return result;
        }
        result.fire = true;
        result.left = dual && (w.m_iWeaponState & Left);
        if (dual) w.m_iWeaponState ^= Left;
        --w.m_iClip;
        result.animation = FireAnimation(gun.id, result.left, w.m_iClip, randomSequence);
        w.m_flNextPrimaryAttack = w.m_flNextSecondaryAttack = cycle;
        w.m_flTimeWeaponIdle = FireIdle(gun.id);
    }
    else if (buttons.reload && w.m_flNextPrimaryAttack < 0)
        reload();
    else if (!buttons.primary && !buttons.secondary)
    {
        if (w.m_iWeaponState & Delayed)
        {
            w.m_iWeaponState &= ~Delayed;
            w.m_fInZoom = std::min(15, w.m_fInZoom);
            w.fuser2 = .4f;
        }
        if (w.m_fInZoom > 0 && w.fuser2 < 0)
        {
            --w.m_fInZoom;
            w.fuser2 = .0225f;
        }
        if (!w.m_iClip && (freeReload || player.vuser4[1] > 0) && w.m_flNextPrimaryAttack < 0)
            reload();
        else if (w.m_flTimeWeaponIdle <= 0 && (!dual || w.m_iClip))
        {
            result.animation = IdleAnimation(gun.id, w.m_iClip);
            w.m_flTimeWeaponIdle = Idle(gun.id);
        }
    }
    return result;
}

template<class WeaponData>
void UnpackClock(WeaponData& w, float& player)
{
    machineguns::UnpackTimers(w, &player);
    if (w.m_iWeaponState & Paired) w.m_flNextSecondaryAttack = w.m_flNextPrimaryAttack;
}

template<class WeaponData>
void Advance(WeaponData& w, float& player, unsigned msec)
{
    const float dt = machineguns::StepSeconds(msec);
    const auto tick = [dt](float& timer) { timer = std::max(-.001f, timer - dt); };
    tick(w.m_flNextPrimaryAttack);
    tick(w.m_flNextSecondaryAttack);
    tick(w.m_flTimeWeaponIdle);
    tick(w.fuser2);
    tick(player);
    if (w.m_flNextPrimaryAttack == w.m_flNextSecondaryAttack) w.m_iWeaponState |= Paired;
    else w.m_iWeaponState &= ~Paired;
    machineguns::StorePredictedTimers(w, player);
}
}
