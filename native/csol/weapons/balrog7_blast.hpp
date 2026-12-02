// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../scenario/bosses/light_zombie.hpp"
#include <bit>
#include <cstdint>

namespace csol::balrog7_blast
{
namespace light_zombie = scenario::light_zombie;
using Vec3 = light_zombie::Vec3;
inline constexpr std::uint32_t DamageBits = 0x01000000u;
inline constexpr float TraceDistance = 8192.f;

// MP11422732..1142276D. Final damage rules belong to the target callback;
// do not add team, health or visibility tests to this local qualification.
constexpr bool AcceptTarget(float takedamage, int waterlevel, int contents, bool isAttacker) noexcept
{
    return takedamage != 0.f && !isAttacker &&
        (contents == -3 ? waterlevel != 0 : waterlevel != 3);
}

inline float Damage(const Vec3& center, const Vec3& target, int damage, float radius)
{
    return light_zombie::RadiusDamage(center, target, static_cast<float>(damage), radius).damage;
}

// MP11003568..11003581: x87 product rounds on the dword store before
// CVTTSS2SI. Subtraction wraps as an x86 integer, including invalid inputs.
inline std::int32_t Scale(float radius)
{
    const float scaled = static_cast<float>(static_cast<double>(radius) *
        static_cast<double>(std::bit_cast<float>(0xbdcccccdu)));
    return std::bit_cast<std::int32_t>(2u -
        static_cast<std::uint32_t>(light_zombie::Truncate(scaled)));
}

// MP1142282F..1142283F uses MAXSS(0, before-after), then CVTTSS2SI.
inline std::int32_t ActualLoss(float before, float after)
{
    const float delta = before - after;
    return light_zombie::Truncate(0.f > delta ? 0.f : delta);
}
}
