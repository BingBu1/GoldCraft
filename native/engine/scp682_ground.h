// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "map_physics.h"
#include "scp682_collision.h"

namespace csol::reptile
{
// GoldSrc keeps a tracing point 1/32 unit outside the hit plane. Convert
// both point and hull contact biases into vertical distance on a walkable face.
constexpr float GroundNormalZ = .7f;
constexpr float ContactBias = 2.f * (1.f / 32.f) / GroundNormalZ;

// A contact trace can stop at an internal solid/solid split before reaching
// a later gap. A supporting chord must lie inside the brush along its full length.
inline bool SolidSpan(const hull_t& hull, int node, const float* from, const float* to)
{
    while (node >= 0)
    {
        if (node < hull.firstclipnode || node > hull.lastclipnode) return false;
        const auto& split = hull.clipnodes[node];
        const auto& plane = hull.planes[split.planenum];
        const auto distance = [&](const float* p) {
            return (plane.type < 3 ? p[plane.type] : _DotProduct(plane.normal, p)) - plane.dist;
        };
        const float a = distance(from), b = distance(to);
        const int side = a < 0.f;
        if (side == (b < 0.f)) { node = split.children[side]; continue; }
        const float t = a / (a - b);
        vec3_t mid;
        for (int i = 0; i < 3; ++i) mid[i] = from[i] + t * (to[i] - from[i]);
        return SolidSpan(hull, split.children[side], from, mid) &&
               SolidSpan(hull, split.children[side ^ 1], mid, to);
    }
    return node == CONTENTS_SOLID;
}

struct FootprintSupport
{
    edict_t* brush;
    float top, bottom, step;
    model_t* model;
    hull_t* hull;
    vec3_t offset, axes[3];
    bool rotated;
    int slot;

    FootprintSupport(edict_t* entity, float topZ, float bottomZ, float stepHeight)
        : brush(entity), top(topZ), bottom(bottomZ), step(stepHeight),
          model(Mod_Handle(entity->v.modelindex)),
          hull(SV_HullForBsp(entity, vec3_origin, vec3_origin, offset)),
          rotated(!VectorIsZero(entity->v.angles)), slot(NUM_FOR_EDICT(entity))
    {
        if (rotated)
        {
            AngleVectors(entity->v.angles, axes[0], axes[1], axes[2]);
            VectorNegate(axes[1], axes[1]);
        }
    }

    void Local(const float* p, vec3_t& result) const
    {
        vec3_t delta;
        VectorSubtract(p, offset, delta);
        if (!rotated) { VectorCopy(delta, result); return; }
        for (int i = 0; i < 3; ++i) result[i] = _DotProduct(axes[i], delta);
    }

    bool Solid(const float* from, const float* to) const
    {
        vec3_t a, b;
        Local(from, a);
        Local(to, b);
        trace_t edited{};
        if (GoldCraft_MapTrace(slot, model, hull, a, b, &edited)) return edited.allsolid;
        return SolidSpan(*hull, hull->firstclipnode, a, b);
    }

    bool Sample(vec3_t& point) const
    {
        const vec3_t from{point[0], point[1], top}, to{point[0], point[1], bottom};
        const auto hit = SV_ClipMoveToEntity(brush, from, vec3_origin, vec3_origin, to);
        if (hit.startsolid || hit.allsolid || hit.fraction >= 1.f || hit.plane.normal[2] <= GroundNormalZ)
            return false;
        point[2] = hit.endpos[2];
        return true;
    }

    bool Connected(const vec3_t& a, const vec3_t& b, float walkableDrop, unsigned subdivisions) const
    {
        const float difference = fabsf(a[2] - b[2]);
        if (difference <= step)
        {
            // Trace just inside the brush under the two feet. A gap between
            // two level islands leaves an empty span even when both rays hit.
            vec3_t from{a[0], a[1], a[2] - ContactBias};
            vec3_t to{b[0], b[1], b[2] - ContactBias};
            if (Solid(from, to))
                return true;
            // A stair or the join between a slope and a flat can sit below
            // that chord. Check the lower tread along the entire span.
            if (difference > ContactBias)
            {
                from[2] = to[2] = Q_min(from[2], to[2]);
                if (Solid(from, to))
                    return true;
            }
        }
        if (!subdivisions || (difference > step && difference > walkableDrop + ContactBias))
            return false;

        vec3_t mid{(a[0] + b[0]) * .5f, (a[1] + b[1]) * .5f, 0};
        return Sample(mid) && Connected(a, mid, walkableDrop * .5f, subdivisions - 1)
                           && Connected(mid, b, walkableDrop * .5f, subdivisions - 1);
    }
};

template<class Sweep>
inline trace_t StepLanding(edict_t* actor, const vec3_t& high, const vec3_t& low, Sweep sweep)
{
    auto landing = sweep(high, low);
    if (landing.startsolid && landing.fraction < 1.f &&
        landing.plane.normal[2] > GroundNormalZ && landing.ent && landing.ent->v.solid == SOLID_BSP &&
        (actor->v.flags & FL_ONGROUND) && !(actor->v.flags & (FL_PARTIALGROUND | FL_FLY | FL_SWIM)) &&
        Body(actor, actor->v.mins, actor->v.maxs))
    {
        // On a descent the raised torso can overlap both the ceiling and the
        // floor. Check the entire path from the actual pose before using that hit.
        if (landing.allsolid)
        {
            if (landing.endpos[2] >= actor->v.origin[2]) return landing;
            const auto travel = sweep(actor->v.origin, landing.endpos);
            if (travel.startsolid || travel.allsolid || travel.fraction < 1.f) return landing;
        }
        const auto checked = sweep(landing.endpos, low);
        if (!checked.startsolid && !checked.allsolid && checked.fraction < 1.f &&
            checked.plane.normal[2] > GroundNormalZ && checked.ent == landing.ent &&
            fabsf(checked.endpos[2] - landing.endpos[2]) <= ContactBias)
            return checked;
    }
    return landing;
}

inline bool SupportedOnSlope(const edict_t* actor, const trace_t& landing, float step)
{
    if (!Body(actor, actor->v.mins, actor->v.maxs) || !(actor->v.flags & FL_ONGROUND) ||
        (actor->v.flags & (FL_FLY | FL_SWIM | FL_PARTIALGROUND)) ||
        !landing.ent || landing.ent->v.solid != SOLID_BSP || landing.startsolid || landing.allsolid ||
        landing.fraction >= 1.f || landing.plane.normal[2] <= GroundNormalZ || !(step > 0.f))
        return false;

    const float* lo = actor->v.mins;
    const float* hi = actor->v.maxs;
    const float width = hi[0] - lo[0], length = hi[1] - lo[1];
    constexpr float maxGradeSquared = (1.f - GroundNormalZ * GroundNormalZ) / (GroundNormalZ * GroundNormalZ);
    const float walkableDrop = sqrtf((width * width + length * length) * maxGradeSquared);
    const float feet = landing.endpos[2] + lo[2];
    const FootprintSupport support{landing.ent, feet + step, feet - step - walkableDrop, step};
    vec3_t center{landing.endpos[0] + (lo[0] + hi[0]) * .5f,
                  landing.endpos[1] + (lo[1] + hi[1]) * .5f, 0};
    if (!support.Sample(center)) return false;
    vec3_t highest;
    VectorCopy(center, highest);
    for (int x = 0; x < 2; ++x)
        for (int y = 0; y < 2; ++y)
        {
            vec3_t corner{landing.endpos[0] + (x ? hi[0] : lo[0]),
                          landing.endpos[1] + (y ? hi[1] : lo[1]), 0};
            // Bound the work even for unusual sv_stepsize values.
            if (!support.Sample(corner) || !support.Connected(center, corner, walkableDrop * .5f, 3))
                return false;
            if (corner[2] > highest[2])
                VectorCopy(corner, highest);
        }
    const float aboveContact = highest[2] - feet;
    if (fabsf(aboveContact) <= ContactBias) return true;

    // A compiled duck clip plane can meet a ramp inside the uphill cell.
    // Locate that height on the physical floor, within the same cell.
    const float* normal = landing.plane.normal;
    if (aboveContact < 0.f || normal[2] >= 1.f) return false;
    const float dx = center[0] - highest[0], dy = center[1] - highest[1];
    const float downhill = normal[0] * dx + normal[1] * dy;
    const float drop = aboveContact * normal[2];
    if (downhill < drop) return false;
    const float t = drop / downhill;
    vec3_t offset{t * dx, t * dy, -aboveContact};
    const auto& cell = support.model->hulls[3];
    for (int i = 0; i < 3; ++i)
    {
        const float distance = support.rotated ? _DotProduct(support.axes[i], offset) : offset[i];
        if (fabsf(distance) > cell.clip_maxs[i] + ContactBias) return false;
    }
    vec3_t contact{highest[0] + offset[0], highest[1] + offset[1], 0};
    return support.Sample(contact) && fabsf(contact[2] - feet) <= ContactBias;
}
}
