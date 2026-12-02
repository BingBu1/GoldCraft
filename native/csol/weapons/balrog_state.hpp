// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "balrog_family.hpp"
#include <algorithm>
#include <bit>
#include <cstdint>

namespace csol::balrog
{
// Exact original primary branch inputs. The two source-player fields remain
// explicit, independently of the host's ground flags or camera FOV.
struct FirearmPrimaryInput
{
    float accuracy{}, fov{90.f}, speed{};
    bool field2eb0GreaterThanGlobal{}, byte192dNonzero{}, grounded{}, ducking{};
};
struct FirearmPrimaryParameters { float spread{}, interval{}; };

// Original x86 INC/IMUL wrap, followed by signed CVTDQ2PS. Keep these
// operations defined in C++ even after very long uninterrupted firing.
constexpr std::int32_t NextShot(std::int32_t shots) noexcept
{
    return std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(shots) + 1u);
}

template<unsigned Power> inline float ShotAccuracy(std::int32_t shots,
    float divisor, float addition, float limit) noexcept
{
    static_assert(Power == 2 || Power == 3);
    auto value = static_cast<std::uint32_t>(shots);
    const auto factor = value;
    value *= factor;
    if constexpr (Power == 3) value *= factor;
    const float divided = static_cast<float>(std::bit_cast<std::int32_t>(value)) / divisor;
    return std::min(divided + addition, limit);
}

struct Balrog1State
{
    std::int32_t shots{};
    float lastFire{}, accuracy{Balrog1Base.accuracyMax};
    bool bcs{};

    // MP10FF024E..10FF0325; false is the original second-and-later
    // semiautomatic trigger return, before either accuracy or ammo changes.
    bool BeginTrigger(float now) noexcept
    {
        shots = NextShot(shots);
        if (shots > 1) return false;
        if (lastFire != 0.f)
        {
            const float elapsed = now - lastFire;
            const float difference = Balrog1Base.accuracyMods[1] - elapsed;
            const float recovery = Balrog1Base.accuracyMods[0] * difference;
            accuracy = std::clamp(accuracy - recovery, Balrog1Base.accuracyMin, Balrog1Base.accuracyMax);
        }
        lastFire = now;
        return true;
    }

    // MP10FED411..10FED477. Empty handling and model/animation callbacks
    // remain with the host. The returned clock applies to both attacks/idle.
    float ToggleBcs() noexcept
    {
        bcs = !bcs;
        return bcs ? 2.f : 1.3f;
    }
    // MP10FF06FE clears the BCS selection after a real shot, not an empty
    // attempt. Call only after the shot's effect/event/recoil callbacks.
    void ShotCompleted() noexcept { bcs = false; }
};

// MP10FF7D27..10FF7DBC selects scenario before the zombie predicate
// 10623020. This is the original SharedData service mode, not the host
// csol_game_mode cvar or map subtype.
constexpr DamageMode Balrog3DamageMode(int originalServiceMode) noexcept
{
    switch (originalServiceMode)
    {
    case 15: case 17: case 48: case 59: return DamageMode::Scenario;
    default: break;
    }
    constexpr std::uint64_t zombieModes = [] {
        std::uint64_t mask{};
        for (unsigned mode : {8u,9u,14u,58u,54u,11u,13u,20u,24u,29u,32u,
            35u,36u,41u,43u,44u,45u,46u,47u,51u,55u,60u,56u,30u,57u})
            mask |= std::uint64_t{1} << mode;
        return mask;
    }();
    return static_cast<unsigned>(originalServiceMode) < 64u &&
        ((zombieModes >> static_cast<unsigned>(originalServiceMode)) & 1u) != 0 ?
        DamageMode::Zombie : DamageMode::Normal;
}

// MP12278834 -> HW37AA8090 -> SharedData vC4 at37AA3EC0.
// MP GameRules v120 is a separate interface and is not this predicate.
constexpr bool Balrog3AllowsSameTeam(int originalServiceMode, bool sharedOverride) noexcept
{
    return originalServiceMode == 6 || originalServiceMode == 7 ||
        originalServiceMode == 42 || sharedOverride;
}

// MP10FF7EB5..10FF7EFB: the team check applies to every trace target.
// The rules callback must return AL==1, while target vBC accepts any
// nonzero EAX. The original fragment has no alive/health check.
constexpr bool Balrog3BcsTarget(bool sameTeam, std::uint8_t sameTeamRuleResult,
    int targetPlayerResult, int targetClass) noexcept
{
    return (!sameTeam || sameTeamRuleResult == 1) &&
        (targetPlayerResult != 0 || targetClass == 17);
}

struct Balrog3Trigger
{
    bool fire{}, bcs{};
    float accuracy{}, cycleTime{};
};

// MP10FF41D7..10FF4229 chooses one of the two original property getters.
// Keep the raw branch inputs explicit. Spawn copies settings+0x21D to
// player+0x192D and sends MPToCL28 when set; +0x2EB0 is an event-4
// deadline. Client026171F0 reads the corresponding +0xED1/+0x244C fields.
// Host synchronization is not integrated; do not substitute motion guesses.
// spread[0] is SpreadJump and spread[3] is
// SpreadStand from the constructor/getter evidence.
inline float Balrog3PrimarySpread(const BaseProperties& properties, bool bcs,
    float accuracy, bool field2eb0GreaterThanGlobal, bool byte192dNonzero,
    bool playerFlag200) noexcept
{
    const auto& spread = bcs ? properties.bcsSpread : properties.spread;
    const bool useStand = !field2eb0GreaterThanGlobal && (byte192dNonzero || playerFlag200);
    return (useStand ? spread[3] : spread[0]) * accuracy;
}

// MP10FF7EFB selects blue only for the original weapon ID 245 (+0xE4),
// not the catalog item ID 686 or the target entity's ID. The trace itself
// and its target/mode checks must be completed by the authoritative caller.
constexpr Balrog3BcsEmission Balrog3ImpactEmission(std::uint16_t originalWeaponId,
    const std::array<float, 3>& traceEnd) noexcept
{
    Balrog3BcsEmission emission;
    if (originalWeaponId == 245) emission.sprite = "sprites/balrog5stack_blue.spr";
    emission.origin = {traceEnd[0] + 0.f, traceEnd[1] + 0.f, traceEnd[2] + 24.f};
    return emission;
}

struct Balrog3State
{
    std::int32_t shots{};
    bool bcs{};

    // MP10FF783E..10FF7961 chooses this mode AFTER incrementing shots.
    // Empty normal attempts return before updating accuracy. A dry reserve
    // falls back to the clip, rather than disabling the weapon altogether.
    Balrog3Trigger BeginTrigger(int clip, int reserve) noexcept
    {
        // Primary10FF4175 chooses the interval from the previous mode. The
        // shot entering/leaving BCS must not use the newly selected interval.
        const float interval = bcs ? Balrog3Base.bcsCycleTime : Balrog3Base.cycleTime;
        shots = NextShot(shots);
        bcs = static_cast<float>(shots) > Balrog3Base.bcsLimit && reserve != 0 && clip != 0;
        if (!bcs && clip == 0)
        {
            shots = 0;
            return {};
        }
        return {true, bcs, ShotAccuracy<2>(shots, Balrog3Base.accuracyDiv,
            bcs ? Balrog3Base.bcsAccuracyAdd : Balrog3Base.accuracyAdd,
            bcs ? Balrog3Base.bcsAccuracyLimit : Balrog3Base.accuracyLimit), interval};
    }

    // MP10FF7DF2 / 10FF7FFC: the BCS shot consumes reserve ammo only.
    void Consume(int& clip, int& reserve) const noexcept
    {
        if (bcs) --reserve;
        else --clip;
    }

    // MP10FF4319/4325 clear consecutive shots on Idle; the BCS flag is
    // replaced on the next trigger, not unconditionally cleared here.
    void Idle() noexcept { shots = 0; }
};

struct Balrog5Stack
{
    // Host adaptation: callers provide an entity+serial token instead of a
    // raw pointer, so an edict reused during firing starts a fresh stack.
    std::uint64_t target{};
    std::uint16_t hits{}, level{};

    // Called only for the original qualifying direct trace target. Misses
    // do not change the latch. MP10FFD2D0..10FFD383 resets on target change;
    // the first hit installs the target without incrementing the counter.
    bool Hit(std::uint64_t token) noexcept
    {
        if (target != token)
        {
            target = token;
            hits = level = 0;
        }
        else if (static_cast<float>(level) < Balrog5Base.maxStackLevel)
        {
            hits = static_cast<std::uint16_t>(hits + 1u);
            if (static_cast<float>(hits) == Balrog5Base.stackInterval)
            {
                level = static_cast<std::uint16_t>(level + 1u);
                hits = 0;
            }
        }
        return static_cast<float>(level) == Balrog5Base.maxStackLevel;
    }
};

struct Balrog7Charge
{
    std::int32_t shots{}, threshold{};
    bool armed{};

    // MP11003686..11003708 runs AFTER this shot's ballistics. If true, the
    // caller draws a new original inclusive ExpMin..ExpMax random threshold.
    // Ballistics must read armed before calling this method.
    bool ShotCompleted() noexcept
    {
        shots = NextShot(shots);
        armed = shots == threshold;
        if (armed) shots = 0;
        return armed;
    }

    // MP10FFE5FD..10FFE63C / 10FFE6F7..10FFE74F: idle and deployment reset
    // the count and armed bit, and each obtains a new random threshold.
    void Reset(int nextThreshold) noexcept
    {
        shots = 0;
        threshold = nextThreshold;
        armed = false;
    }
};
}
