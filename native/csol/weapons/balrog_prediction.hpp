// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <bit>
#include <cmath>
#include <cstdint>
#include <optional>

namespace csol::balrog
{
struct PlayerConditions { bool deadline{}, forceStand{}; };
// Installed delta.lst: iuser1 is signed16 with factor128, not a raw int32.
// iuser2/3/4 are absent. Keep the validity marker within the verified range.
inline constexpr int ConditionsTag = 0x60;
constexpr int PackConditions(PlayerConditions value) noexcept
{ return ConditionsTag | (value.deadline ? 1 : 0) | (value.forceStand ? 2 : 0); }
constexpr std::optional<PlayerConditions> UnpackConditions(int value) noexcept
{
    if ((value & ~3) != ConditionsTag) return {};
    return PlayerConditions{(value & 1) != 0, (value & 2) != 0};
}

// Each count half is an exact negative eighth. fuser2/3 have factor128;
// their negative sign also bypasses ReHLDS local-game-time conversion.
struct CountWire { float low{}, high{}; };
inline CountWire PackCount(std::int32_t value) noexcept
{
    const auto bits = std::bit_cast<std::uint32_t>(value);
    return {-(float(bits & 0xffffu) + 1.f) * .125f,
        -(float(bits >> 16) + 1.f) * .125f};
}
inline std::optional<std::int32_t> UnpackCount(CountWire wire) noexcept
{
    const auto half = [](float encoded) -> std::optional<std::uint32_t> {
        if (!std::isfinite(encoded) || encoded > -.125f || encoded < -8192.f) return {};
        const float value = -encoded * 8.f - 1.f;
        if (value != std::trunc(value)) return {};
        return static_cast<std::uint32_t>(value);
    };
    const auto low = half(wire.low), high = half(wire.high);
    if (!low || !high) return {};
    return std::bit_cast<std::int32_t>(*low | (*high << 16));
}

// The ordinary fuser1 accuracy has factor1000 and loses source bits. These
// two otherwise unused non-time fields carry its IEEE halves. A 1/64 step
// remains distinguishable after factor1000 truncation (error < .064 half).
struct AccuracyWire { float low{}, high{}; };
inline AccuracyWire PackAccuracy(float value) noexcept
{
    const auto bits = std::bit_cast<std::uint32_t>(value);
    return {float(bits & 0xffffu) * .015625f, float(bits >> 16) * .015625f};
}
inline std::optional<float> UnpackAccuracy(AccuracyWire wire) noexcept
{
    const auto half = [](float encoded) -> std::optional<std::uint32_t> {
        if (!std::isfinite(encoded) || encoded < 0 || encoded > 1023.985f) return {};
        return static_cast<std::uint32_t>(encoded * 64.f + .5f);
    };
    const auto low = half(wire.low), high = half(wire.high);
    if (!low || !high || *low > 0xffffu || *high > 0xffffu) return {};
    const float value = std::bit_cast<float>(*low | (*high << 16));
    return std::isfinite(value) ? std::optional{value} : std::nullopt;
}
}
