// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "siren_model.h"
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

// Same fixed ReHLDS head/human hulls as the verified placement test. The
// guard owns the map/round or the entity lease throughout every engine trace.
template<class Guard> struct Terrain
{
    const Guard& guard;
    edict_t* skip;
    const ModelData& model;

    bool Clear(const Vector& a, const Vector& b, int hull) const
    {
        TraceResult tr{};
        UTIL_TraceHull(a, b, dont_ignore_monsters, hull, skip, &tr);
        return guard.Current() && !tr.fStartSolid && !tr.fAllSolid && tr.flFraction >= 1;
    }

    bool Duck(const Vector& a, const Vector& b) const
    {
        return Clear(a + Vector(0,0,18), b + Vector(0,0,18), head_hull);
    }

    bool Step(const Vector& a, const Vector& b) const
    {
        if (std::abs(b.z - a.z) < .1f) return Duck(a,b);
        Vector corner = b.z > a.z ? a : b;
        corner.z = std::max(a.z, b.z);
        return Duck(a,corner) && Duck(corner,b);
    }

    bool Footing(Vector& at, const Vector& f, bool compact) const
    {
        static const Vector feet[]{Vector(0,0,0), Vector(56,42,0), Vector(56,-42,0),
                                   Vector(-52,42,0), Vector(-52,-42,0)};
        float highest = at.z - 20, lowest = at.z + 20;
        for (const Vector& pad : feet)
        {
            const Vector p = FromLocal(at, f, pad * (compact ? .2f : 1.f));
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
        Vector support = at;
        if (!Footing(support, f, false)) return false;
        const auto& lo = model.standMin;
        const auto& hi = model.standMax;
        const int rows = std::max(1, int(std::ceil((hi.y-lo.y) / 32.f)));
        const int layers = std::max(1, int(std::ceil(hi.z / 72.f)));
        const float sideStep = (hi.y-lo.y) / rows;
        const float rise = layers > 1 ? (hi.z-72) / (layers-1) : 0;
        const Vector sweep = f * (hi.x - lo.x + travel);
        for (int row = 0; row < rows; ++row)
        {
            Vector a = FromLocal(at, f, Vector(lo.x,lo.y + (row+.5f)*sideStep,36));
            for (int layer = 0; layer < layers; ++layer, a.z += rise)
                if (!Clear(a, a+sweep, human_hull)) return false;
        }
        return true;
    }
};
}
