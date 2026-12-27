// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/weapons/soulreaperex.hpp"
#include "../../native/csol/weapons/soulreaperex_resources.hpp"
#include <cassert>
#include <cmath>
#include <iostream>
#include <limits>
#include <cstdlib>

namespace s = csol::soul;
using s::Action;
namespace
{
struct Wire
{
    int m_iClip{}, m_fInReload{}, m_iWeaponState{}, iuser1{};
    float m_flNextPrimaryAttack{}, m_flNextSecondaryAttack{}, m_flTimeWeaponIdle{};
    float fuser1{}, fuser2{}, m_fReloadTime{4};
};
int checks{};
void Check(bool ok)
{
    ++checks;
    if (!ok) { std::cerr << "soul state failure #" << checks << '\n'; std::abort(); }
}
void Tick(s::State& state, float dt)
{
    state.primary=s::Countdown(state.primary,dt);
    state.secondary=s::Countdown(state.secondary,dt);
    state.idle=s::Countdown(state.idle,dt);
    state.Advance(dt);
}
void Inputs()
{
    s::State state;
    Check(state.clip==80 && !state.energy && !state.jade);
    for (int i=0; i<15; ++i) Tick(state,.67f);
    Check(state.energy==30 && state.Skin()==2);
    Check(state.Input(true,false,false).action==Action::Shoot && state.clip==79);
    Tick(state,.071f);
    Check(state.Input(true,true,false).action==Action::Start);
    Check(state.energy==10 && state.striking && state.primary==1.15f && state.Skin()==1);
    Tick(state,.109f);
    Check(state.energy==8);
    state.Holster();
    Check(!state.striking && state.energy==10);
    Tick(state,.2f);
    const auto lock=state.primary;
    state.Deploy();
    Check(std::abs(lock-.841f)<1e-5f && state.primary==lock && state.secondary==lock);
    Check(state.Input(true,true,false).action==Action::None);
    Tick(state,lock+.001f);
    Check(state.Input(true,false,false).action==Action::Shoot);
    state.energy=23;
    state.jade=27;
    Tick(state,.19f);
    state.Holster();
    state.Deploy();
    Check(state.energy==23 && state.primary<=0);
    Check(state.Input(true,true,false).action==Action::Shoot && state.jade==27);
    Check(state.clip==77);
    Tick(state,.2f);
    state.energy=90;
    Check(state.Input(false,true,false).action==Action::Manual && state.jade==18);
    Check(state.primary==.2f && state.secondary==.6f && state.strikeLock==1.f);
    Tick(state,.25f);
    Check(state.Input(true,true,false).action==Action::Shoot);
    Tick(state,.76f);
    Check(state.Input(true,true,false).action==Action::Start);
    const int before=state.clip;
    Tick(state,1.151f);
    Check(state.Input(true,false,false).action==Action::Strike);
    Check(state.clip==before);
    state.energy=1;
    state.tick=.054f;
    Check(state.Advance(.054f).action==Action::Exhausted && !state.striking && !state.energy);
    state.Advance(.99f);
    Check(!state.energy);
    state.Advance(.011f);
    Check(state.energy==2);
    state.Advance(1200.f);
    Check(state.energy==110 && state.tick>0);
    auto copy=state;
    state.Advance(std::numeric_limits<float>::quiet_NaN());
    Check(state.energy==copy.energy && state.tick==copy.tick);
    state={}; state.clip=0;
    Check(state.Input(true,false,false).action==Action::Empty);
    Tick(state,.201f);
    Check(state.Input(false,false,false).action==Action::Reload);
    Check(state.reloading && state.Input(true,true,true).action==Action::None);
    state.Holster();
    Check(!state.reloading);
    state={}; state.energy=38; state.jade=27;
    for (const int remaining : {18,9,0})
    {
        Check(state.Input(false,true,false).action==Action::Manual);
        Check(state.jade==remaining);
        Tick(state,.601f);
    }
    Check(!state.AutoOrb() && state.Input(false,true,false).action!=Action::Manual);
    state.jade=9;
    const auto primary=state.primary, secondary=state.secondary;
    Check(state.AutoOrb() && state.primary==primary && state.secondary==secondary && !state.jade);
}
void Cadence()
{
    // A uses the same fixed .185 second primary and secondary locks as MP.
    // The next shot belongs to the first eligible command, even across
    // alternating short and long frames. C may interrupt that A recovery.
    for (int msec : {5, 10, 16, 17, 33})
    {
        s::State state;
        int since=0, shots=0;
        for (int i=0; shots<80 && i<5000; ++i)
        {
            const auto action=state.Input(true,false,false).action;
            if (action==Action::Shoot)
            {
                if (shots) Check(since>=185 && since<=185+msec);
                Check(state.primary==.185f && state.secondary==.185f);
                ++shots;
                since=0;
            }
            else Check(since<=185);
            const int delta=msec+(i&1 && msec==16);
            Tick(state,delta*.001f);
            since+=delta;
        }
        Check(shots==80 && state.clip==0 && state.jade==27);
    }
}
void WireRoundTrip()
{
    for (int j=0; j<=27; ++j) for (int e=0; e<=110; ++e)
    for (const bool mode : {false,true}) for (const bool reload : {false,true})
    {
        s::State a;
        a.jade=j; a.energy=e; a.striking=mode; a.reloading=reload;
        a.primary=.84f; a.secondary=.79f; a.strikeLock=.74f;
        a.tick=mode?.054f:.67f;
        Wire w;
        s::Write(a,w);
        Check(w.m_iWeaponState>=0 && w.m_iWeaponState<128 && w.iuser1<=110 && w.m_fReloadTime==4);
        const auto b=s::Read(w);
        Check(b.jade==j && b.energy==e && b.striking==mode && b.reloading==reload &&
            a.primary==b.primary && a.secondary==b.secondary && a.tick==b.tick && a.strikeLock==b.strikeLock);
    }
    for (int j=0; j<=27; ++j) for (int i=0; i<3; ++i)
    {
        const auto segment=s::GaugeSegment(j,i);
        Check(segment.width==std::clamp((j-9*i)*4,0,36));
        Check(segment.alpha==(j<=9*i ? 0 : j>=9*(i+1) ? 255 : 77));
    }
}
void EventCoordinates()
{
    for (auto event : {s::Event::Fire, s::Event::Launch, s::Event::Strike})
    for (const bool end : {false, true})
    {
        const float scale=s::PositionScale(event,end);
        const float distance=end ? (event==s::Event::Launch ? 8192.f : s::StrikeRange) : 0.f;
        for (const float start : {-4095.875f,-4012.25f,0.f,2919.2f,4095.875f})
        for (const float sign : {-1.f,1.f})
        {
            const float target=start+distance*sign;
            Check(std::abs(target-s::Position(target,scale)/scale) < 1.f/scale);
        }
        Check(s::Position(std::numeric_limits<float>::quiet_NaN(),scale)==0);
        Check(s::Position(50000,scale)==32767 && s::Position(-50000,scale)==-32768);
    }
}
void Effects()
{
    s::Shield shield;
    using Result=s::Shield::Result;
    shield.Reset(10);
    for (int i=0; i<19; ++i) shield.Hit();
    Check(shield.Damage(70,100,100)==Result::Accept);
    shield.Hit();
    Check(shield.Damage(69.999f,100,100)==Result::Accept);
    Check(shield.Damage(70,99,100)==Result::Accept);
    Check(shield.Damage(70,100,100)==Result::Counter);
    Check(shield.Damage(70,100,100)==Result::Block);
    Check(shield.Damage(71.99f,5000,10)==Result::Block);
    Check(shield.Damage(72,100,100)==Result::Accept && !shield.hits && shield.readyAt==130);
    Check(s::Shield::Heal(0)==0 && s::Shield::Heal(4)==800 && s::Shield::Heal(100)==2000);
    s::Control control;
    float x=300,y=400,gravity=.8f;
    control.Slow(10,2,50,gravity,2);
    control.Impulse(10,-30,-40,200,.3f);
    control.Move(10,x,y,gravity);
    Check(x==-120 && y==-160 && gravity==2);
    control.Move(10.4f,x,y,gravity);
    Check(x==-30 && y==-40);
    control.Slow(11,2,50,gravity,2);
    control.Move(13,x,y,gravity);
    Check(!control.Active() && gravity==.8f);
    control.Slow(40,2.5f,100,gravity,1);
    control.Clear(gravity);
    Check(!control.Active() && gravity==.8f);
    control.Slow(44,2,50,gravity,2);
    gravity=.5f;
    control.Clear(gravity);
    Check(gravity==.5f);
}
}
int main()
{
    Inputs(); Cadence(); WireRoundTrip(); EventCoordinates(); Effects();
    std::cout << "PASS soulreaperex " << checks << " checks\n";
}
