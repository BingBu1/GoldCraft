// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <optional>

namespace csol::siren_shock
{
inline constexpr char Message[] = "SirenShock";
inline constexpr char Ring[] = "siren_head/ear_ring.wav";
inline constexpr char RingFile[] = "sound/siren_head/ear_ring.wav";
inline constexpr float Duration = 4.f;

// GoldSrc WRITE_LONG is little endian. Send scaled duration and strength,
// the server's life identity, release time and the actual world-space source.
using Wire = std::array<std::uint32_t, 11>;
struct Hit
{
    std::uint64_t generation{}, life{};
    std::uint32_t seed{};
    float release{}, duration{}, strength{};
    std::array<float,3> source{};
    bool sound{};
    int emitter{};
};

inline Wire Encode(const Hit& hit)
{
    const auto strength = std::uint32_t(std::lround(std::clamp(hit.strength, 0.f, 1.f) * 255.f));
    const auto millis = std::uint32_t(std::lround(hit.duration * 1000.f));
    return {std::uint32_t(hit.generation), std::uint32_t(hit.generation >> 32),
        std::uint32_t(hit.life), std::uint32_t(hit.life >> 32), hit.seed,
        std::bit_cast<std::uint32_t>(hit.release), std::bit_cast<std::uint32_t>(hit.source[0]),
        std::bit_cast<std::uint32_t>(hit.source[1]), std::bit_cast<std::uint32_t>(hit.source[2]),
        millis | (strength << 16) | (std::uint32_t(hit.sound) << 24), std::uint32_t(hit.emitter)};
}

inline std::optional<Hit> Decode(const Wire& data)
{
    Hit hit{data[0] | (std::uint64_t(data[1]) << 32), data[2] | (std::uint64_t(data[3]) << 32),
        data[4], std::bit_cast<float>(data[5]), float(data[9] & 65535u) * .001f,
        float((data[9] >> 16) & 255u) / 255.f,
        {std::bit_cast<float>(data[6]), std::bit_cast<float>(data[7]), std::bit_cast<float>(data[8])},
        bool(data[9] & (1u << 24)), int(data[10])};
    if (!hit.emitter || data[10] > 65535 || !hit.generation || !hit.seed || !std::isfinite(hit.release) || hit.release < 0 ||
        hit.duration <= 0 || hit.duration > 5.01f || hit.strength <= 0 || (data[9] >> 25) ||
        !std::all_of(hit.source.begin(), hit.source.end(), [](float n)
            { return std::isfinite(n) && std::abs(n) <= 65536.f; })) return {};
    return hit;
}
}
