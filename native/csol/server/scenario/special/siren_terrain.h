// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "siren_model.h"
#include "siren_volume.h"
#include <algorithm>
#include <cmath>

namespace csol::siren
{
inline Vector Facing(float yaw)
{
    const float angle = yaw * (3.14159265359f / 180.f);
    return Vector(std::cos(angle), std::sin(angle), 0);
}

inline Vector FromLocal(const Vector& feet, const Vector& facing, const Vector& local)
{
    return feet + Vector(local.x * facing.x - local.y * facing.y,
                         local.x * facing.y + local.y * facing.x, local.z);
}

// Foot placement and terrain belong to the same live map/monster lease.
template<class Guard> struct Terrain
{
    const Guard& guard;
    edict_t* skip;
    const ModelData& model;

    bool Duck(const Vector& a, const Vector& b, bool actors = true, edict_t** blocker = nullptr) const
    {
        if (blocker) *blocker = nullptr;
        TraceResult tr{};
        UTIL_TraceHull(a + Vector(0,0,18), b + Vector(0,0,18),
                       actors ? dont_ignore_monsters : ignore_monsters, head_hull, skip, &tr);
        if (!guard.Current()) return false;
        if (!tr.fStartSolid && !tr.fAllSolid && tr.flFraction >= 1) return true;
        if (tr.pHit && tr.pHit->v.solid != SOLID_BSP)
        {
            if (blocker) *blocker = tr.pHit;
            return false;
        }
        const BodyBox feet{a - Vector(16,16,0), {Vector(32,0,0),Vector(0,32,0),Vector(0,0,36)}};
        int actor = 0;
        const bool clear = PhysicalSpace(model, feet, b-a, skip, actors, blocker ? &actor : nullptr);
        if (actor && guard.Current()) *blocker = INDEXENT(actor);
        return clear;
    }

    bool Step(const Vector& a, const Vector& b, edict_t** blocker = nullptr) const
    {
        if (std::abs(b.z - a.z) < .1f) return Duck(a,b,true,blocker);
        Vector corner = b.z > a.z ? a : b;
        corner.z = std::max(a.z, b.z);
        return Duck(a,corner,true,blocker) && Duck(corner,b,true,blocker);
    }

    bool Footing(Vector& at, const Vector& f) const
    {
        static const Vector feet[]{Vector(0,0,0), Vector(56,42,0), Vector(56,-42,0),
                                   Vector(-52,42,0), Vector(-52,-42,0)};
        float highest = at.z - 20, lowest = at.z + 20;
        for (const Vector& pad : feet)
        {
            const Vector p = FromLocal(at, f, pad * .2f);
            TraceResult tr{};
            UTIL_TraceLine(p + Vector(0,0,18), p - Vector(0,0,19), ignore_monsters, skip, &tr);
            if (!guard.Current() || tr.fStartSolid || tr.fAllSolid || tr.flFraction >= 1 ||
                tr.vecPlaneNormal.z < .7f || (tr.pHit && tr.pHit->v.solid != SOLID_BSP)) return false;
            highest = std::max(highest, tr.vecEndPos.z);
            lowest = std::min(lowest, tr.vecEndPos.z);
        }
        if (highest - lowest > 18) return false;
        at.z = highest + 1;
        return true;
    }

    bool Standing(const Vector& at, const Vector& f, float travel = 0) const
    {
        // The walking body's footprint is the model hull. The walk sequence
        // supplies the head height. Steps and floor support are checked at the feet.
        const auto& lo = model.hullMin;
        const auto& hi = model.hullMax;
        constexpr float stepHeight = 18;
        const Vector side(-f.y, f.x, 0);
        const BodyBox body{FromLocal(at,f,{lo.x,lo.y,stepHeight}),
            {f*(hi.x-lo.x+travel),side*(hi.y-lo.y),Vector(0,0,model.standMax.z-stepHeight)}};
        return guard.Current() && PhysicalSpace(model, body, g_vecZero, skip, false);
    }
};
}
