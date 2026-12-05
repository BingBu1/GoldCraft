// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "arsenal.hpp"
#include "shotgun_spec.hpp"

namespace guest::cof::prediction
{
// Only the local presentation is predicted. The GameDLL still runs the original
// CoF weapon, owns ammunition, chooses hits and delivers remote effects.
inline constexpr char Message[] = "CofFireV1";
inline constexpr char Capability[] = "cof_pred";
inline constexpr int Marker = 73;
inline constexpr int BurstMarker = 74;
inline constexpr char BurstCapability[] = "cof_pr2";
// The high sequence bit distinguishes the new shot ordinal from a V1 command seed.
inline constexpr int OrdinalBit = 0x80;
inline constexpr unsigned NextShot(unsigned last) { return (last + 1u) & 1023u; }
enum Flags { Ready = 1, Aimed = 2, Alternate = 4, InfiniteAmmo = 8 };

constexpr float BurstInterval(int id, int flags)
{
    if (id == 899) return .027f;
    if (id == 902 && (flags & Alternate)) return .04f;
    return 0.f;
}

struct Shot
{
    int sequence{-1};
    int rounds{};
    float delay{};
};

constexpr bool HeldPrimary(int id)
{
    return id == 900 || id == 901 || id == 902 || id == 905 ||
        (id >= arsenal::Axe && id <= arsenal::Switchblade);
}

constexpr Shot Select(int id, int flags, int clip, bool secondary, unsigned variant)
{
    const bool aim = flags & Aimed;
    const bool alt = flags & Alternate;
    if (!(flags & Ready) || (secondary && id != 904)) return {};
    if (id < arsenal::Axe && clip <= 0) return {};
    const bool last = clip == 1 && !(flags & InfiniteAmmo);
    switch (id)
    {
    case 896: return {aim ? (last ? 38 : 34) : (last ? 3 : 2), 1, last ? 1.f : .1f};
    case 897: return {(aim ? 25 : 2) + last, 1, last ? 1.f : .2f};
    case 898: return {aim ? 18 : 3, 1, last ? 1.f : .65f};
    case 899: return {aim ? 10 : 4, 1, .55f};
    case 900: return {aim ? 13 : 4, 1, last ? 1.f : .07f};
    case 901: return {aim ? 10 : 4 + int(variant % 3), 1, last ? 1.f : .06f};
    case 902: return {aim ? 21 : alt ? 9 : 2, 1, alt ? .36f : .1f};
    case 903: return {last ? (aim ? 11 : 3) : (aim ? 13 : 4) + int(variant % 3), 1, .9f};
    case 904:
        if (secondary && clip < 2) return {};
        return {secondary ? (aim ? ShotgunAimedBurst : ShotgunHipBurst) : (aim ? 16 : 1),
            secondary ? 2 : 1, 1.f};
    case 905: return {aim ? 17 : 4, 1, last ? 1.f : .06f};
    case arsenal::Browning: return {2, 1, last ? 1.f : .25f};
    case arsenal::Rifle: return {3, 1, 1.66f};
    case arsenal::Axe: return {2, 0, 29.f / 30};
    case arsenal::Branch: return {3 + int(variant % 2), 0, 35.f / 38};
    case arsenal::Nightstick: return {3 + int(variant % 3), 0, 1.f};
    case arsenal::Pickaxe: return {1, 0, 2.66f};
    case arsenal::Switchblade: return {variant % 3 == 0 ? (alt ? 8 : 3) : (alt ? 18 : 16), 0, alt ? .9f : .5f};
    default: return {};
    }
}

// Some weapons choose between interchangeable firing sequences using the
// server RNG. Confirming another variant of the same shot must not rewind it.
constexpr int Family(int id, int sequence)
{
    if (id == 901 || id == 903)
    {
        if (sequence >= 4 && sequence <= 6) return 4;
        if (id == 903 && sequence >= 13 && sequence <= 15) return 13;
    }
    if (id == arsenal::Branch && (sequence == 3 || sequence == 4)) return 3;
    if (id == arsenal::Nightstick && sequence >= 3 && sequence <= 5) return 3;
    if (id == arsenal::Switchblade && sequence == 16) return 3;
    if (id == arsenal::Switchblade && sequence == 18) return 8;
    return sequence;
}

constexpr bool IsShotSequence(int id, int sequence)
{
    const auto group = Family(id, sequence);
    switch (id)
    {
    case 896: return group == 2 || group == 3 || group == 34 || group == 38;
    case 897: return group == 2 || group == 3 || group == 25 || group == 26;
    case 898: return group == 3 || group == 18;
    case 899: return group == 4 || group == 10;
    case 900: return group == 4 || group == 13;
    case 901: return group == 4 || group == 10;
    case 902: return group == 2 || group == 9 || group == 21;
    case 903: return group == 3 || group == 4 || group == 11 || group == 13;
    case 904: return group == 1 || group == 16 || group == ShotgunHipBurst || group == ShotgunAimedBurst;
    case 905: return group == 4 || group == 17;
    case arsenal::Browning: case arsenal::Axe: return group == 2;
    case arsenal::Rifle: case arsenal::Branch: case arsenal::Nightstick: return group == 3;
    case arsenal::Pickaxe: return group == 1;
    case arsenal::Switchblade: return group == 3 || group == 8;
    default: return false;
    }
}
}
