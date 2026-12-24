// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cmath>
#include <algorithm>

namespace csol::scenario::supply
{
inline constexpr std::size_t Limit = 7;
inline constexpr char BoxModel[] = "models/supplybox.mdl";
inline constexpr char Message[] = "CsoRoadSupply";
// The original MPToCL cue is separate from the persistent marker snapshot.
inline constexpr unsigned char SoundOpcode = 15, SpawnCue = 0;
inline constexpr char SoundFile[] = "sound/zombi/zombi_box.wav";
inline constexpr const char* SpawnSound = SoundFile + sizeof("sound/") - 1;
inline constexpr char SoundDigest[] = "e01460d170d78590dc072898210aec98c0db718240b98be8b78adfaede0bf906";
// Independent of entity PVS. Reliable full snapshots replace, never append.
// Coordinates are signed eighths of a unit in a 32-bit field (large maps).
using Point = std::array<float, 3>;
struct Snapshot
{
    std::array<Point, Limit> boxes{};
    std::size_t count{};

    bool Read(const void* data, int size)
    {
        if (!data || size < 1) return false;
        const auto* bytes = static_cast<const unsigned char*>(data);
        if (bytes[0] > Limit || size != 1 + 12 * bytes[0]) return false;
        Snapshot result;
        result.count = *bytes++;
        for (std::size_t i = 0; i < result.count; ++i)
            for (auto& coordinate : result.boxes[i])
            {
                std::uint32_t encoded{};
                for (int shift = 0; shift < 32; shift += 8)
                    encoded |= std::uint32_t(*bytes++) << shift;
                const auto integer = static_cast<std::int32_t>(encoded);
                if (integer < -524288 || integer > 524288) return false;
                coordinate = float(integer) * .125f;
            }
        *this = result;
        return true;
    }
};


// Up to six existing markers can obstruct a candidate. The closest free
// point is either the projection itself or on an edge of a reserved label.
struct MarkerLayout
{
    using Pixel = std::array<int, 2>;
    std::array<Pixel, Limit> occupied{};
    std::size_t used{};

    Pixel Place(Pixel projected, int width, int height, int scale, int inset)
    {
        const int dx = std::max(44, 34 * scale), dy = 26 * scale + 16;
        const auto fits = [&](int x, int y) {
            for (std::size_t i = 0; i < used; ++i)
                if (std::abs(occupied[i][0] - x) < dx && std::abs(occupied[i][1] - y) < dy) return false;
            return true;
        };
        const int x = std::clamp(projected[0], inset, width - inset);
        const int y = std::clamp(projected[1], inset, height - inset);
        Pixel result{x, y};
        if (used == Limit) return result;
        if (!fits(x, y))
        {
            std::array<int, 1 + 2 * Limit> xs{x}, ys{y};
            for (std::size_t i = 0; i < used; ++i)
            {
                xs[1+2*i] = occupied[i][0] - dx;
                xs[2+2*i] = occupied[i][0] + dx;
                ys[1+2*i] = occupied[i][1] - dy;
                ys[2+2*i] = occupied[i][1] + dy;
            }
            long long best = -1;
            for (std::size_t i = 0; i <= 2 * used; ++i)
                for (std::size_t j = 0; j <= 2 * used; ++j)
                {
                    const int u = xs[i], v = ys[j];
                    if (u < inset || u > width-inset || v < inset || v > height-inset || !fits(u,v)) continue;
                    const auto distance = 1LL*(u-x)*(u-x) + 1LL*(v-y)*(v-y);
                    if (best < 0 || distance < best) { result = {u,v}; best = distance; }
                }
        }
        occupied[used++] = result;
        return result;
    }
};

// Validate a walk, not just the destination. The host supplies real GoldSrc
// standing hull sweeps, player-clip collision, and downward ground traces.
// Reject ledges, unsafe steps and any endpoint without support for the MDL.
template<class World>
bool Road(World& world, Point start, float dx, float dy, Point& floor)
{
    const float length = std::sqrt(dx * dx + dy * dy);
    if (!(length >= 96 && length <= 512) ||
        !std::all_of(start.begin(), start.end(), [](float v) { return std::isfinite(v); })) return false;
    const int steps = static_cast<int>(std::ceil(length / 8.0f));
    constexpr float head = 36.0f, step = 18.0f, lift = .125f;
    Point feet = start;
    feet[2] += 2 - head;
    if (!world.Support(feet, 5) || !(std::abs(feet[2] + head - start[2]) <= 2)) return false;
    start[2] = feet[2] + head + lift;
    if (!world.Clear(start, start)) return false;
    auto previous = start;
    auto levelStart = feet;
    for (int n = 1; n <= steps; ++n)
    {
        const float t = float(n) / steps;
        Point next{start[0] + dx * t, start[1] + dy * t, previous[2]};
        Point ground = next;
        ground[2] = previous[2] - head + step + 1;
        if (!world.Support(ground, step * 2 + 2)) return false;
        next[2] = ground[2] + head + lift;
        if (!(std::abs(next[2] - previous[2]) <= step)) return false;
        Point raised = previous, across = next;
        raised[2] = across[2] = std::max(previous[2], next[2]);
        if ((raised[2] > previous[2] && !world.Clear(previous, raised)) ||
            !world.Clear(raised, across) ||
            (next[2] < across[2] && !world.Clear(across, next))) return false;
        // Ground samples alone can straddle a narrow void. For each flat
        // run require an uninterrupted solid trace just below the surface.
        // At a step, check the span at the lower elevation as well.
        if (ground[2] != feet[2])
        {
            if ((levelStart != feet && !world.SolidBelow(levelStart, feet)) ||
                !world.SolidBelow(feet, ground)) return false;
            levelStart = ground;
        }
        previous = next;
        feet = ground;
    }
    if (levelStart != feet && !world.SolidBelow(levelStart, feet)) return false;
    floor = feet;
    // The trigger extends past the standing hull in Y. Sweep its full
    // footprint as well, including a final stationary occupancy check.
    Point rear = previous, front = previous;
    rear[1] -= 7;
    front[1] += 1;
    if (!world.Clear(previous, previous) || !world.Clear(rear, front)) return false;
    for (float x : {-13.f, 13.f})
        for (float y : {-23.f, 17.f})
        {
            Point corner{floor[0] + x, floor[1] + y, floor[2] + 16};
            if (!world.Support(corner, 18) || !(std::abs(corner[2] - floor[2]) <= 1) ||
                !world.SolidBelow(floor, corner)) return false;
        }
    return world.Visible(floor);
}
// User-custom timing: wide jitter, resampled after each opportunity.
inline constexpr int MinInterval = 45, MaxInterval = 80;

// Keep the hero at 5% of weapon awards regardless of the number of
// eligible ordinary guns. Each ordinary gun contributes 20 tickets:
// one for the hero and 19 for itself. Without both tiers, draw uniformly.
struct WeaponDraw
{
    int count, hero = -1;
    static constexpr int TicketsPerGun = 20;

    constexpr WeaponDraw(const int* ids, int size, int heroId) : count(size)
    {
        if (size > 1)
            for (int i = 0; i < size; ++i)
                if (ids[i] == heroId) { hero = i; break; }
    }
    constexpr int Tickets() const { return hero < 0 ? count : (count - 1) * TicketsPerGun; }
    constexpr int Index(int ticket) const
    {
        if (ticket < 0 || ticket >= Tickets()) return -1;
        if (hero < 0) return ticket;
        if (ticket % TicketsPerGun == 0) return hero;
        const int ordinary = ticket / TicketsPerGun;
        return ordinary + (ordinary >= hero);
    }
};

enum class Reward : std::uint8_t { Ammo, HealthArmor, Weapon, Coins, None };

// A full inventory or an unavailable account must never absorb a category.
struct Choices
{
    std::array<Reward, 4> values{};
    int count{};
    constexpr void Offer(Reward reward, bool possible)
    {
        if (possible && count < 4) values[count++] = reward;
    }
    constexpr Reward Pick(int roll) const
    {
        return roll >= 1 && roll <= count ? values[roll - 1] : Reward::None;
    }
};

// Elapsed opportunities never accumulate while full, frozen or paused.
// A blocked road does not cost the team its first box. Rate-limit a new
// geometry search, without consuming another random interval.
struct Clock
{
    std::uint64_t round{};
    float next{};
    bool active{};

    constexpr bool Begin(std::uint64_t generation, bool combat)
    {
        if (active && combat && round == generation) return false;
        const bool retire = active;
        *this = {generation, 0, combat};
        return retire;
    }
    constexpr bool Due(float now) const { return active && now >= next; }
    constexpr void Blocked(float now) { next = now + 1.0f; }
    constexpr void Schedule(float now, int interval)
    {
        if (interval < MinInterval || interval > MaxInterval) interval = MinInterval;
        next = now + static_cast<float>(interval);
    }
};
}
