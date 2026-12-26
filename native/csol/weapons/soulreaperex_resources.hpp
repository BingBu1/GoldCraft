// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>

namespace csol::soul
{
inline constexpr char Message[] = "CSOSoul";
inline constexpr char View[] = "models/v_soulreaperex.mdl";
inline constexpr char Player[] = "models/p_soulreaperex.mdl";
inline constexpr char World[] = "models/w_soulreaperex.mdl";
inline constexpr char List[] = "sprites/csol/weapon_soulreaperex_v1.txt";
inline constexpr char Atlas[] = "sprites/csol/640hud260.spr";
inline constexpr char AmmoAtlas[] = "sprites/csol/640hud224.spr";
inline constexpr char Card[] = "resource/csol/hud/soul1/weapon.tga";
inline constexpr char Selected[] = "resource/csol/hud/soul1/weapon_s.tga";
inline constexpr char Ammo[] = "resource/csol/hud/soul1/ammo.tga";
inline constexpr char Energy[] = "resource/csol/hud/soul1/ammo2.tga";
inline constexpr const char* Gauges[]{
    "sprites/soulreaperex_gauge_bg.tga", "sprites/soulreaperex_gauge_01.tga",
    "sprites/soulreaperex_gauge_02.tga", "sprites/soulreaperex_gauge_03.tga"
};
struct Overlay { const char* path; int frames; };
inline constexpr Overlay Overlays[]{
    {"sprites/csol/soul_bmode_v1.spr", 15},
    {"sprites/csol/soul_avoid_a_v1.spr", 12},
    {"sprites/csol/soul_avoid_b_v1.spr", 12},
    {"sprites/csol/soul_loop_v1.spr", 20}
};
enum Visual { Fan, Ring, Pillar, PillarSecond, Guard, Sphere, SphereB, Charging, Laser, Orb, Impact };
inline constexpr const char* Visuals[]{
    "models/ef_soulreaperex_Amode.mdl", "models/ef_soulreaperex_Cmode.mdl",
    "models/ef_soulreaperex_shoot_c.mdl", "models/ef_soulreaperex_shoot_c02.mdl",
    "models/ef_soulreaperex_skill.mdl", "sprites/ef_soulreaperex_sphere.spr",
    "sprites/ef_soulreaperex_sphere02.spr", "sprites/ef_soulreaperex_charging.spr",
    "sprites/ef_soulreaperex_laser.spr", "sprites/ef_soulreaperex_bmode.spr",
    "sprites/ef_soulreaperex_exp.spr"
};
inline constexpr const char* Sounds[]{
    "weapons/soulreaper-1.wav", "weapons/soulreaper-2.wav", "weapons/soulreaperex-3.wav",
    "weapons/soulreaper-2_exp.wav", "weapons/soulreaper_bmod_start.wav",
    "weapons/soulreaperex_idle.wav", "weapons/soulreaperex_draw.wav", "weapons/soulreaperex_reload.wav"
};
inline constexpr const char* HudFiles[]{List, Atlas, AmmoAtlas, Card, Selected, Ammo, Energy};
// Host transport. Keep the original event classes distinct from the
// additional authoritative projectile and owner-only guard notifications.
enum class Event : unsigned char
{
    Idle, Fire, Launch, Strike, Activate, Draw, Holster, Charge, Bonus,
    Explode, Protect, ShieldReady, ShieldLost, State
};
inline constexpr int DrawShield = 1, DrawStrike = 2;
constexpr int AllowedFlags(Event event)
{
    return event == Event::Draw ? DrawShield | DrawStrike : 1;
}
inline constexpr int EventBytes = 16; // owner, event, jade, flags, two signed position triples
// A manual shot may end 8192 units beyond an otherwise valid map origin.
// Use explicit fixed point instead of wrapping the engine's 1/8 coordinates.
constexpr float PositionScale(Event event, bool endpoint)
{
    return endpoint && event == Event::Launch ? 2.f : 4.f;
}
constexpr short Position(float value, float scale)
{
    const float n = value * scale;
    return n >= 32767 ? 32767 : n <= -32768 ? -32768 : n == n ? static_cast<short>(n) : 0;
}
}
