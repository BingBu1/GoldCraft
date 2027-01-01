// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>

namespace csol::scenario::enchant::ray
{
inline constexpr char Capability[] = "_gc_ray";
inline constexpr char DualCapability[] = "_gc_r26";
inline constexpr char Beam[] = "sprites/smoke.spr";
inline constexpr char Muzzle[] = "sprites/muzzleflash27.spr";
inline constexpr char Impact[] = "sprites/smoke_ia.spr";
inline constexpr float Life = .15f;
// GCEnchant discriminator following legacy Laser (7). Only negotiated
// clients receive this variant. A single 870 double discharge has 2 x 8.
inline constexpr std::byte Message{8};
inline constexpr unsigned Capacity = 16;

struct Pellet
{
    std::int16_t horizontal{}, vertical{};
    std::uint16_t fork{}; // first intersection, quarter units. Zero means no fork.
    constexpr bool operator==(const Pellet&) const = default;
};
struct Volley
{
    unsigned actor{}, count{};
    std::uint16_t spread{};
    std::array<Pellet, Capacity> pellets{};
    bool refresh{}; // Unreliable direction update, never allowed to start a stopped ray.
    constexpr bool operator==(const Volley&) const = default;
};
inline std::int16_t Offset(float amount) noexcept
{
    return static_cast<std::int16_t>(std::clamp(amount, -1.f, 1.f) * 32767.f);
}
inline std::uint16_t Depth(float distance) noexcept
{
    return static_cast<std::uint16_t>(std::clamp(distance * 4.f, 1.f, 65535.f));
}
struct Payload
{
    std::array<std::byte, 5 + Capacity * 6> bytes{};
    unsigned size{};
    std::span<const std::byte> Data() const noexcept { return {bytes.data(), size}; }
};
// Discrete hit effects never extend a held ray. One visual per unique
// first victim, independent of the number of pellets that touched it.
// Horizontal directions are shared with the authoritative collision tests.
inline constexpr std::byte ImpactMessage{9};
inline constexpr float Sin60 = .8660254037844386f;
inline constexpr std::array<std::array<float, 2>, 6> Hex{{
    {1,0}, {.5f,Sin60}, {-.5f,Sin60}, {-1,0}, {-.5f,-Sin60}, {.5f,-Sin60}
}};
struct ImpactFx
{
    unsigned actor{};
    bool blast{};
    std::array<std::int16_t, 3> point{}; // half units
    std::array<std::uint16_t, 6> lengths{}; // quarter units, clipped on the server
    constexpr bool operator==(const ImpactFx&) const = default;
};
inline Payload EncodeImpact(const ImpactFx& hit) noexcept
{
    Payload out;
    if (!hit.actor || hit.actor > 32) return out;
    out.bytes[out.size++] = ImpactMessage;
    out.bytes[out.size++] = std::byte(hit.actor | (hit.blast ? 128 : 0));
    const auto word = [&](std::uint16_t n) {
        out.bytes[out.size++] = std::byte(n & 255);
        out.bytes[out.size++] = std::byte(n >> 8);
    };
    for (auto v : hit.point) word(v);
    if (!hit.blast)
        for (auto length : hit.lengths)
        {
            if (length > 4096) return {};
            word(length);
        }
    return out;
}
inline bool DecodeImpact(std::span<const std::byte> bytes, ImpactFx& hit) noexcept
{
    if (bytes.size() < 2 || bytes[0] != ImpactMessage) return false;
    ImpactFx next;
    const unsigned tag = std::to_integer<unsigned>(bytes[1]);
    next.actor = tag & 127;
    next.blast = (tag & 128) != 0;
    if (!next.actor || next.actor > 32 || bytes.size() != (next.blast ? 8u : 20u)) return false;
    unsigned off = 2;
    const auto word = [&]() {
        const auto value = std::to_integer<unsigned>(bytes[off]) |
            (std::to_integer<unsigned>(bytes[off + 1]) << 8);
        off += 2;
        return static_cast<std::uint16_t>(value);
    };
    for (auto& v : next.point) v = std::bit_cast<std::int16_t>(word());
    if (!next.blast)
        for (auto& length : next.lengths)
            if ((length = word()) > 4096) return false;
    hit = next;
    return true;
}

inline Payload Encode(const Volley& volley) noexcept
{
    Payload out;
    if (!volley.actor || volley.actor > 32 || volley.count > Capacity ||
        (!volley.count && (volley.spread || volley.refresh))) return out;
    out.bytes[out.size++] = Message;
    out.bytes[out.size++] = std::byte(volley.actor | (volley.refresh ? 128 : 0));
    out.bytes[out.size++] = std::byte(volley.count | (volley.spread ? 128 : 0));
    auto word = [&](std::uint16_t value) {
        out.bytes[out.size++] = std::byte(value & 255);
        out.bytes[out.size++] = std::byte(value >> 8);
    };
    if (volley.spread) word(volley.spread);
    for (unsigned i = 0; i < volley.count; ++i)
    {
        const auto& pellet = volley.pellets[i];
        if (volley.count > 1) { word(pellet.horizontal); word(pellet.vertical); }
        if (volley.spread) word(pellet.fork);
    }
    return out;
}
inline bool Decode(std::span<const std::byte> bytes, Volley& result) noexcept
{
    if (bytes.size() < 3 || bytes.front() != Message) return false;
    const auto get = [&](unsigned n) { return std::to_integer<unsigned>(bytes[n]); };
    Volley next;
    next.actor = get(1) & 127;
    next.refresh = (get(1) & 128) != 0;
    next.count = get(2) & 127;
    const bool prism = (get(2) & 128) != 0;
    if (!next.actor || next.actor > 32 || next.count > Capacity || ((prism || next.refresh) && !next.count) ||
        bytes.size() != 3 + (next.count > 1 ? 4 * next.count : 0) +
            (prism ? 2 + 2 * next.count : 0)) return false;
    unsigned at = 3;
    auto word = [&] {
        const auto value = static_cast<std::uint16_t>(get(at) | (get(at + 1) << 8));
        at += 2;
        return value;
    };
    if (prism && !(next.spread = word())) return false;
    for (unsigned i = 0; i < next.count; ++i)
    {
        auto& pellet = next.pellets[i];
        if (next.count > 1)
        {
            pellet.horizontal = std::bit_cast<std::int16_t>(word());
            pellet.vertical = std::bit_cast<std::int16_t>(word());
        }
        if (prism) pellet.fork = word();
    }
    result = next;
    return true;
}
}
