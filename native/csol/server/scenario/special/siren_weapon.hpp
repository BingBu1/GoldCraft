// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

class CBasePlayerItem;

namespace csol::raid
{
void RegisterSirenWeapon();
const char *SirenWorldModel(const CBasePlayerItem *item);

struct SirenWeapon
{
    static constexpr int Id = 1019;
    // v_emitter.mdl at 30 fps. The open palm reaches the bell on frame 9.
    static constexpr float DrawTime = 12.f / 30;
    static constexpr float ImpactTime = 9.f / 30;
    static constexpr float RecoveryTime = 25.f / 30;
    enum class Phase { Empty, Packed, Drawing, Ready, Swing, Recoil };
    enum class Action { None, Idle, Slap, Pulse, Return };
    Phase phase{};
    float start{};
    bool pressed{};

    bool Committed() const { return phase == Phase::Swing || phase == Phase::Recoil; }
    bool Empty() const { return phase == Phase::Empty; }
    void Draw(float now, bool down)
    {
        if (Empty() || Committed()) return;
        phase = Phase::Drawing;
        start = now;
        pressed = down;
    }
    void Holster()
    {
        if (!Empty()) phase = Committed() ? Phase::Empty : Phase::Packed;
    }
    Action Tick(float now, bool attack, bool cancel)
    {
        const bool press = attack && !pressed;
        pressed = attack;
        if (Empty() || phase == Phase::Packed) return Action::None;
        if (phase == Phase::Swing)
        {
            if (now < start + ImpactTime) return Action::None;
            phase = Phase::Recoil;
            return Action::Pulse;
        }
        if (phase == Phase::Recoil)
        {
            if (now < start + RecoveryTime) return Action::None;
            Holster();
            return Action::Return;
        }
        if (cancel) return Action::Return;
        const bool drawing = phase == Phase::Drawing;
        if (drawing && now < start + DrawTime) return Action::None;
        if (press)
        {
            phase = Phase::Swing;
            start = now;
            return Action::Slap;
        }
        phase = Phase::Ready;
        return drawing ? Action::Idle : Action::None;
    }
};
}
