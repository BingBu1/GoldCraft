// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cmath>
#include <cstdint>

// mount_weapon / weapon_mountgun (zs_decoy). Evidence:
// analysis/csol-mountgun-20261114 and docs/2026-11-13_实现-致命陷阱接入补完-report.md.
// MP 39f962f3 (base 10000000), HW c7bddfda (record 37A7EB4F), client f4145136.
namespace csol::mountgun
{
// HW 37A77970(0x9A, "MOUNTGUN", "mountgun", "weapon_mountgun", v, p, w,
// ammo37, ammo0, 250, 25, 1, 3, ...); MP 10A921F0 builds ItemInfo from it.
inline constexpr int Id = 154, Clip = 250, Weight = 25, Slot = 0, Position = 3;
// HW ammo record 37 {cost 100, buy 50, max 250, "mountgun"}.
inline constexpr int Reserve = 250, AmmoBuyAmount = 50, AmmoCost = 100;
// HW record +56 (MP 10A924A0 GetMaxSpeed).
inline constexpr float MaxSpeed = 1.0f;
// MP 1114C8D0 / 1114B8E0 / 1114CAD0 / 1114CD60.
inline constexpr const char* Classname = "weapon_mountgun";
inline constexpr const char* MountClassname = "mount_weapon";
inline constexpr const char* AmmoName = "mountgun";
inline constexpr const char* Event = "events/mountgun.sc";
inline constexpr const char* ViewModel = "models/v_mountgun.mdl";
// 1114B8E0 picks 119458F8 when player+0x203D bit0 is set, else 11945910.
inline constexpr const char* PlayerModel = "models/p_mountgun.mdl";
inline constexpr const char* PlayerModelAlternate = "models/p_mountgun2.mdl";
inline constexpr const char* WorldModel = "models/mountgun.mdl";
inline constexpr const char* AnimationExtension = "mountgun";
inline constexpr const char* FireSound = "weapons/Mountgun_1.wav";
// Server precache 1114C8D0; the client event 025A6D90 ejects shell_svdex.
inline constexpr const char* ServerShellModel = "models/shell762.mdl";
inline constexpr const char* ClientShellModel = "models/shell_svdex.mdl";
inline constexpr const char* ClientFireSound = "weapons/mountgun_1.wav";
inline constexpr int BulletType = 32;

// TU tunables registered by 10446xxx static initialisers (registry 1218DA94).
// No original weapon JSON overrides them; SpreadAdd is zero-initialised.
inline constexpr float Accuracy = .2f, AccuracyAdd = .4f, AccuracyDiv = 180.f, AccuracyLimit = 1.f;
inline constexpr float CycleTime = .1f, Damage = 80.f, RangeMod = .96f;
inline constexpr float SpreadMul = .03f, SpreadAdd = 0.f;
inline constexpr std::array<float, 7> Kickback{.35f, .14f, .115f, .01f, 1.65f, 1.15f, 9.f};
inline constexpr float Distance = 8192.f;
inline constexpr int Penetration = 2;
// 1114C5A0: idle 1.6 (double 117FCA60), empty retry 0.2 (double 11796168).
inline constexpr float FireIdle = 1.6f, EmptyInterval = .2f, IdleTime = 20.f;
// 1153D530 extra arguments from 1114B8E0.
inline constexpr float DeployTime = .3f, DeployIdle = 1.5f;
// v_mountgun.mdl: idle, shoot1, shoot2, shoot_empty. 1114B8E0 passes draw 4.
enum Animation { Idle = 0, Shoot1 = 1, Shoot2 = 2, ShootEmpty = 3, Draw = 4 };

// 1114C910/1114CBF0 compare (dy*dy + dx*dx) as double with 118DB6A0.
inline constexpr double DismountDistanceSquared = 3.874992065429688;
// 1114C230: player is placed at mount + (0,0,36); others within 64 block it.
inline constexpr float SeatHeight = 36.f, OccupiedRadiusSquared = 4096.f;
// 1114CAD0 / 1114C9B0 SET_SIZE.
inline constexpr std::array<float, 3> Mins{-14.f, -14.f, -36.f}, Maxs{14.f, 14.f, 36.f};
// 1114C230 value==10000 branch: MOVETYPE_TOSS and this size.
inline constexpr std::array<float, 3> DropMins{-14.f, -14.f, 0.f}, DropMaxs{14.f, 14.f, 72.f};
inline constexpr float DropUseValue = 10000.f;
// 108F70D0 ObjectCaps.
inline constexpr int ObjectCaps = 38;
// MPToCL subtypes: 1114C230 {73, index, minYaw, maxYaw, minPitch, maxPitch, 1}
// and 1114B970 {74, index}; client 0281228C / 02812314.
inline constexpr std::uint8_t MountMessage = 73, DismountMessage = 74;

// 1114C5A0: shots^3 / 180 + 0.4, capped at 1.0 (integer cube, then float).
inline float AccuracyAfterShot(int shots)
{
    // Two 32-bit imul instructions: wrap like the original, without C++ UB.
    const auto value32 = static_cast<std::uint32_t>(shots);
    const int cube = static_cast<std::int32_t>(value32 * value32 * value32);
    const float value = static_cast<float>(cube) / AccuracyDiv + AccuracyAdd;
    return value > AccuracyLimit ? AccuracyLimit : value;
}
// 1114C910: SpreadMul * accuracy + SpreadAdd (float32, no contraction).
inline float Spread(float accuracy)
{
    const float scaled = SpreadMul * accuracy;
    return scaled + SpreadAdd;
}
inline bool Displaced(float dx, float dy)
{
    const float xy = dy * dy + dx * dx;
    return static_cast<double>(xy) >= DismountDistanceSquared;
}

// Client IN_MouseMove 02A10B3E..02A10C56: integer bounds in degrees. When
// min > max the allowed yaw wraps through 0 and a forbidden yaw snaps to
// the nearer bound (differences normalised into (-180,180]).
struct ViewLimits
{
    int minYaw{}, maxYaw{}, minPitch{}, maxPitch{};
};
inline void ClampView(const ViewLimits& limits, float& pitch, float& yaw)
{
    if (limits.minYaw > limits.maxYaw)
    {
        const float maximum = static_cast<float>(limits.maxYaw);
        const float minimum = static_cast<float>(limits.minYaw);
        if (yaw > maximum && minimum > yaw)
        {
            float toMax = maximum - yaw;
            if (toMax >= 180.f) toMax -= 360.f;
            if (-180.f >= toMax) toMax += 360.f;
            float toMin = minimum - yaw;
            if (toMin >= 180.f) toMin -= 360.f;
            if (-180.f >= toMin) toMin += 360.f;
            if (!(toMin > 0.f)) toMin = 0.f - toMin;
            toMax = std::fabs(toMax);
            yaw = toMin > toMax ? maximum : minimum;
        }
    }
    else
    {
        const float minimum = static_cast<float>(limits.minYaw);
        if (minimum > yaw) yaw = minimum;
        const float maximum = static_cast<float>(limits.maxYaw);
        if (yaw > maximum) yaw = maximum;
    }
    const float minimumPitch = static_cast<float>(limits.minPitch);
    if (minimumPitch > pitch) pitch = minimumPitch;
    const float maximumPitch = static_cast<float>(limits.maxPitch);
    if (pitch > maximumPitch) pitch = maximumPitch;
}
}
