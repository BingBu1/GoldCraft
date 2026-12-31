// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <cmath>
#include <numbers>

namespace csol::siren_wave
{
inline constexpr char Message[] = "SirenWave";
inline constexpr char Sprite[] = "sprites/laserbeam.spr";
inline constexpr int WeaponId = 1019;
inline constexpr int Samples = 32;
inline constexpr int Horns = 2;
// Three world positions, one yaw, then a travel limit per ray from each horn.
inline constexpr int MessageBytes = 40 + Horns * Samples;
// The rifle appends its aim pitch to the original world-wave payload.
inline constexpr int WeaponBytes = MessageBytes + 4;
inline constexpr float WeaponRange = 670.f, WeaponFanCos = .72f;
inline constexpr float Range = 900.f, FanCos = .35f, SourceHeight = 180.f;
using Point = std::array<float, 3>;
using Outline = std::array<Point, Samples>;

// Endpoints lie on the gameplay sphere; the left and right edges follow
// the horizontal damage cone. The lower arc sweeps toward the ground.
template<bool Rifle = false>
inline const Outline& LocalOutline()
{
    static const Outline points = []
    {
        Outline result{};
        constexpr float distance = Rifle ? WeaponRange : Range;
        const float halfFan = std::acos(Rifle ? WeaponFanCos : FanCos);
        for (int i = 0; i < Samples; ++i)
        {
            const float angle = float(i) * (2.f * std::numbers::pi_v<float> / Samples);
            const float yaw = halfFan * std::cos(angle);
            const float pitch = .31f * std::sin(angle) - .12f;
            const float planar = distance * std::cos(pitch);
            result[i] = {planar * std::cos(yaw), planar * std::sin(yaw), distance * std::sin(pitch)};
        }
        return result;
    }();
    return points;
}

inline Outline WorldOutline(const Point& center, float yawDegrees, const float* aimPitch = nullptr)
{
    const float radians = yawDegrees * (std::numbers::pi_v<float> / 180.f);
    const float c = std::cos(radians), s = std::sin(radians);
    Outline points = aimPitch ? LocalOutline<true>() : LocalOutline();
    if (aimPitch)
    {
        const float pitch = *aimPitch * (std::numbers::pi_v<float> / 180.f);
        const float cp = std::cos(pitch), sp = std::sin(pitch);
        for (auto& p : points)
            p = {cp*p[0] + sp*p[2], p[1], cp*p[2] - sp*p[0]};
    }
    for (auto& p : points)
        p = {center[0] + c*p[0] - s*p[1], center[1] + s*p[0] + c*p[1], center[2] + p[2]};
    return points;
}
}
