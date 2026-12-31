// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "../../../csol/server/custom/body_stains.h"
#include "ballistics.hpp"
#include "../../../csol/server/ammo_enchant_effects.h"
#include <optional>

#include <cmath>

namespace guest::cof
{
namespace
{
constexpr int PistolDamageBits = DMG_BULLET | DMG_NEVERGIB;
constexpr float PistolDistance = 8192.0f;

bool Finite(const Vector& value) noexcept
{
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

// Host adaptation: nested engine/ReAPI calls must not destroy a caller's
// pending damage transaction. The original CoF register was process-global.
class DamageRegister
{
public:
    DamageRegister() noexcept : previous_(gMultiDamage) {}
    ~DamageRegister() { gMultiDamage = previous_; }
private:
    MULTIDAMAGE previous_;
};

struct Owner
{
    EntityHandle<CBaseEntity> handle;
    const CBaseEntity* expected;
};

bool Current(const BallisticsCall& call, const Owner& owner) noexcept
{
    return call.current(call.context) && owner.handle.Get<CBaseEntity>() == owner.expected;
}

// Original 1011AA30 uses a double midpoint then rounds once to float.
float WaterLevel(const Vector& position, float low, float high,
    const BallisticsCall& call, const Owner& owner, bool& valid) noexcept
{
    Vector point = position;
    point.z = low;
    const int lowContents = UTIL_PointContents(point);
    if (!(valid = Current(call, owner))) return low;
    if (lowContents != CONTENTS_WATER) return low;
    point.z = high;
    const int highContents = UTIL_PointContents(point);
    if (!(valid = Current(call, owner))) return low;
    if (highContents == CONTENTS_WATER) return high;
    float difference = high - low;
    while (difference > 1.0f)
    {
        point.z = static_cast<float>(static_cast<double>(low) + static_cast<double>(difference) * 0.5);
        const int contents = UTIL_PointContents(point);
        if (!(valid = Current(call, owner))) return low;
        if (contents == CONTENTS_WATER) low = point.z;
        else high = point.z;
        difference = high - low;
    }
    return point.z;
}

void WriteVector(const Vector& value) noexcept
{
    WRITE_COORD(value.x);
    WRITE_COORD(value.y);
    WRITE_COORD(value.z);
}

// Once a packet begins, always finish it. Hook cancellation is observed after
// MESSAGE_END, before any following effect/damage callback.
void WorldImpact(const TraceResult& trace, const BallisticsEffects& effects) noexcept
{
    MESSAGE_BEGIN(MSG_BROADCAST, effects.customDecalMessage);
    WriteVector(trace.vecEndPos);
    WriteVector(trace.vecPlaneNormal);
    WRITE_BYTE(0);
    WRITE_STRING("shot");
    MESSAGE_END();
}

bool BubbleTrail(const Vector& source, const TraceResult& trace,
    const BallisticsEffects& effects, const BallisticsCall& call,
    const Owner& owner, float distance) noexcept
{
    bool valid = true;
    float height = WaterLevel(source, source.z, source.z + 256.0f, call, owner, valid) - source.z;
    if (!valid) return false;
    if (height < 8.0f)
    {
        const float endHeight = WaterLevel(trace.vecEndPos, trace.vecEndPos.z,
            trace.vecEndPos.z + 256.0f, call, owner, valid) - trace.vecEndPos.z;
        if (!valid) return false;
        if (endHeight < 8.0f) return true;
        height = (trace.vecEndPos.z + endHeight) - source.z;
    }
    const float travelled = trace.flFraction * distance;
    const int count = static_cast<int>(static_cast<double>(travelled) * (1.0 / 64.0));
    MESSAGE_BEGIN(MSG_BROADCAST, SVC_TEMPENTITY);
    WRITE_BYTE(TE_BUBBLETRAIL);
    WriteVector(source);
    WriteVector(trace.vecEndPos);
    WRITE_COORD(height);
    WRITE_SHORT(effects.bubbleModel);
    WRITE_BYTE(count > 255 ? 255 : count);
    WRITE_COORD(8.0f);
    MESSAGE_END();
    return Current(call, owner);
}
}

BallisticsStatus CheckPistolBallistics(const PistolBallistics& shot,
    const BallisticsEffects& effects, const BallisticsCall& call) noexcept
{
    if (shot.sourceMode != PistolSource::NormalMuzzle)
        return BallisticsStatus::UnsupportedSource;
    if (!call.current || !Finite(shot.source) || !Finite(shot.direction) ||
        !Finite(shot.spread) || !Finite(shot.right) || !Finite(shot.up) || shot.damage < 0 ||
        shot.playerHits != PistolPlayerHits::OriginalCooperativeSkipPlayers)
        return BallisticsStatus::InvalidInput;
    if (effects.customDecalMessage < 64 || effects.customDecalMessage > 255 ||
        effects.bubbleModel <= 0 || effects.bubbleModel > 32767)
        return BallisticsStatus::MissingEffects;
    return call.current(call.context) ? BallisticsStatus::Ready : BallisticsStatus::Cancelled;
}

namespace
{
template<unsigned Pellets, unsigned Distance>
BallisticsResult FireOriginalBallistics(CBaseEntity& shooter, const PistolBallistics& shot,
    const BallisticsEffects& effects, const BallisticsCall& call) noexcept
{
    const auto ready = CheckPistolBallistics(shot, effects, call);
    if (ready != BallisticsStatus::Ready) return {ready, {0, 0, 0}};
    const Owner owner{EntityHandle<CBaseEntity>(&shooter), &shooter};
    if (!Current(call, owner)) return {BallisticsStatus::Cancelled, {0, 0, 0}};
    auto* const inflictor = shooter.pev;
    auto* const shooterEdict = shooter.edict();
    if (!Current(call, owner)) return {BallisticsStatus::Cancelled, {0, 0, 0}};

    Vector spread = shot.spread;
    if (shot.aiming)
    {
        spread.x *= 0.5f;
        spread.y *= 0.5f;
        spread.z *= 0.5f;
    }
    const CSOLBodyStainShot stainShot(&shooter, shot.source);
    DamageRegister transaction;
    std::optional<CSOLAmmoEnchantShot> single;
    const auto& enchantShot = call.volley ? *call.volley : single.emplace(&shooter, shot.source);
    if (!Current(call, owner)) return {BallisticsStatus::Cancelled, {0, 0, 0}};
    ClearMultiDamage();
    if (!Current(call, owner)) return {BallisticsStatus::Cancelled, {0, 0, 0}};
    gMultiDamage.type = PistolDamageBits;

    Vector result{0, 0, 0};
    for (unsigned pellet = 0; pellet < Pellets; ++pellet)
    {
        const auto seed = shot.seed + pellet;
        const float xFirst = UTIL_SharedRandomFloat(seed + 2u, -0.5f, 0.5f);
        const float xSecond = UTIL_SharedRandomFloat(seed + 1u, -0.5f, 0.5f);
        const float yFirst = UTIL_SharedRandomFloat(seed + 4u, -0.5f, 0.5f);
        const float ySecond = UTIL_SharedRandomFloat(seed + 3u, -0.5f, 0.5f);
        const float x = xFirst + xSecond;
        const float y = yFirst + ySecond;
        const float horizontal = x * spread.x;
        const float vertical = y * spread.y;
        const Vector direction{
            (shot.direction.x + shot.right.x * horizontal) + shot.up.x * vertical,
            (shot.direction.y + shot.right.y * horizontal) + shot.up.y * vertical,
            (shot.direction.z + shot.right.z * horizontal) + shot.up.z * vertical
        };
        const Vector end{
            shot.source.x + direction.x * Distance,
            shot.source.y + direction.y * Distance,
            shot.source.z + direction.z * Distance
        };
        result = {horizontal, vertical, 0};
        if constexpr (Pellets > 1)
            enchantShot.Pellet(direction, horizontal, vertical);
        TraceResult trace{};
        UTIL_TraceLine(shot.source, end, dont_ignore_monsters, shooterEdict, &trace);
        if (!Current(call, owner)) return {BallisticsStatus::Cancelled, result};

        // CoF first retraces past a player, then gives that original player direct
        // damage when MyMonsterPointer is non-null. Two further players are skipped.
        for (int skipped = 0; skipped < 3 && trace.flFraction != 1.0f; ++skipped)
        {
            auto* const target = CBaseEntity::Instance(trace.pHit);
            if (!Current(call, owner)) return {BallisticsStatus::Cancelled, result};
            if (!target) break;
            const EntityHandle<CBaseEntity> targetHandle(target);
            const bool player = target->IsPlayer() != FALSE;
            if (!Current(call, owner) || targetHandle.Get<CBaseEntity>() != target)
                return {BallisticsStatus::Cancelled, result};
            if (!player) break;
            // The cooperative retrace deliberately skips player bodies. Give
            // medical rounds the original contact before 'trace' is reused.
            enchantShot.Trace(target, shot.damage, direction, &trace);
            if (!Current(call, owner) || targetHandle.Get<CBaseEntity>() != target) return {BallisticsStatus::Cancelled, result};
            auto* const skip = target->edict();
            if (!Current(call, owner) || targetHandle.Get<CBaseEntity>() != target)
                return {BallisticsStatus::Cancelled, result};
            const Vector start = trace.vecEndPos;
            UTIL_TraceLine(start, end, dont_ignore_monsters, skip, &trace);
            if (!Current(call, owner)) return {BallisticsStatus::Cancelled, result};
            if (skipped == 0)
            {
                if (targetHandle.Get<CBaseEntity>() != target) return {BallisticsStatus::Cancelled, result};
                const bool monster = target->MyMonsterPointer() != nullptr;
                if (!Current(call, owner) || targetHandle.Get<CBaseEntity>() != target)
                    return {BallisticsStatus::Cancelled, result};
                if (monster)
                {
                    target->TakeDamage(inflictor, inflictor, static_cast<float>(shot.damage), PistolDamageBits);
                    if (!Current(call, owner) || targetHandle.Get<CBaseEntity>() != target)
                        return {BallisticsStatus::Cancelled, result};
                }
            }
        }

        edict_t* pierced[2]{};
        unsigned layers = 0;
        float travelledFraction = 0;
        while (trace.flFraction != 1.0f)
        {
            auto* const target = CBaseEntity::Instance(trace.pHit);
            if (!Current(call, owner)) return {BallisticsStatus::Cancelled, result};
            const EntityHandle<CBaseEntity> targetHandle(target);
            if (layers && (!trace.pHit || trace.pHit == pierced[0] || trace.pHit == pierced[1])) break;
            // Decide at contact, while a lethal hit still identifies a live zombie.
            bool through = false;
            if constexpr (Pellets == 8)
                through = layers < 2 && target && effects.pierceZombie && effects.pierceZombie(*target);
            const auto impact = trace.vecEndPos;
            auto* const hitEdict = trace.pHit;
            enchantShot.Trace(target, shot.damage, direction, &trace);
            if (!Current(call, owner) || (target && targetHandle.Get<CBaseEntity>() != target))
                return {BallisticsStatus::Cancelled, result};
            if (target && shot.damage != 0)
            {
                stainShot.TraceAttack(target, inflictor, static_cast<float>(shot.damage), direction, &trace, PistolDamageBits);
                if (!Current(call, owner)) return {BallisticsStatus::Cancelled, result};
            }
            if (through) {
                pierced[layers++] = hitEdict;
                travelledFraction += (1.f - travelledFraction) * trace.flFraction;
                // Start at the contact plane and ignore only this body. Even a thin brush
                // immediately behind it is visible to the next engine trace.
                UTIL_TraceLine(impact, end, dont_ignore_monsters, hitEdict, &trace);
                if (!Current(call, owner)) return {BallisticsStatus::Cancelled, result};
                continue;
            }
            if (target && targetHandle.Get<CBaseEntity>() != target) return {BallisticsStatus::Cancelled, result};
            // Original customdecal only supports world BSP, not brush entities.
            const int hitIndex = trace.pHit ? ENTINDEX(trace.pHit) : 0;
            if (!Current(call, owner) || (target && targetHandle.Get<CBaseEntity>() != target))
                return {BallisticsStatus::Cancelled, result};
            if (hitIndex == 0 && target && target->pev->solid == SOLID_BSP && !trace.fInWater)
            {
                WorldImpact(trace, effects);
                if (!Current(call, owner)) return {BallisticsStatus::Cancelled, result};
            }
            break;
        }
        if (trace.flFraction == 1.f)
        {
            enchantShot.Trace(nullptr, shot.damage, direction, &trace);
            if (!Current(call, owner)) return {BallisticsStatus::Cancelled, result};
        }
        if (layers) trace.flFraction = travelledFraction + (1.f - travelledFraction) * trace.flFraction;
        if (!BubbleTrail(shot.source, trace, effects, call, owner, Distance))
            return {BallisticsStatus::Cancelled, result};
    }
    ApplyMultiDamage(inflictor, inflictor);
    return {Current(call, owner) ? BallisticsStatus::Fired : BallisticsStatus::Cancelled, result};
}
}

BallisticsResult FirePistolBallistics(CBaseEntity& shooter, const PistolBallistics& shot,
    const BallisticsEffects& effects, const BallisticsCall& call) noexcept
{
    return FireOriginalBallistics<1, 8192>(shooter, shot, effects, call);
}

BallisticsResult FireShotgunBallistics(CBaseEntity& shooter, const PistolBallistics& shot,
    const BallisticsEffects& effects, const BallisticsCall& call) noexcept
{
    return FireOriginalBallistics<8, 2048>(shooter, shot, effects, call);
}

namespace
{
BallisticsStatus CheckMaterialShot(const PistolBallistics& shot,
    const BallisticsCall& call, int penetration) noexcept
{
    if (penetration<=0 || penetration>32) return BallisticsStatus::InvalidInput;
    if (shot.sourceMode!=PistolSource::NormalMuzzle) return BallisticsStatus::UnsupportedSource;
    if (!call.current || !Finite(shot.source) || !Finite(shot.direction) ||
        !Finite(shot.spread) || !Finite(shot.right) || !Finite(shot.up) || shot.damage<0 ||
        shot.playerHits!=PistolPlayerHits::OriginalCooperativeSkipPlayers)
        return BallisticsStatus::InvalidInput;
    return call.current(call.context)?BallisticsStatus::Ready:BallisticsStatus::Cancelled;
}

BallisticsResult FireCSMaterialBallistics(CBaseEntity& shooter, const PistolBallistics& shot,
    const BallisticsEffects& effects, const BallisticsCall& call, int penetration, int bulletType) noexcept
{
    static_cast<void>(effects); // Retained API; this native path does not emit CoF FX packets.
    const auto ready = CheckMaterialShot(shot, call, penetration);
    if (ready != BallisticsStatus::Ready) return {ready, {0,0,0}};
    const Owner owner{EntityHandle<CBaseEntity>(&shooter), &shooter};
    if (!Current(call, owner)) return {BallisticsStatus::Cancelled, {0,0,0}};
    Vector spread = shot.spread;
    if (shot.aiming) { spread.x *= .5f; spread.y *= .5f; spread.z *= .5f; }
    const float xFirst = UTIL_SharedRandomFloat(shot.seed + 2u, -.5f, .5f);
    const float xSecond = UTIL_SharedRandomFloat(shot.seed + 1u, -.5f, .5f);
    const float yFirst = UTIL_SharedRandomFloat(shot.seed + 4u, -.5f, .5f);
    const float ySecond = UTIL_SharedRandomFloat(shot.seed + 3u, -.5f, .5f);
    const float horizontal = (xFirst + xSecond) * spread.x;
    const float vertical = (yFirst + ySecond) * spread.y;
    Vector direction{
        (shot.direction.x + shot.right.x * horizontal) + shot.up.x * vertical,
        (shot.direction.y + shot.right.y * horizontal) + shot.up.y * vertical,
        (shot.direction.z + shot.right.z * horizontal) + shot.up.z * vertical
    };
    const Vector result{horizontal, vertical, 0};
    Vector source = shot.source;
    DamageRegister transaction;
    // Direction already contains the original CoF spread. Passing zero here
    // prevents CS from changing it. Material and unit range modifier are host
    // policy; bPistol suppresses an additional random ricochet-sound selection.
    shooter.FireBullets3(source, direction, 0, PistolDistance, penetration,
        bulletType, shot.damage, 1.0f, shooter.pev, true, static_cast<int>(shot.seed));
    return {Current(call, owner) ? BallisticsStatus::Fired : BallisticsStatus::Cancelled, result};
}
}

BallisticsStatus CheckCSRifleBallistics(const PistolBallistics& shot,
    const BallisticsCall& call, int penetration, CSRifleMaterial material) noexcept
{
    if (penetration<3 || (material!=CSRifleMaterial::Rifle556 && material!=CSRifleMaterial::Rifle762))
        return BallisticsStatus::InvalidInput;
    return CheckMaterialShot(shot,call,penetration);
}

BallisticsResult FireCSPistolBallistics(CBaseEntity& shooter, const PistolBallistics& shot,
    const BallisticsEffects& effects, const BallisticsCall& call, int penetration) noexcept
{
    return FireCSMaterialBallistics(shooter,shot,effects,call,penetration,BULLET_PLAYER_357SIG);
}

BallisticsResult FireCSRifleBallistics(CBaseEntity& shooter, const PistolBallistics& shot,
    const BallisticsEffects& effects, const BallisticsCall& call, int penetration,
    CSRifleMaterial material) noexcept
{
    if(penetration<3 || penetration>32)return {BallisticsStatus::InvalidInput,{0,0,0}};
    int bulletType;
    switch(material)
    {
    case CSRifleMaterial::Rifle556:bulletType=BULLET_PLAYER_556MM;break;
    case CSRifleMaterial::Rifle762:bulletType=BULLET_PLAYER_762MM;break;
    default:return {BallisticsStatus::InvalidInput,{0,0,0}};
    }
    return FireCSMaterialBallistics(shooter,shot,effects,call,penetration,bulletType);
}
}
