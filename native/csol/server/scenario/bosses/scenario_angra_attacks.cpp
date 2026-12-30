// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "scenario_angra.h"
#include "scenario_angra_effects.h"
#include "scenario_oberon_attacks.h"
#include "../core/game_rules_gate.h"
#include "../core/scenario_player_runtime.h"
#include "../core/scenario_runtime.h"
#include "../core/scenario_session.h"

#include <cmath>
#include <cstdlib>

#pragma clang fp contract(off)

namespace angra = csol::scenario::angra;
namespace combat = csol::scenario::oberon;

bool CCSOLAngraBehavior::Attack(Call& call, StateRef state, const Runtime& runtime, const Row& row)
{
    auto& c = *state->control;
    if (row.type == 49)
        return Step(call, state, CSOL_AngraImpact(runtime, call, row, false, state->error), "Angra tail failed");
    if (c.repeatCount)
    {
        --c.repeatCount;
        c.effect.Start(0.3f, gpGlobals->time);
        if (!c.row || !m_skills->ExtendAngraBite(*c.row)) return false;
    }
    return Step(call, state, CSOL_BossSector(runtime, call, row, true, state->error), "Angra bite failed");
}

bool CCSOLAngraBehavior::AddSpine(Call& call, StateRef state, const Runtime& runtime, const Row& row,
    const Vector& point, float delay)
{
    const auto configuration = csol::scenario::teddy::ConfigureCandy(row, {point.x, point.y, point.z});
    return Step(call, state, CCSOLTeddyTentacle::Create(runtime, call, configuration, delay,
        m_tentacles, m_effects, state->error, CSOLTentacleGeneric), "Angra tentacle could not be created");
}

bool CCSOLAngraBehavior::Spines(Call& call, StateRef state, const Runtime& runtime, const Row& row)
{
    // MP 113B5A13: each alternate pass only performs the close attack.
    auto& c = *state->control;
    auto* monster = Current(call, state);
    if (!monster) return false;
    if (row.type == 52)
    {
        if (!CSOL_AngraPlayers(runtime, monster, true, [&](CBasePlayer& player, const auto&)
        {
            auto* source = Current(call, state);
            if (!source) return false;
            const auto* p = player.pev;
            return AddSpine(call, state, runtime, row, Vector(p->origin.x + p->velocity.x * 1.25f,
                p->origin.y + p->velocity.y * 1.25f, source->pev->origin.z), 1.1f);
        })) return false;
        if (c.repeatCount > 0)
        {
            --c.repeatCount;
            c.effect.Start(0.5f, gpGlobals->time);
        }
        return Current(call, state) != nullptr;
    }
    if ((c.repeatCount & 1) && c.target.Get<CBaseEntity>())
    {
        c.position.faceGoal = c.target.Get<CBaseEntity>()->pev->origin;
        c.position.faceRequested = true;
        for (int group = 0; group < (row.type == 50 ? 3 : 6); ++group)
        {
            for (int step = 0; step < 8; ++step)
            {
                auto* target = c.target.Get<CBaseEntity>();
                monster = Current(call, state);
                if (!monster) return false;
                if (!target) break;
                const auto spine = angra::SpineAt(row.type, c.repeatCount, group, step);
                Vector angles;
                VEC_TO_ANGLES(target->pev->origin - monster->pev->origin, angles);
                const auto dir = combat::Forward(angles.y + spine.yaw);
                monster = Current(call, state);
                if (!monster || !AddSpine(call, state, runtime, row, monster->pev->origin +
                    Vector(dir[0], dir[1], 0) * spine.distance, spine.delay)) return false;
            }
        }
    }
    const int model = MODEL_INDEX("models/concretegibs.mdl");
    monster = Current(call, state);
    if (!monster) return false;
    const auto f = combat::Forward(monster->pev->angles.y);
    const Vector dust = monster->pev->origin + Vector(f[0], f[1], 0) * 200.0f;
    if (!Dust(call, state, dust, Vector(6, 6, 2), Vector(0, 0, 100), 5, model, 64, 5, 0.5f) ||
        !Shake(call, state, 4, 3, 1) ||
        !Step(call, state, CSOL_BossSector(runtime, call, row, true, state->error), "Angra spine sector failed"))
        return false;
    if (c.repeatCount > 0 && c.repeatCount < int(angra::SpineIntervals.size()))
    {
        c.effect.Start(angra::SpineIntervals[c.repeatCount], gpGlobals->time);
        --c.repeatCount;
    }
    return true;
}

bool CCSOLAngraBehavior::Quake(Call& call, StateRef state, const Runtime& runtime, const Row& row, bool landing)
{
    if (!Step(call, state, CSOL_AngraImpact(runtime, call, row, true, state->error), "Angra quake failed"))
        return false;
    const int model = MODEL_INDEX("models/concrete_gibs.mdl");
    auto* monster = Current(call, state);
    if (!monster) return false;
    const Vector origin(monster->pev->origin.x, monster->pev->origin.y, m_min.z);
    if (!Dust(call, state, origin, Vector(60, 60, 20), Vector(0, 0, 200), 5, model, 64, 10, 2.5f))
        return false;
    if (!Step(call, state, CCSOLAngraEffect::Quake(runtime, call, origin), "Angra quake entity failed"))
        return false;
    if (!landing) return true;
    for (int i = 0; i < static_cast<int>(row.rushPower); ++i)
    {
        const float y = RANDOM_FLOAT(m_min.y + 75.0f, m_max.y - 75.0f);
        if (!Current(call, state)) return false;
        const float x = RANDOM_FLOAT(m_min.x + 75.0f, m_max.x - 75.0f);
        if (!Current(call, state)) return false;
        const float delay = float(std::rand() % 25) * 0.1f + 1.8f;
        if (!AddSpine(call, state, runtime, row, Vector(x, y, m_min.z + 33.0f), delay)) return false;
    }
    return true;
}

bool CCSOLAngraBehavior::EmitBreath(Call& call, StateRef state, const Runtime& runtime,
    const Row& row, bool pool)
{
    auto* monster = Current(call, state);
    if (!monster) return false;
    Vector origin, angles;
    monster->GetAttachment(0, origin, angles);
    if (!Current(call, state)) return false;
    if (pool) CSOL_AngraMist(*runtime->session, *monster, origin, m_breathVelocity, row.type, state->control->repeatCount);
    if (!Current(call, state)) return false;
    return Step(call, state, CCSOLAngraEffect::Breath(runtime, call, origin, m_breathVelocity, row, pool),
        "Angra poison breath creation failed");
}

bool CCSOLAngraBehavior::Breath(Call& call, StateRef state, const Runtime& runtime, const Row& row)
{
    auto& c = *state->control;
    auto* monster = Current(call, state);
    if (!monster) return false;
    if (row.type == 56)
    {
        if (c.repeatCount == 17)
        {
            if (!Sequence(call, state, 15)) return false;
            --c.repeatCount;
            c.effect.Start(1.0f, gpGlobals->time);
        }
        else if (c.repeatCount > 0)
        {
            const float pitch = 65.0f - (16 - c.repeatCount) * 3.0f;
            const auto xy = combat::HorizontalForward(pitch, monster->pev->angles.y);
            const float z = -combat::Forward(pitch)[1];
            m_breathVelocity = Vector(xy[0], xy[1], z) * float(1160 - 35 * c.repeatCount);
            if (!EmitBreath(call, state, runtime, row, true)) return false;
            --c.repeatCount;
            c.effect.Start(0.05f, gpGlobals->time);
        }
        else
        {
            c.clocks.end.Start(1.0f, gpGlobals->time);
            c.clocks.selection.Start(1.0f, gpGlobals->time);
        }
        return true;
    }
    if (row.type == 53 && c.repeatCount == 11)
    {
        if (auto* target = c.target.Get<CBaseEntity>())
        {
            c.position.faceRequested = true;
            c.position.faceGoal = target->pev->origin;
        }
        --c.repeatCount;
        c.effect.Start(0.8f, gpGlobals->time);
        return true;
    }
    if (!c.repeatCount)
    {
        monster->pev->framerate = 1.0f;
        return true;
    }
    const bool sweep = row.type == 54;
    if (c.repeatCount == (sweep ? 8 : 10))
    {
        EMIT_SOUND_DYN(monster->edict(), CHAN_VOICE, CSOLAngraSpitSound, 1.0f, 0.8f, 0, 100);
        monster = Current(call, state);
        if (!monster) return false;
        monster->pev->framerate = sweep ? 0.45f : 0.4f;
    }
    const float yaw = monster->pev->angles.y;
    const auto direction = combat::Forward(yaw + (sweep ? float(10 * (4 - c.repeatCount)) : 0.0f));
    if (sweep || c.repeatCount == 10)
    {
        Vector origin, angles;
        monster->GetAttachment(0, origin, angles);
        if (!Current(call, state)) return false;
        CSOL_AngraMist(*runtime->session, *monster, origin, Vector(direction[0], direction[1], 0),
            row.type, c.repeatCount);
        if (!Current(call, state)) return false;
    }
    const float range = angra::BreathRange(row.type, c.repeatCount);
    // 113B54B0: the visible fan sweeps while the actual cone follows the
    // monster's yaw. Knockback uses the supplied direction on both axes.
    const auto forward = combat::Forward(yaw);
    if (!CSOL_AngraPlayers(runtime, monster, true, [&](CBasePlayer& target, const auto& alive)
    {
        auto* source = Current(call, state);
        if (!source) return false;
        const Vector d = target.pev->origin - source->pev->origin;
        const float sq = d.y * d.y + d.x * d.x;
        const float feet = source->pev->mins.z;
        if (!(sq > 0 && sq <= range * range) || d.z < feet - 46.0f || d.z > feet + row.damageHeight + 36.0f)
            return true;
        const float inverse = combat::InverseLength(sq);
        const float nx = d.x * inverse, ny = d.y * inverse;
        if (!(nx * forward[0] + ny * forward[1] > row.damageCosine)) return true;
        const float damage = (1.0f - (1.0f / inverse) / range) * row.damage;
        target.TakeDamage(source->pev, source->pev, damage, DMG_ACID);
        if (!alive()) return Current(call, state) != nullptr;
        if (!CSOL_AngraPoison(runtime, target, 50, 3, state->error)) return false;
        if (alive())
        {
            target.pev->velocity.x += row.kickSide * direction[0] + nx * 50.0f;
            target.pev->velocity.y += row.kickSide * direction[1] + nx * 50.0f;
            target.pev->velocity.z += row.kickUp * 0.25f;
        }
        return Current(call, state) != nullptr;
    })) return false;
    --c.repeatCount;
    c.effect.Start(sweep ? 0.05f : 0.1f, gpGlobals->time);
    return true;
}

bool CCSOLAngraBehavior::Roar(Call& call, StateRef state, const Runtime& runtime, const Row& row)
{
    // 113B71xx..113B7Fxx. Flight arrival and the effect clock alternate
    // ownership of the next step. The switch result only reveals the side.
    auto& c = *state->control;
    auto* monster = Current(call, state);
    if (!monster) return false;
    if (c.repeatCount >= 9)
    {
        if (c.repeatCount == 18)
        {
            m_breathVelocity = monster->pev->velocity * 1.6f;
            CSOL_AngraMist(*runtime->session, *monster, monster->pev->origin, monster->pev->velocity,
                row.type, c.repeatCount);
            if (!Current(call, state)) return false;
        }
        if (!EmitBreath(call, state, runtime, row, false)) return false;
        if (c.repeatCount == 9)
        {
            const Vector low(m_center.x - 130.0f, m_min.y, m_min.z);
            const Vector high(m_center.x + 130.0f, m_max.y, m_max.z);
            return Step(call, state, CCSOLAngraEffect::Cloud(runtime, call, m_center, low, high, m_cloud),
                "Angra central cloud creation failed");
        }
        --c.repeatCount;
        c.effect.Start(0.18f, gpGlobals->time);
        return true;
    }
    if (c.repeatCount == 8)
    {
        if (!Sequence(call, state, 23) || !Stop(call, state) || !Marker(call, state, m_action, true) ||
            !Switches(call, state, false)) return false;
        c.repeatCount = 7;
        return true;
    }
    if (c.repeatCount == 7)
    {
        if (!Sequence(call, state, 9)) return false;
        auto* zone = dynamic_cast<CCSOLAngraEffect*>(m_cloud.Get<CBaseEntity>());
        if (zone)
        {
            const bool left = Current(call, state)->pev->origin.x <= m_center.x;
            zone->Expand(left ? m_center.x : m_min.x, left ? m_max.x : m_center.x, m_min.y, m_max.y);
        }
    }
    else if (c.repeatCount >= 3)
    {
        const auto dir = combat::Forward(monster->pev->angles.y);
        const Vector force = Vector(dir[0], dir[1], 0).Normalize();
        if (!CSOL_AngraPlayers(runtime, monster, true, [&](CBasePlayer& victim, const auto&)
        {
            auto* source = Current(call, state);
            if (!source) return false;
            const float d = (source->pev->origin - victim.pev->origin).Length();
            const float magnitude = angra::WindImpulse(d, row.kickSide);
            victim.pev->velocity.x += force.x * magnitude;
            victim.pev->velocity.y += force.y * magnitude;
            return true;
        })) return false;
    }
    else if (c.repeatCount == 2)
    {
        if (!Travel(call, state, 1, monster->pev->origin + Vector(0, 0, 800))) return false;
        c.position.faceGoal = m_center;
        return true;
    }
    else if (c.repeatCount == 1) return Dive(call, state, 59);
    else return true;
    --c.repeatCount;
    c.effect.Start(0.9f, gpGlobals->time);
    return true;
}

bool CCSOLAngraBehavior::ClearZones(Call& call, StateRef state)
{
    // MP 113B5280 and the final climb of 113BA130. This runs only at the
    // two transitions. No per-tick scan and no removal of foreign entities.
    CBaseEntity* entity = nullptr;
    while ((entity = UTIL_FindEntityByClassname(entity, "poisonzone")) != nullptr)
    {
        if (!Current(call, state)) return false;
        auto* zone = dynamic_cast<CCSOLAngraEffect*>(entity);
        if (zone && !(zone->pev->flags & FL_KILLME)) zone->Retire();
        if (!Current(call, state)) return false;
    }
    m_cloud = static_cast<CBaseEntity*>(nullptr);
    return Current(call, state) != nullptr;
}

bool CCSOLAngraBehavior::DeathStrike(Call& call, StateRef state, const Runtime& runtime)
{
    // 113B8070: twenty independent samples, Y first, then X.
    for (int i = 0; i < 20; ++i)
    {
        const float y = RANDOM_FLOAT(-200.0f, 600.0f);
        if (!Current(call, state)) return false;
        const float x = RANDOM_FLOAT(-200.0f, 600.0f);
        auto* monster = Current(call, state);
        if (!monster) return false;
        const Vector origin = monster->pev->origin + Vector(x, y, 1200);
        if (!Step(call, state, CCSOLAngraEffect::Rocket(runtime, call, origin, float(i) * 0.2f),
            "Angra airstrike creation failed")) return false;
    }
    return true;
}
