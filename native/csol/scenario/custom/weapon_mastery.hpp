// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../../weapons/weapon_slots.hpp"
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>

namespace csol::scenario::custom
{
struct MasteryModifiers
{
    float reloadTime{1.0f};
    float damage{1.0f};
    float shotInterval{1.0f};
};

inline constexpr char MasteryPolicyMessage[] = "CSOWpnMastery";
inline constexpr char MasteryPolicyKey[] = "csol_mastery";
inline constexpr int MasteryPolicySize = 12;
inline constexpr char MasteryReloadMessage[] = "CSOReloadRate";
inline constexpr char MasteryReloadKey[] = "csol_manim";
inline constexpr int MasteryReloadMessageSize = 7;

constexpr bool ValidMasteryTimeScale(float scale)
{
    return scale >= 0.001f && scale <= 1000.0f;
}

// Keep the authored time of contact. Only the remaining attack lock can be shortened.
constexpr float MasteryRecovery(float contactDelay, float recovery, float intervalScale)
{
    if (intervalScale == 1.0f) return recovery;
    const float remaining = (contactDelay + recovery) * intervalScale - contactDelay;
    return remaining > 0.0f ? remaining : 0.0f;
}

struct MasteryTiming
{
    float reloadFirst{1.0f};
    float reloadAdvanced{1.0f};
    float shotInterval{1.0f};

    float Reload(unsigned tier) const
    {
        if (tier == 0) return 1.0f;
        return tier == 1 ? reloadFirst : reloadAdvanced;
    }
    float Shot(unsigned tier) const { return tier == 3 ? shotInterval : 1.0f; }
};

// m_fReloadTime is carried by the CS weapon delta but unused by its
// predictor. Whole numbers survive the field's fixed-point encoding.
constexpr float MasteryTierField(unsigned tier) { return tier > 0 && tier <= 3 ? 256.0f + tier : 0.0f; }
constexpr unsigned DecodeMasteryTier(float field)
{
    if (field == MasteryTierField(1)) return 1;
    if (field == MasteryTierField(2)) return 2;
    return field == MasteryTierField(3) ? 3 : 0;
}

inline bool DecodeMasteryTiming(std::span<const std::byte> bytes, MasteryTiming& output)
{
    if (bytes.size() != MasteryPolicySize) return false;
    const auto decode = [&](int offset)
    {
        std::uint32_t bits = 0;
        for (int i = 0; i != 4; ++i)
            bits |= std::to_integer<std::uint32_t>(bytes[offset + i]) << (8 * i);
        return std::bit_cast<float>(bits);
    };
    const MasteryTiming value{decode(0), decode(4), decode(8)};
    if (!ValidMasteryTimeScale(value.reloadFirst) || !ValidMasteryTimeScale(value.reloadAdvanced) ||
        !ValidMasteryTimeScale(value.shotInterval)) return false;
    output = value;
    return true;
}

struct MasteryPlayer
{
    std::uint64_t registration{};
    int slot{};

    explicit operator bool() const { return registration && slot > 0 && slot <= 32; }
};

struct MasteryCredit
{
    std::uint64_t registration{};
    int playerSlot{};
    int weapon{};

    MasteryPlayer Owner() const { return {registration, playerSlot}; }
    explicit operator bool() const { return Owner() && ValidWeaponId(weapon); }
};

// Each registration owns one counter across weapons, lives and waves on this map.
class WeaponMastery
{
public:
    WeaponMastery(std::array<std::uint32_t, 3> thresholds,
        std::array<MasteryModifiers, 4> modifiers)
        : m_thresholds(thresholds), m_modifiers(modifiers) {}

    unsigned Tier(MasteryPlayer owner) const
    {
        return Tier(Kills(owner));
    }

    // Returns the newly reached tier, or zero when it did not change.
    unsigned RecordKill(MasteryCredit credit)
    {
        if (!credit) return 0;
        auto* kills = WritableKills(credit.Owner());
        if (!kills || *kills >= m_thresholds.back()) return 0;
        ++*kills;
        if (*kills == m_thresholds[0]) return 1;
        if (*kills == m_thresholds[1]) return 2;
        return *kills == m_thresholds[2] ? 3 : 0;
    }

    std::uint32_t Kills(MasteryPlayer owner) const
    {
        if (!owner) return 0;
        const auto& player = m_players[owner.slot];
        return player.registration == owner.registration ? player.kills : 0;
    }

    std::uint32_t NextThreshold(unsigned tier) const
    {
        return tier < m_thresholds.size() ? m_thresholds[tier] : 0;
    }

    unsigned AdvanceTier(MasteryPlayer owner)
    {
        auto* kills = WritableKills(owner);
        if (!kills) return 0;
        const unsigned tier = Tier(*kills);
        if (tier == m_thresholds.size()) return 0;
        *kills = m_thresholds[tier];
        return tier + 1;
    }

    MasteryModifiers Modifiers(unsigned tier) const { return m_modifiers[tier]; }
    MasteryTiming Timing() const
    {
        return {m_modifiers[1].reloadTime, m_modifiers[2].reloadTime, m_modifiers[3].shotInterval};
    }

private:
    std::uint32_t* WritableKills(MasteryPlayer owner)
    {
        if (!owner) return nullptr;
        auto& player = m_players[owner.slot];
        if (player.registration != owner.registration)
        {
            if (player.registration > owner.registration) return nullptr;
            player = {owner.registration, 0};
        }
        return &player.kills;
    }

    unsigned Tier(std::uint32_t kills) const
    {
        return (kills >= m_thresholds[0]) + (kills >= m_thresholds[1]) + (kills >= m_thresholds[2]);
    }

    struct Player
    {
        std::uint64_t registration{};
        std::uint32_t kills{};
    };
    std::array<Player, 33> m_players{};
    std::array<std::uint32_t, 3> m_thresholds;
    std::array<MasteryModifiers, 4> m_modifiers;
};
}
