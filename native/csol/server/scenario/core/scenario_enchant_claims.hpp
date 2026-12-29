// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace csol::scenario::enchant::pickup
{
// A reservation precedes any plugin, menu or storage callback. Saved players
// are keyed by the connection generation, never the spawn/life number.
class Claims
{
public:
    static constexpr std::uint32_t Bit(int slot)
    {
        return slot >= 1 && slot <= 32 ? (std::uint32_t{1} << (slot - 1)) : 0;
    }

    bool Claimed(int slot, std::uint64_t generation) const
    {
        return (claimedPlayerMask & Bit(slot)) && playerGeneration[slot] == generation;
    }

    bool Open(int slot, std::uint64_t generation) const
    {
        const auto bit = Bit(slot);
        return bit && generation && !(pending & bit) && !Claimed(slot, generation);
    }

    bool Begin(int slot, std::uint64_t generation)
    {
        if (!Open(slot, generation)) return false;
        const auto bit = Bit(slot);
        pending |= bit;
        claimedPlayerMask &= ~bit;
        playerGeneration[slot] = generation;
        return true;
    }

    void Finish(int slot, bool saved)
    {
        const auto bit = Bit(slot);
        if (!(pending & bit)) return;
        pending &= ~bit;
        if (saved) claimedPlayerMask |= bit;
    }

    std::uint32_t Pending() const { return pending; }
    bool AnyClaimed() const { return claimedPlayerMask != 0; }

private:
    std::array<std::uint64_t, 33> playerGeneration{};
    std::uint32_t claimedPlayerMask{}, pending{};
};

// Avoid dividing by a float cutoff, and preserve the unmodified table roll
// (including its original float precision) for players without Midas.
constexpr bool PassesRoll(int random, float probability, float multiplier)
{
    return static_cast<float>(random) < (probability * 100.0f) * multiplier;
}

constexpr int CoinAmount(int coins, float multiplier, int cap)
{
    // The source amount is an already validated positive 1..1000 table roll.
    // Invalid modifier data falls back to the original amount.
    if (multiplier >= 1.0f && multiplier <= 1.15f)
        coins = static_cast<int>(coins * multiplier + 0.5f);
    return std::min(coins, cap);
}

// Zero denotes a free slot. A strict minimum makes eviction independent of
// the remaining lifetime if the owner changes TTL during play.
template<std::size_t N>
constexpr std::size_t Oldest(const std::array<std::uint64_t, N>& serials)
{
    std::size_t oldest = N;
    for (std::size_t i = 0; i < N; ++i)
        if (serials[i] && (oldest == N || serials[i] < serials[oldest])) oldest = i;
    return oldest;
}
}
