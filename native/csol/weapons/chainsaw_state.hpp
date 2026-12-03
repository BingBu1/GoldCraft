// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <bit>
#include <cstdint>

namespace csol::chainsaw {

// Original x86 MP39f962f3: CHAINSAW_prop10C16FB0 and its named consumers.
// These are constructor defaults, before original property overrides.
struct Property { std::uint16_t offset; float value; };
inline constexpr std::array<Property, 21> Properties{{
    {0x038,38.f}, {0x070,108.f}, {0x0a8,72.f}, {0x0e0,99.f},
    {0x118,1.115f}, {0x150,.063f}, {0x188,3.f},
    {0x1c0,110.f}, {0x1f8,1500.f}, {0x230,500.f},
    {0x268,125.f}, {0x2a0,160.f}, {0x2d8,1.15f},
    {0x310,500.f}, {0x348,3200.f}, {0x380,180.f},
    {0x3b8,120.f}, {0x3f0,.9f}, {0x690,1200.f},
    {0x6c8,200.f}, {0x700,10.f}
}};
inline constexpr float CycleTime=Properties[5].value;
inline constexpr float SwingDelay=Properties[12].value;

// Direct weapon-field writes only. Engine/base-class callbacks and their
// re-entrancy guards belong in the eventual adapters. Do not commit this
// local result to a host weapon before the original callback ordering.
struct State {
    int clip{}, phase{};
    std::int32_t shots{};
    bool delayFire{};
    float primary{}, secondary{}, idle{};
};
enum Effect : unsigned {
    StopLoops=1, PrimaryTrace=2, RangeAttack=4, EmptyNotice=8,
    DefaultReload=16, DefaultDeploy=32, BaseHolster=64
};
struct Effects {
    int animation{-1}, playerAnimation{-1}, event1{-1}, event2{-1};
    unsigned flags{};
};

constexpr float Deadline(double now,float interval) noexcept
{ return static_cast<float>(now+static_cast<double>(interval)); }

// MP11025840 / client02632EF0. Mode53 resets empty state without the
// ordinary spin-down animation; it is the original service mode number.
inline Effects Primary(State& s,double now,int originalMode,bool server) noexcept
{
    Effects e;
    if(s.clip<=0) {
        if(originalMode==53) s.phase=0;
        else {
            if(s.phase==1) {
                e.animation=5;
                s.primary=s.idle=Deadline(now,1.5f);
                s.phase=0;
            }
            if(server)e.flags=EmptyNotice;
        }
        return e;
    }
    if(s.phase!=1) {
        e.animation=3;
        s.idle=Deadline(now,.5f);
        s.phase=1;
        s.primary=Deadline(now,.5f);
        e.event1=e.event2=0;
        return e;
    }
    s.shots=std::bit_cast<std::int32_t>(
        std::bit_cast<std::uint32_t>(s.shots)+1u);
    s.delayFire=true;
    --s.clip;
    e.playerAnimation=5;
    e.flags=PrimaryTrace;
    e.animation=4;
    s.idle=0.f;
    s.primary=s.secondary=Deadline(now,CycleTime);
    e.event1=0;e.event2=1;
    return e;
}

// MP10FB4F40 / client02633740. Secondary works with an empty fuel tank;
// neither branch decrements fuel. The host supplies original seeded RNG.
inline Effects Secondary(State& s,double now,int randomBit) noexcept
{
    Effects e;
    e.flags=StopLoops|RangeAttack;
    s.phase=2;
    e.playerAnimation=6;
    e.animation=(s.clip>0?8:10)-(randomBit!=0);
    s.idle=Deadline(now,1.5f);
    s.primary=s.secondary=Deadline(now,SwingDelay);
    e.event1=1;e.event2=0;
    return e;
}

// MP11025D80 / client02633400. ResetEmptySound and GetAutoaimVector
// precede this decision even while the idle deadline has not elapsed.
inline Effects Idle(State& s,double now) noexcept
{
    Effects e;
    if(s.idle>static_cast<float>(now))return e;
    if(s.phase==1) {
        e.flags=StopLoops;e.animation=5;
        s.primary=s.idle=Deadline(now,1.5f);
    } else if(s.clip<=0) {
        e.flags=StopLoops;e.animation=11;
        s.idle=Deadline(now,1.7f);
    } else {
        e.animation=0;
        s.idle=Deadline(now,5.f);
    }
    s.phase=0;
    return e;
}

// MP11025CB0 / client02633330. accepted is the actual DefaultReload
// result. That base callback owns clip transfer and attack deadlines.
inline Effects Reload(State& s,double now,int reserve,bool accepted) noexcept
{
    Effects e;
    if(reserve<=0)return e;
    e.flags=DefaultReload;
    if(!accepted)return e;
    e.playerAnimation=9;
    s.delayFire=false;s.shots=0;s.phase=0;
    s.idle=Deadline(now,3.f);
    return e;
}

// MP110271F0 / client02634560 reset only these two direct fields.
// The draw sequence is the DefaultDeploy argument, not a played-animation
// assertion; timing and success remain owned by the real base callback.
inline Effects Deploy(State& s) noexcept
{
    s.shots=0;s.phase=0;
    Effects e;e.flags=DefaultDeploy;e.animation=s.clip>0?1:2;return e;
}

// MP110267E0 / client02633900 stop the two loops before BaseHolster.
// They do not directly zero phase, shots, fuel or delayFire.
inline Effects Holster() noexcept
{ Effects e;e.flags=StopLoops|BaseHolster;return e; }

} // namespace csol::chainsaw
