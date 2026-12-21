// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>

namespace csol::machineguns
{
enum class Family { Mg3, M134 };
struct Variant
{
    int id;
    Family family;
    const char* classname;
    const char* viewModel;
    const char* playerModel;
    const char* worldModel;
    const char* hudFile;
    const char* hudAtlas;
    const char* selectedAtlas;
    std::array<int,3> damage; // Normal, Zombie, Scenario
    float reloadSpeed;
};

// Original HW identities and MP property families. The two Christmas
// classnames omit the underscore used by their three model paths.
inline constexpr Variant Variants[]{
    {45,Family::Mg3,"weapon_mg3","models/v_mg3.mdl","models/p_mg3.mdl","models/w_mg3.mdl",
        "sprites/csol/weapon_mg3_v2.txt","sprites/csol/640hud28.spr","sprites/csol/640hud28.spr",{34,34,81},220},
    {77,Family::Mg3,"weapon_mg3xmas","models/v_mg3_xmas.mdl","models/p_mg3_xmas.mdl","models/w_mg3_xmas.mdl",
        "sprites/csol/weapon_mg3xmas_v2.txt","sprites/csol/640hud43.spr","sprites/csol/640hud43.spr",{34,80,96},220},
    {59,Family::M134,"weapon_m134","models/v_m134.mdl","models/p_m134.mdl","models/w_m134.mdl",
        "sprites/csol/weapon_m134_v2.txt","sprites/csol/640hud34.spr","sprites/csol/640hud35.spr",{38,38,38},80},
    {76,Family::M134,"weapon_m134xmas","models/v_m134_xmas.mdl","models/p_m134_xmas.mdl","models/w_m134_xmas.mdl",
        "sprites/csol/weapon_m134xmas_v2.txt","sprites/csol/640hud43.spr","sprites/csol/640hud43.spr",{38,72,72},38}
};

constexpr const Variant* Find(int id)
{
    for (const auto& v : Variants)
        if (v.id == id) return &v;
    return nullptr;
}

constexpr bool Rotary(const Variant& v) { return v.family == Family::M134; }
constexpr bool Christmas(const Variant& v) { return v.id == 76 || v.id == 77; }
constexpr const Variant& FromEvent(bool rotary, bool christmas)
{
    return Variants[2 * rotary + christmas];
}
inline constexpr const char AmmoAtlas[] = "sprites/csol/640hud7_v2.spr";
inline constexpr const char CrosshairAtlas[] = "sprites/csol/crosshairs.spr";
inline constexpr const char AmmoName[] = "762NatoBox";
inline constexpr int Clip = 200, Reserve = 200, AmmoCost = 60, AmmoBuyAmount = 30;
inline constexpr float ShotDistance = 8192.f, PenetrationDistance = 4000.f;
inline constexpr int ShotPenetrations = 2, PenetrationPower = 35;
inline constexpr const char Mg3Event[] = "events/mg3.sc";
inline constexpr const char M134Event[] = "events/m134.sc";
inline constexpr const char M134StopEvent[] = "events/m134fa.sc";
inline constexpr const char Mg3Fire[] = "weapons/mg3-1.wav";
inline constexpr const char M134Fire[] = "weapons/m134-1.wav";
inline constexpr const char SpinSoundMessage[] = "CSOLMGSpin";
inline constexpr int SpinSoundBytes = 3;
inline constexpr float SpinAudibleDistance = 512.f;
constexpr int SpinVolume(float distance)
{
    return static_cast<int>((1.0 - distance * (1.f / SpinAudibleDistance)) * 255.0);
}
inline constexpr const char SpinUpSound[] = "weapons/m134_spinup.wav";
inline constexpr const char SpinDownSound[] = "weapons/m134_spindown.wav";
inline constexpr const char Mg3Shell[] = "models/shell762.mdl";
inline constexpr const char M134Shell[] = "models/shell762_m134.mdl";
inline constexpr const char M134SecondShell[] = "models/shell762_m134_01.mdl";

inline constexpr const char* Mg3ReloadSounds[]{
    "weapons/mg3_open.wav", "weapons/mg3_clipout.wav", "weapons/mg3_clipin.wav",
    "weapons/mg3_close.wav", "weapons/mg3_cliplock.wav"
};
inline constexpr const char* M134ReloadSounds[]{
    "weapons/m134_pinpull.wav", "weapons/m134_clipoff.wav", "weapons/m134_clipon.wav"
};

constexpr float CycleTime(const Variant& v) { return Rotary(v) ? .06f : .09f; }
constexpr float ReloadTime(const Variant& v) { return Rotary(v) ? 5.f : 4.7f; }
constexpr float RangeModifier(const Variant& v) { return Rotary(v) ? .94f : .98f; }
constexpr float InitialAccuracy(const Variant& v) { return Rotary(v) ? 0.f : .2f; }
constexpr float DeployTime(const Variant& v) { return Rotary(v) ? 1.f : .75f; }
constexpr float DeployIdle(const Variant& v) { return Rotary(v) ? 1.f : 1.5f; }
constexpr int DrawAnimation(const Variant& v) { return Rotary(v) ? 1 : 4; }
constexpr int ReloadAnimation(const Variant& v) { return Rotary(v) ? 2 : 3; }
constexpr float MaxSpeed(const Variant& v, int sequence)
{
    if (!Rotary(v)) return 220.f;
    if (sequence == 2) return v.reloadSpeed;
    return (sequence == 3 || sequence == 4 || sequence == 6) ? 60.f : 160.f;
}
}
