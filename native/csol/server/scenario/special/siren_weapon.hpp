// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../../scenario/custom/siren_wave.hpp"
#include <algorithm>

class CBasePlayerItem;

namespace csol::raid
{
void RegisterSirenWeapon();
const char *SirenWorldModel(const CBasePlayerItem *item);
int SirenCharge(const CBasePlayerItem &item);

struct SirenWeapon
{
    static constexpr int Id = siren_wave::WeaponId;
    static constexpr int Capacity = 100, Cost = 20, Recharge = 5;
    static constexpr float BaseDamage = 1200.f;
    // v_emitter.mdl at 30 fps. The open palm reaches the bell on frame 9.
    static constexpr float DrawTime = 12.f / 30;
    static constexpr float ImpactTime = 9.f / 30;
    static constexpr float RecoveryTime = 25.f / 30;
    enum class Phase { Packed, Drawing, Ready, Swing, Recoil };
    enum class Action { None, Idle, Slap, Pulse, Return };
    Phase phase{Phase::Packed};
    int energy{Capacity};
    float start{}, nextCharge{};
    bool pressed{};

    bool Committed() const { return phase == Phase::Swing || phase == Phase::Recoil; }
    bool ImpactDue(float now) const { return phase == Phase::Swing && now >= start + ImpactTime; }
    void Draw(float now, bool down)
    {
        phase = Phase::Drawing;
        start = now;
        nextCharge = now + 1.f;
        pressed = down;
    }
    void Holster() { phase = Phase::Packed; }

    Action Tick(float now, bool attack, bool cancel, bool canShoot = true)
    {
        const bool press = attack && !pressed;
        pressed = attack;
        if (phase == Phase::Packed) return Action::None;
        if (phase == Phase::Swing)
        {
            if (!ImpactDue(now)) return Action::None;
            phase = Phase::Recoil;
            energy -= Cost;
            nextCharge = now + 1.f;
            return Action::Pulse;
        }
        // Only the equipped weapon charges. Redeploying starts a fresh second.
        if (energy < Capacity && now >= nextCharge)
        {
            const int ticks = std::min(Capacity / Recharge, 1 + int(now - nextCharge));
            energy = std::min(Capacity, energy + ticks * Recharge);
            nextCharge += ticks;
        }
        if (phase == Phase::Recoil && now < start + RecoveryTime) return Action::None;
        if (cancel) return Action::Return;
        if (phase == Phase::Drawing && now < start + DrawTime) return Action::None;
        if (press && canShoot && energy >= Cost)
        {
            phase = Phase::Swing;
            start = now;
            return Action::Slap;
        }
        if (phase == Phase::Ready) return Action::None;
        phase = Phase::Ready;
        return Action::Idle;
    }
};
}
