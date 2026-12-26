// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cmath>

namespace csol::soul
{
inline constexpr int Id = 692, Clip = 80, MaxEnergy = 110, Threshold = 30;
inline constexpr int JadeCost = 9, MaxJade = 3 * JadeCost;
inline constexpr char Classname[] = "weapon_soulreaperex";
inline constexpr float DrawTime = .1f, Cycle = .185f, StrikeCycle = 1.15f;
inline constexpr float Recharge = .67f, Drain = .054f, ManualLock = 1.f;
inline constexpr float Metre = 39.37f, AutoRadius = 5 * Metre, OrbSpeed = 1900.f;
inline constexpr float OrbRadius = 3.5f * Metre, AutoCycle = .85f;
inline constexpr float FanRange = 11 * Metre, FanCos = .42261826174f; // cos(130° / 2)
inline constexpr float StrikeRange = 51 * Metre, StrikeRadius = 4 * Metre;
inline constexpr float RingRadius = 6 * Metre, ShieldRadius = 7 * Metre;
inline constexpr int BulletDamage = 2415, FanDamage = 1075, OrbDamage = 14700;
inline constexpr int RingDamage = 2592, StrikeDamage = 32832, ShieldDamage = 16000;

enum Animation { Idle, Shoot, Reload, Draw, Throw, ThrowC, IdleC, ShootC, ReloadC, ChangeCA };
enum class Action { None, Idle, Empty, Shoot, Manual, Start, Strike, Reload, Exhausted };
struct Step
{
    Action action{};
    int animation{-1};
};
inline float Countdown(float value, float dt) { return std::max(-.001f, value - dt); }

// One per weapon. The two attack timers belong to GoldSrc and advance in
// PlayerPostThink even in a holster. The player draw timer is independent.
struct State
{
    int clip{Clip}, energy{}, jade{};
    bool striking{}, reloading{};
    float primary{}, secondary{}, idle{1.f}, strikeLock{}, tick{Recharge};

    int Skin() const { return striking ? 1 : energy >= Threshold ? 2 : 0; }
    void Gain(int amount) { energy = std::min(MaxEnergy, energy + amount); }
    void Deploy()
    {
        striking = reloading = false;
        idle = 1;
    }
    void Holster()
    {
        // All seven active switches in the two captures have a +2 update
        // while inactive. A plain holster must never generate a free tick.
        if (striking) { Gain(2); tick = Recharge; }
        striking = reloading = false;
    }
    bool HasOrb() const { return jade >= JadeCost; }
    bool AutoOrb()
    {
        if (!HasOrb()) return false;
        jade -= JadeCost;
        return true;
    }
    // Only dedicated timers are advanced here. Maintain phase across slow
    // commands. Never accumulate a batch of free ticks at the energy cap.
    Step Advance(float seconds)
    {
        if (!(seconds > 0) || !std::isfinite(seconds)) return {};
        strikeLock = Countdown(strikeLock, seconds);
        tick -= seconds;
        if (tick > 0) return {};
        const float period = striking ? Drain : Recharge;
        const int steps = 1 + int(std::min(float(MaxEnergy), -tick / period));
        tick += steps * period;
        if (tick <= 0) tick = period;
        if (!striking) { Gain(2 * steps); return {}; }
        energy = std::max(0, energy - steps);
        if (energy) return {};
        striking = false;
        tick = 1.f;
        idle = .7f;
        return {Action::Exhausted, ChangeCA};
    }
    Step Input(bool left, bool right, bool reload, float shotInterval = Cycle)
    {
        if (reloading) return {};
        // Overlapping inputs take precedence even in the short A cycle.
        // A preceding orb or strike does impose its own C recovery.
        const bool start = !striking && left && right && energy >= Threshold && strikeLock <= 0;
        if (start || (striking && left && primary <= 0))
        {
            if (start) { energy -= 20; striking = true; tick = Drain; }
            primary = secondary = strikeLock = StrikeCycle;
            idle = 1.03f;
            return {start ? Action::Start : Action::Strike, ShootC};
        }
        if (right && !left && secondary <= 0 && HasOrb())
        {
            jade -= JadeCost;
            primary = .2f;
            secondary = .6f;
            strikeLock = ManualLock;
            idle = 1.03f;
            return {Action::Manual, striking ? ThrowC : Throw};
        }
        if (left && !striking && primary <= 0)
        {
            if (!clip) { primary = .2f; return {Action::Empty}; }
            --clip;
            jade = std::min(MaxJade, jade + 1);
            primary = secondary = shotInterval;
            idle = 1.03f;
            return {Action::Shoot, Shoot};
        }
        if (!left && !right && (reload || !clip) && clip < Clip && primary <= 0)
        {
            reloading = true;
            idle = 2.03f;
            return {Action::Reload, striking ? ReloadC : Reload};
        }
        if (idle <= 0)
        {
            idle = 80.3f;
            return {Action::Idle, striking ? IdleC : Idle};
        }
        return {};
    }
};

// Host adaptation for the missing dedicated server. Separate deadlines keep
// movement restrictions out of the original ring and restore only our gravity.
struct Control
{
    float dx{}, dy{}, pushUntil{}, slowUntil{}, limit{}, previousGravity{}, appliedGravity{};
    bool Active() const { return pushUntil > 0 || slowUntil > 0; }
    void Clear(float& gravity)
    {
        if (slowUntil > 0 && gravity == appliedGravity) gravity = previousGravity;
        *this = {};
    }
    void Slow(float now, float duration, float speed, float& gravity, float target)
    {
        if (slowUntil <= 0 || gravity != appliedGravity) previousGravity = gravity;
        slowUntil = now + duration;
        limit = speed;
        gravity = appliedGravity = target;
    }
    void Impulse(float now, float x, float y, float speed, float duration)
    {
        const float length = std::sqrt(x*x + y*y);
        const float scale = length > 0 ? speed / length : 0;
        dx = x * scale; dy = y * scale;
        pushUntil = now + duration;
    }
    void Move(float now, float& x, float& y, float& gravity)
    {
        if (slowUntil > 0 && now >= slowUntil)
        {
            if (gravity == appliedGravity) gravity = previousGravity;
            slowUntil = 0;
        }
        if (now < pushUntil) { x = dx; y = dy; return; }
        pushUntil = 0;
        const float squared = x*x + y*y;
        if (slowUntil > 0 && squared > limit*limit)
        {
            const float scale = limit / std::sqrt(squared);
            x *= scale; y *= scale;
        }
    }
};

struct Shield
{
    int hits{};
    float readyAt{}, protectedUntil{};
    void Reset(float now) { hits = 0; readyAt = now + 60; protectedUntil = 0; }
    void Hit() { if (hits < 20) ++hits; }
    bool Ready(float now) const { return hits == 20 && now >= readyAt; }
    enum class Result { Accept, Block, Counter };
    Result Damage(float now, float damage, float health)
    {
        if (!(damage > 0 && health > 0)) return Result::Accept;
        if (now < protectedUntil) return Result::Block;
        if (damage < health || !Ready(now)) return Result::Accept;
        Reset(now);
        protectedUntil = now + 2;
        return Result::Counter;
    }
    static int Heal(int targets) { return std::clamp(targets, 0, 10) * 200; }
};

// The project's active prediction record uses 7 bits for m_iWeaponState,
// 16 signed bits scaled by 128 for iuser1, and milliseconds for fuser1.
// Never overwrite the shared mastery tier in m_fReloadTime.
template<class Data> inline void Write(const State& value, Data& data)
{
    data.m_iClip = value.clip;
    data.m_fInReload = value.reloading;
    data.m_iWeaponState = (value.jade << 1) | int(value.striking);
    data.iuser1 = value.energy;
    data.m_flNextPrimaryAttack = value.primary;
    data.m_flNextSecondaryAttack = value.secondary;
    data.m_flTimeWeaponIdle = value.idle;
    data.fuser1 = value.strikeLock;
    data.fuser2 = value.tick * 8;
}
template<class Data> inline State Read(const Data& data)
{
    State value;
    value.clip = std::clamp(int(data.m_iClip), 0, Clip);
    value.striking = (data.m_iWeaponState & 1) != 0;
    value.jade = std::min(MaxJade, (data.m_iWeaponState >> 1) & 31);
    value.energy = std::clamp(int(data.iuser1), 0, MaxEnergy);
    value.reloading = data.m_fInReload != 0;
    value.primary = data.m_flNextPrimaryAttack;
    value.secondary = data.m_flNextSecondaryAttack;
    value.idle = data.m_flTimeWeaponIdle;
    value.strikeLock = data.fuser1;
    value.tick = data.fuser2 / 8;
    return value;
}
struct Gauge { int width, alpha; };
inline Gauge GaugeSegment(int jade, int segment)
{
    const int units = std::clamp(jade - segment * JadeCost, 0, JadeCost);
    return {units * 36 / JadeCost, units == JadeCost ? 255 : units ? 77 : 0};
}
}
