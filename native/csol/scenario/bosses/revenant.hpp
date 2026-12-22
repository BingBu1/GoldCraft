// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Numeric stages of CSO CRevenantImprov (MP 39f962f3..., factory 113E55D3 ->
// ctor 113D77C0, vtable 119BB544). Evidence:
// docs/2026-11-07_分析-致命陷阱亡灵BOSS原版取证-report.md and
// docs/2026-11-07_实现-亡灵BOSS行为类-report.md.

#include "oberon_combat.hpp"
#include "dione.hpp"

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <optional>

#pragma clang fp contract(off)

namespace csol::scenario::revenant
{
inline constexpr std::int32_t TypeId = 30600;
inline constexpr std::int16_t SkillKey = 1003;

// SK 1003 row types (zbs_sk_zs_decoy.cso).
enum Skill : std::int16_t
{
    Appear = 35, Swipe = 36, Slam = 37, Dash = 38, Fireball1 = 39, Fireball2 = 40,
    Hellfire = 41, Burning = 42, Overheat = 43,
};
// revenant_groggy Use 113DA970 writes host+1322 = 44 (stun interruption).
inline constexpr std::int16_t GroggyInterrupt = 44;

// Sequence indices written by the original (11383350 arguments).
inline constexpr int SequenceAppearWalk = 1;   // 113D9426 type 35 stage 1
inline constexpr int SequenceDashReady = 5;    // 113DC400 v140 gate
inline constexpr int SequenceDashLoop = 6;     // 113DC4D7
inline constexpr int SequenceDashEnd = 7;      // 113DA75x finish of type 38
inline constexpr int SequenceGroggy = 15;      // 113D9026 interrupt 44

// 1B0 113DB690: the only difference from the base row loop 113E9180.
constexpr bool RowAllowed(std::int16_t type, bool overheated)
{
    if (type == Hellfire) return overheated;
    if (type == Overheat) return !overheated;
    return true;
}

// v154 113D8810: base 113E7030 result, then cvtps2pd * 0.7 (117C2608) when
// +1320 is set and * 0.5 (117B5170) when +1366 is set, each back to float.
inline float ScaleHitDamage(float damage, bool burning, bool overheated)
{
    if (burning) damage = static_cast<float>(static_cast<double>(damage) * 0.7);
    if (overheated) damage = static_cast<float>(static_cast<double>(damage) * 0.5);
    return damage;
}

// v18C 113DC1A0: host-minus-player squared distance ((dy*dy + dx*dx) + dz*dz)
// strictly below 24799.94921875 (1181AA88 = 0x46C1BFE6).
inline constexpr float BurnAuraRadiusSquared = std::bit_cast<float>(std::uint32_t{0x46c1bfe6});
inline bool BurnAuraHit(const std::array<float, 3>& host, const std::array<float, 3>& player)
{
    const float dx = host[0] - player[0], dy = host[1] - player[1], dz = host[2] - player[2];
    return (dy * dy + dx * dx) + dz * dz < BurnAuraRadiusSquared;
}
inline constexpr float BurnAuraDamage = 3.0f; // 0x40400000, DMG_BURN

// Type 37 (113D96C9..113D9B13): by +1E38 stage, ring count, yaw step and
// radius of the TE_EXPLOSION ring, and whether the row+1C counter grows.
struct SlamRing { int count; float step, radius; bool countRow; };
constexpr SlamRing SlamStage(int stage)
{
    return stage == 2 ? SlamRing{6, 60.0f, 100.0f, false} :
        stage == 1 ? SlamRing{8, 45.0f, 150.0f, true} : SlamRing{12, 30.0f, 200.0f, true};
}
// One explosion: 11530060((0, float(i)*step, 0)) * radius + host origin.
inline std::array<float, 3> SlamExplosion(const std::array<float, 3>& origin, int index, const SlamRing& ring)
{
    const float yaw = static_cast<float>(index) * ring.step;
    const auto forward = oberon::Forward(yaw);
    const float x = forward[0] * ring.radius, y = forward[1] * ring.radius, z = 0.0f * ring.radius;
    return {x + origin[0], y + origin[1], z + origin[2]};
}

// v140 113DC40D..113DC4BE: 114BD500 normalized (target - host), default
// (1,0,0) without a target; XY times rushPower (row+44), Z cleared.
inline std::array<float, 3> DashDirection(const std::array<float, 3>& targetMinusHost, bool hasTarget,
    float rushPower)
{
    std::array<float, 3> v = hasTarget ? targetMinusHost : std::array<float, 3>{1.0f, 0.0f, 0.0f};
    float square = v[0] * v[0];
    square = square + v[1] * v[1];
    square = square + v[2] * v[2];
    const auto bits = std::bit_cast<std::int32_t>(square);
    const float estimate = std::bit_cast<float>(std::int32_t(0x5f3759d5 - (bits >> 1)));
    float scale = square * 0.5f;
    scale = scale * estimate;
    scale = scale * estimate;
    scale = (1.5f - scale) * estimate;
    return {(v[0] * scale) * rushPower, (v[1] * scale) * rushPower, 0.0f};
}
inline constexpr float DashLaunchScale = 2.5f; // 117BECF8

// v140 type 38 stop test (113DC5xx): previous-minus-current XY, (dy*dy + dx*dx)
// <= 15.49996826171875.
inline bool DashStalled(float previousX, float previousY, float x, float y)
{
    const float dy = previousY - y, dx = previousX - x;
    return dy * dy + dx * dx <= 15.49996826171875f;
}

// 113DBFE0: launch direction from fireball to target, (t - 0) - f with the
// target Z lowered by 28 (119BC2F0).
inline std::array<float, 3> FireballAim(const std::array<float, 3>& target, const std::array<float, 3>& fireball)
{
    return {(target[0] - 0.0f) - fireball[0], (target[1] - 0.0f) - fireball[1], (target[2] - 28.0f) - fireball[2]};
}
// 113DBD6C..113DBE2A: float square, double sqrt, back to float; an ordered
// zero length gives (0,0,1); otherwise component * (1/len); then * 1000.
inline std::array<float, 3> FireballVelocity(const std::array<float, 3>& d)
{
    float square = d[0] * d[0];
    square = square + d[1] * d[1];
    square = square + d[2] * d[2];
    const float length = static_cast<float>(std::sqrt(static_cast<double>(square)));
    float x = 0.0f, y = 0.0f, z = 1.0f;
    if (!(length == 0.0f))
    {
        const float inverse = 1.0f / length;
        x = d[0] * inverse; y = d[1] * inverse; z = d[2] * inverse;
    }
    return {x * 1000.0f, y * 1000.0f, z * 1000.0f};
}
inline constexpr float FireballLaunchRadius = 1.2000000476837158f; // 0x3F99999A -> +C70
// 113D7EAE..113D8096: (radius*39.37f) > (float)(int)|dz|, XY square strictly
// below 38749.918 (11809970), then the Dione 113BC01A knockback formula.
// The gate keeps dx/dy/square: 113D7E20 reads the player's velocity for the
// knockback only after TakeDamage and the poison call.
struct FireballOffset { float dx{}, dy{}, square{}; };
inline std::optional<FireballOffset> FireballRange(const std::array<float, 3>& fireball,
    const std::array<float, 3>& player, float radius)
{
    const float truncated = static_cast<float>(static_cast<int>(std::fabs(player[2] - fireball[2])));
    if (!(radius * 39.369998931884766f > truncated)) return std::nullopt;
    const float dy = player[1] - fireball[1];
    const float dx = player[0] - fireball[0];
    const float square = dy * dy + dx * dx;
    if (!(38749.91796875f > square)) return std::nullopt;
    return FireballOffset{dx, dy, square};
}
inline std::array<float, 3> FireballKnockback(const FireballOffset& offset, const std::array<float, 3>& velocity,
    float kickSide, float kickUp)
{
    return dione::PoisonKnockback(offset.dx, offset.dy, offset.square, velocity, kickSide, kickUp);
}
inline std::optional<std::array<float, 3>> FireballHit(const std::array<float, 3>& fireball,
    const std::array<float, 3>& player, const std::array<float, 3>& velocity, float radius,
    float kickSide, float kickUp)
{
    const auto offset = FireballRange(fireball, player, radius);
    if (!offset) return std::nullopt;
    return FireballKnockback(*offset, velocity, kickSide, kickUp);
}

// 113D87A0 fireball attach slots (attachment, id) per effect stage, in the
// order the two 11408E50 results receive them.
struct FireballPair { int attachment0Id, attachment1Id; };
inline constexpr FireballPair FireballPairLow{1, 0};  // type 39 stage 2, type 40 stage 2
inline constexpr FireballPair FireballPairHigh{4, 3}; // type 40 stage 5
inline constexpr float FireballLifetime = 5.0f;       // 113DB390 +C74 (11791DC0)
inline constexpr float FireballFollowRise = 25.0f;    // 113D85B0 z (117B2D30)
inline constexpr float FireballFadeStep = 7.5f;       // 113D85B0 (117F18C4) below 250
inline constexpr float BlazeLifetime = 3.0f;          // 113DB2B0 / 113D7D70 +C50

// spring_cooler Run 113DAB10 after its +B0 counter increment: one
// "sprites/smoke_ia.spr" world emitter per call. The map-id 119 branch scales
// the velocity (1.5 / 1.4) and uses longer lives; count 20 resets the counter
// and stops (nullopt). forward is the yaw-only 11530060 vector (z = 0).
struct CoolerSmoke
{
    int count{};
    float interval{}, life{}, size{}, gravity{}, growth{};
    std::array<float, 3> velocity{};
};
inline std::optional<CoolerSmoke> CoolerStep(std::int16_t n, const std::array<float, 2>& forward, bool map119)
{
    #pragma clang fp contract(off)
    if (n == 20) return std::nullopt;
    CoolerSmoke smoke;
    const float z = 0.0f; // 11530060 leaves the zeroed z
    if (n <= 10)
    {
        const float k = static_cast<float>(10 * (n + 10));
        smoke.velocity = {forward[0] * k + 0.0f, forward[1] * k + 0.0f, z * k + static_cast<float>(20 - n)};
        smoke.count = 25 - n;
        smoke.interval = static_cast<float>(static_cast<double>(n) * 0.01 + 0.05);
        smoke.size = static_cast<float>(2 * n + 40);
        smoke.life = map119 ? 8.5f : 7.0f;                                   // 0x41080000 / 0x40E00000
        smoke.gravity = map119 ? 0.05999999865889549f : 0.05000000074505806f; // 0x3D75C28F / 0x3D4CCCCD
        smoke.growth = map119 ? 2.5f : 2.0f;
        if (map119)
            for (auto& v : smoke.velocity) v = v * 1.5f;
        return smoke;
    }
    const float k = static_cast<float>(310 - 15 * n);
    smoke.velocity = {forward[0] * k + 0.0f, forward[1] * k + 0.0f, z * k + static_cast<float>(20 - n)};
    smoke.count = 8;
    smoke.interval = 0.10000000149011612f; // 0x3DCCCCCD
    smoke.size = static_cast<float>(2 * (30 - n));
    smoke.life = map119 ? 7.5f : 6.0f;                                     // 0x40F00000 / 0x40C00000
    smoke.gravity = map119 ? 0.05000000074505806f : 0.03999999910593033f;   // 0x3D4CCCCD / 0x3D23D70A
    smoke.growth = static_cast<float>(static_cast<double>(10 - n) * 0.05 + (map119 ? 2.5 : 2.0));
    if (map119)
        for (auto& v : smoke.velocity) v = v * 1.399999976158142f; // 117F6F4C
    return smoke;
}
inline constexpr std::int16_t CoolerMap = 119; // service vt194 map id
}
