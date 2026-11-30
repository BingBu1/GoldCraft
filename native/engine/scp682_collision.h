// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// ReHLDS engine-local. A yaw-dependent 682 torso is wider than a standing
// player but much shorter than the imported scenario large hull.
namespace csol::reptile
{
inline bool Body(const edict_t* actor, const float* mins, const float* maxs)
{
    if (!actor || mins != actor->v.mins || maxs != actor->v.maxs ||
        !(actor->v.flags & FL_MONSTER) || actor->v.solid != SOLID_SLIDEBOX ||
        mins[2] != 0.f || maxs[2] != 56.f) return false;
    // Only the authored body from Hull(yaw). Also bounds the number of clips
    // when a plugin resizes or reuses the entity.
    const float x = maxs[0] - mins[0], y = maxs[1] - mins[1];
    return x >= 32.f && x <= 81.f && y >= 32.f && y <= 81.f &&
        !Q_strcmp(STRING(actor->v.classname), "monster_scp682");
}

struct Centers
{
    float first, step;
    int count;

    Centers(float center, float extent, float radius)
    {
        const float spread = Q_max(0.f, extent - radius);
        count = 1 + static_cast<int>(ceilf(spread / radius));
        first = center - spread;
        step = count > 1 ? 2.f * spread / (count - 1) : 0.f;
    }
};

// Use the BSP's pre-expanded duck clipnodes. Adjacent cells overlap or touch,
// so slender obstacles between the ends of the body are included. Endpoints
// returned to the physics code are always positions of the moving entity.
inline trace_t Clip(edict_t* brush, const float* start, const float* mins,
                    const float* maxs, const float* end)
{
    model_t* model = Mod_Handle(brush->v.modelindex);
    hull_t* hull = &model->hulls[3];
    const int slot = NUM_FOR_EDICT(brush);
    vec3_t center, extent, from, to;
    for (int i = 0; i < 3; ++i)
    {
        center[i] = (mins[i] + maxs[i]) * .5f;
        extent[i] = (maxs[i] - mins[i]) * .5f;
    }
    VectorSubtract(start, brush->v.origin, from);
    VectorSubtract(end, brush->v.origin, to);
    const bool rotated = !VectorIsZero(brush->v.angles);
    vec3_t axes[3];
    if (rotated)
    {
        AngleVectors(brush->v.angles, axes[0], axes[1], axes[2]);
        VectorNegate(axes[1], axes[1]);
        vec3_t localCenter, localExtent, localFrom, localTo;
        for (int i = 0; i < 3; ++i)
        {
            localCenter[i] = _DotProduct(axes[i], center);
            localExtent[i] = fabsf(axes[i][0])*extent[0] + fabsf(axes[i][1])*extent[1] + fabsf(axes[i][2])*extent[2];
            localFrom[i] = _DotProduct(axes[i], from);
            localTo[i] = _DotProduct(axes[i], to);
        }
        VectorCopy(localCenter, center);
        VectorCopy(localExtent, extent);
        VectorCopy(localFrom, from);
        VectorCopy(localTo, to);
    }
    const Centers x(center[0], extent[0], hull->clip_maxs[0]);
    const Centers y(center[1], extent[1], hull->clip_maxs[1]);
    const Centers z(center[2], extent[2], hull->clip_maxs[2]);
    const bool stationary = VectorCompare(start, end);
    trace_t result{};
    result.fraction = 1.f;
    VectorCopy(end, result.endpos);
    for (int k = 0; k < z.count; ++k)
        for (int j = 0; j < y.count; ++j)
            for (int i = 0; i < x.count; ++i)
            {
                const vec3_t offset{x.first+i*x.step, y.first+j*y.step, z.first+k*z.step};
                vec3_t a, b;
                VectorAdd(from, offset, a);
                if (stationary)
                {
                    int contents;
                    if (!GoldCraft_MapContents(slot, model, hull, a, contents))
                        contents = SV_HullPointContents(hull, hull->firstclipnode, a);
                    if (contents == CONTENTS_SOLID)
                    {
                        result.ent = brush;
                        result.startsolid = result.allsolid = TRUE;
                        return result;
                    }
                    if (contents == CONTENTS_EMPTY) result.inopen = TRUE;
                    else if (contents != CONTENTS_TRANSLUCENT) result.inwater = TRUE;
                    continue;
                }
                VectorAdd(to, offset, b);
                trace_t hit{};
                hit.fraction = 1.f;
                hit.allsolid = TRUE;
                if (!GoldCraft_MapTrace(slot, model, hull, a, b, &hit))
                    SV_RecursiveHullCheck(hull, hull->firstclipnode, 0.f, 1.f, a, b, &hit);
                result.startsolid |= hit.startsolid;
                result.allsolid |= hit.allsolid;
                result.inopen |= hit.inopen;
                result.inwater |= hit.inwater;
                if (hit.fraction < result.fraction)
                {
                    result.fraction = hit.fraction;
                    result.plane = hit.plane;
                    result.plane.dist -= _DotProduct(offset, hit.plane.normal);
                }
            }
    if (result.fraction < 1.f)
    {
        if (rotated)
        {
            vec3_t normal;
            VectorCopy(result.plane.normal, normal);
            for (int i = 0; i < 3; ++i)
                result.plane.normal[i] = axes[0][i]*normal[0] + axes[1][i]*normal[1] + axes[2][i]*normal[2];
        }
        for (int i = 0; i < 3; ++i)
            result.endpos[i] = start[i] + (end[i] - start[i]) * result.fraction;
    }
    if (result.startsolid || result.fraction < 1.f) result.ent = brush;
    return result;
}
}
