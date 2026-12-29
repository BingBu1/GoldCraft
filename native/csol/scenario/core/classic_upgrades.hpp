// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>

namespace csol::scenario::classic
{
// MP (2024) 1021FB30..1021FD50. The supported mode-15 stages have
// subtype 0, 1 or 4. The subtype-6 limit is not a selectable grade.
inline constexpr char HudBackground[] = "resource/csol/classic/v1/level.tga";
inline constexpr char RecoveryTexture[] = "resource/csol/classic/v1/directitem.tga";
inline constexpr char ModernRecoveryTexture[] = "resource/zombi/directitem.tga";
inline constexpr char RecoverySound[] = "sound/zombi/TD_Buff.wav";

// The short 27/4 event is an action. The host's 9-byte inventory
// snapshots also use 27/4 but may arrive on replay without a purchase.
constexpr bool RecoveryEvent(std::span<const std::uint8_t> bytes)
{
    return bytes.size() == 3 && bytes[0] == 27 && bytes[1] == 4 && bytes[2] < 2;
}

inline constexpr int Price = 3000;
inline constexpr int Limit = 41;
inline constexpr int Heal = 20;
enum class Stat : std::uint8_t { Health, Attack };

constexpr int MaxHealth(int level) { return 100 + (level - 1) * Heal; }
constexpr int AttackPercent(int level) { return 100 + (level - 1) * 10; }
constexpr double Attack(int level) { return 1.0 + (level - 1) * 0.1; }

struct Levels
{
    int health{1}, attack{1};
    constexpr bool Valid() const
    {
        return health >= 1 && health <= Limit && attack >= 1 && attack <= Limit;
    }
    constexpr int Get(Stat stat) const { return stat == Stat::Health ? health : attack; }
    constexpr bool Available(Stat stat, int cash) const
    {
        return Valid() && (stat == Stat::Health || stat == Stat::Attack) &&
            Get(stat) < Limit && cash >= Price;
    }
    // Called after a confirmed debit. Never heal a wound by more than 20.
    constexpr bool Upgrade(Stat stat, float& current, float& maximum)
    {
        if (!Available(stat, Price)) return false;
        if (stat == Stat::Health)
        {
            maximum = static_cast<float>(MaxHealth(++health));
            current = (std::min)(current + Heal, maximum);
        }
        else ++attack;
        return true;
    }
};

// MPToCL 27/1. Do not let a partial packet or another scenario's
// attributes switch the shop from the modern XP profile.
constexpr std::optional<Levels> Decode(std::span<const std::uint8_t> bytes)
{
    if (bytes.size() != 8 || bytes[0] != 27 || bytes[1] != 1) return {};
    const Levels levels{bytes[6] & 127, bytes[7] & 127};
    if (!levels.Valid() || (bytes[2] | bytes[3] << 8) != MaxHealth(levels.health) ||
        (bytes[4] | bytes[5] << 8) != AttackPercent(levels.attack)) return {};
    return levels;
}
}
