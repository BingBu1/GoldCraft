// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "chainsaw_state.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>

namespace csol::chainsaw {
// HW c7bddfda record193 / ammo49; MP1140C954..1140CB0F consumes
// ammo+4 as cost, +8 as purchase count, +C as carry and +10 as name.
// Catalog518 is a separate item.csv identity, not a weapon/prediction ID.
inline constexpr int Id=193, ItemId=518, Clip=200, Reserve=200;
inline constexpr int AmmoCost=300, AmmoBuyAmount=50, Weight=25;
inline constexpr int BasePrice=5750, Category=8;
inline constexpr float MaxSpeed=260.f, DeployTime=1.115f, DeployIdle=1.45f;
inline constexpr float PrimaryRange=99.f, SwingRange=125.f, SwingAngle=160.f;
inline constexpr float ReloadTime=3.f;
inline constexpr const char* Classname="weapon_chainsaw";
inline constexpr const char* Ammo="chainsaw";
inline constexpr const char* ViewModel="models/v_chainsaw.mdl";
inline constexpr const char* PlayerModel="models/p_chainsaw.mdl";
inline constexpr const char* WorldModel="models/w_chainsaw.mdl";
inline constexpr const char* Event="events/chainsaw.sc";
inline constexpr const char* HudList="sprites/weapon_chainsaw.txt";
inline constexpr const char* HudAtlas="sprites/640hud84.spr";
inline constexpr const char* AmmoAtlas="sprites/640hud21.spr";
// Host transport for original owner cmd79 -> client0255F820. Reliable and
// independent of cl_lw, so unpredicted Holster/Idle also stop the two loops.
inline constexpr char StopMessage[]="CSOChainStop";
inline constexpr unsigned char StopVersion=1;
inline constexpr int PredictionTag=0x51;
// client02A2FC10(seed,0,1) consumes only seed's low byte. All 256 original
// instruction results were replayed before collapsing them to 32 read-only
// bytes. This avoids a second RNG state or a new runtime symbol dependency.
inline constexpr std::array<std::uint64_t,4> SwingBits{
    0xb49ef5b3f28446efULL,0xf97da2fc40df5ce9ULL,
    0x17e9c26b7573a6d6ULL,0x70fd2734faf3d6feULL};
constexpr int SwingBit(unsigned seed) noexcept
{return int((SwingBits[(seed&255u)>>6]>>(seed&63u))&1u);}
inline constexpr std::array<const char*,14> Sounds{
    "weapons/chainsaw_idle.wav", "weapons/chainsaw_draw.wav",
    "weapons/chainsaw_draw1.wav", "weapons/chainsaw_attack1_start.wav",
    "weapons/chainsaw_attack1_loop.wav", "weapons/chainsaw_attack1_end.wav",
    "weapons/chainsaw_reload.wav", "weapons/chainsaw_slash1.wav",
    "weapons/chainsaw_slash2.wav", "weapons/chainsaw_slash3.wav",
    "weapons/chainsaw_slash4.wav", "weapons/chainsaw_hit1.wav",
    "weapons/chainsaw_hit2.wav", "weapons/chainsaw_hit3.wav"};
inline constexpr std::array<float,3> PrimaryDamage{38.f,72.f,108.f};
inline constexpr std::array<float,3> SwingDamage{110.f,500.f,1500.f};
inline constexpr std::array<std::array<float,7>,4> Kicks{{
    {1.f,.4f,.2f,.15f,3.f,2.f,0.f},
    {.3f,.075f,.05f,.02f,2.5f,1.5f,0.f},
    {.175f,.04f,.03f,.01f,1.5f,1.f,0.f},
    {.2f,.05f,.035f,.015f,2.f,1.25f,0.f}}};
constexpr const auto& RecoilParameters(bool ground,bool moving,bool duck) noexcept
{ return Kicks[!ground?0:moving?1:duck?2:3]; }

// MP110268C0 / client02633930 is NOT the CS KickBack algorithm. Preserve
// the four/six CRT-rand calls, signed INC semantics and float store order.
template<class Random>
std::array<float,2> Recoil(std::array<float,2> punch,std::int32_t& shots,
    const std::array<float,7>& k,Random random)
{
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    float pitch=float(random()%10)*k[0];pitch*=.1f;
    float yaw=float(random()%10)*k[1];yaw*=.1f;
    if(shots==0)shots=1;
    else if(shots!=1) {
        const auto divisor=std::bit_cast<std::int32_t>(std::bit_cast<std::uint32_t>(shots)*2u);
        // Real fuel bounds the uninterrupted count to Clip. Preserve the
        // original signed remainder without overflowing a C++ addition.
        pitch+=float(random()%divisor)*k[2];
        yaw+=float(random()%divisor)*k[3];
    }
    if((random()&1)==0)punch[0]=std::min(punch[0]+pitch,k[4]);
    else punch[0]=std::max(punch[0]-pitch,-k[4]);
    if(random()%2==1)punch[1]=std::min(punch[1]+yaw,k[5]);
    else punch[1]=std::max(punch[1]-yaw,-k[5]);
    return punch;
}
inline std::array<float,3> Normalize(std::array<float,3> v) noexcept
{
    const float squared=(v[1]*v[1]+v[0]*v[0])+v[2]*v[2];
    const float length=float(std::sqrt(double(squared)));
    if(length==0)return {};
    const float inverse=1.f/length;
    return {v[0]*inverse,v[1]*inverse,v[2]*inverse};
}
constexpr bool ControlClass(int classification) noexcept
{ return classification==2 || classification==17 || classification==15; }
constexpr bool ScenarioControl(int classification,int skill,bool sameTeam) noexcept
{ return ControlClass(classification)&&!sameTeam&&(classification!=17||skill<1000); }
} // namespace csol::chainsaw
