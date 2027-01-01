// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../../scenario/custom/raid_panel.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace csol::raid
{
enum class Type : unsigned char
{
    Shot,
    Heat,
    Cold,
    Current,
    Acid,
    Blast,
    Blade,
    Count
};
inline constexpr Type Element(int id)
{
    switch (id)
    {
    case 1:
    case 15:
        return Type::Current;
    case 2:
        return Type::Cold;
    case 3:
    case 10:
        return Type::Acid;
    case 9:
    case 22:
    case 25:
        return Type::Heat;
    case 4:
    case 24:
        return Type::Blast;
    default:
        return Type::Shot;
    }
}
inline constexpr bool Reactive(Type t)
{
    return t >= Type::Heat && t <= Type::Acid;
}
struct Reaction
{
    Type previous{};
    float until{};
    bool Apply(Type incoming, float now)
    {
        if (!Reactive(incoming)) return false;
        const bool burst = now < until && previous != incoming;
        previous = incoming;
        until = burst ? 0.f : now + 3.f;
        return burst;
    }
};

struct Shell
{
    enum class Change
    {
        None,
        Adapt,
        Break
    };
    std::array<float, std::size_t(Type::Count)> damage{};
    Reaction reaction;
    Type adapted{};
    unsigned stage{};
    bool armored{};
    float vulnerableUntil{};

    // Enabling mid-fight must not resurrect an already crossed quarter
    // or leave a low-health target stuck behind an unreachable floor.
    void ResumeAt(float health, float maximum)
    {
        *this = {};
        while (stage < 3 && health <= Floor(maximum)) ++stage;
    }
    bool Down(float now) const { return now < vulnerableUntil; }
    // The next quarter is a real health boundary. Regeneration cannot earn
    // an old boundary twice, and a single large hit cannot consume two.
    float Floor(float maximum) const { return (3 - stage) * .25f * maximum; }
    Change Evolve()
    {
        adapted = Type(std::max_element(damage.begin(), damage.end()) - damage.begin());
        damage = {};
        reaction = {};
        armored = true;
        ++stage;
        return Change::Adapt;
    }
    Change Recover(float health, float maximum, float now)
    {
        if (armored || Down(now) || stage >= 3 || health > Floor(maximum)) return Change::None;
        return Evolve();
    }
    Change Apply(float &amount, float hp, float maximum, float now, Type type, bool direct, bool heavy)
    {
        Change event = Recover(hp, maximum, now);
        if (armored && direct && (heavy || reaction.Apply(type, now)))
        {
            armored = false;
            vulnerableUntil = now + 5.f;
            event = Change::Break;
        }
        const float multiplier = Down(now) ? 2.f : armored && adapted == type ? .25f : 1.f;
        // A counter always has something left to exploit. Unbroken plates
        // protect the lower half of their quarter, including the last one.
        const float floor = Floor(maximum) + (armored ? maximum * .125f : 0.f);
        amount = std::min(amount * multiplier, std::max(0.f, hp - floor));
        if (amount > 0) damage[std::size_t(type)] += amount;
        if (!armored && !Down(now) && stage < 3 && hp - amount <= floor) return Evolve();
        return event;
    }
};

struct Horns
{
    unsigned broken{};
    std::array<float, 2> focus{};
    bool Intact(int side) const { return !(broken & (1u << side)); }
    float Range(float full) const { return broken == 3 ? 0 : broken ? .5f * full : full; }
    float Armor() const { return broken == 3 ? 1.25f : broken ? .72f : .44f; }
    bool Window(float frame, int strike) const { return frame >= 26 && frame < strike && broken != 3; }
    bool Strike(int side, float amount, float maximum)
    {
        if (!Intact(side)) return false;
        focus[side] += amount;
        if (focus[side] < std::clamp(maximum * .025f, 220.f, 800.f)) return false;
        broken |= 1u << side;
        return true;
    }
};

struct RiftClock
{
    int left{};
    float first{}, second{}, altar{}, duration{};
    void Start(float now, float seconds, int count, float jitter)
    {
        left = count;
        const float horizon = std::clamp(seconds, 40.f, 180.f);
        first = now + horizon * (.14f + .10f * jitter);
        second = now + horizon * (.63f + .10f * jitter);
        duration = std::min(55.f, horizon * .38f);
        // A 120 s survival wave needs enough time to sign, survive and loot.
        altar = now + std::clamp(seconds - 75.f, .35f * horizon, .5f * horizon);
    }
    bool Due(float now) const { return left && now >= first; }
    void Spawned()
    {
        --left;
        first = second;
    }
};

inline constexpr float PurifierInterval = .75f;

struct CoreCharge
{
    float reserve{100};
    bool Update(float elapsed, bool guarded, bool threatened)
    {
        const float rate = guarded ? 5.f : threatened ? -9.f : -2.f;
        reserve = std::clamp(reserve + elapsed * rate, 0.f, 100.f);
        return reserve > 0;
    }
};
enum class Deal
{
    Blood,
    Link,
    Forge
};
struct Offer
{
    Deal selection{Deal::Blood};
    float heldSince{}, expiry{};
    bool holding{}, cycle{};
    void Press(float now)
    {
        cycle = now < expiry;
        if (!cycle) selection = Deal::Blood;
        holding = true;
        heldSince = now;
        expiry = now + 8.f;
    }
    bool Release(float now)
    {
        const bool advance = holding && cycle && now < expiry && now - heldSince < prompt::SignSeconds;
        holding = false;
        if (advance) selection = Deal((int(selection) + 1) % 3);
        return advance;
    }
    bool Confirm(float now)
    {
        if (!holding || now >= expiry || now - heldSince < prompt::SignSeconds) return false;
        holding = false;
        return true;
    }
};
inline constexpr float FieldRadius = 400.f, LinkLimit = 450.f;
inline constexpr int Price = 50;
inline float DropHeight(float progress, float height)
{
    const float t = std::clamp(progress, 0.f, 1.f);
    return (1 - t * t) * height;
}
inline bool Linked(float square)
{
    return square <= LinkLimit * LinkLimit;
}
}
