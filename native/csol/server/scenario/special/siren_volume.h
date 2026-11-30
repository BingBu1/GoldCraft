// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../core/scenario_playerclip_models.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace csol::siren
{
// Split only tetrahedra crossing a BSP partition. Testing the six tetrahedra
// of a box against hull zero includes thin, off-centre brushes and excludes
// CLIP volumes compiled exclusively into the three player collision hulls.
using Tetra = std::array<Vector, 4>;

inline bool InSolid(const hull_t& hull, int node, const Tetra& vertices)
{
    while (node >= 0)
    {
        const auto& split = hull.clipnodes[node];
        const auto& plane = hull.planes[split.planenum];
        std::array<int, 4> front{}, back{};
        std::array<float, 4> d;
        int nf = 0, nb = 0;
        for (int i = 0; i < 4; ++i)
        {
            d[i] = DotProduct(vertices[i], Vector(plane.normal)) - plane.dist;
            if (d[i] >= 0) front[nf++] = i;
            else back[nb++] = i;
        }
        if (!nb || !nf) { node = split.children[nb ? 1 : 0]; continue; }
        const int positive = split.children[0], negative = split.children[1];
        if (positive == CONTENTS_SOLID || negative == CONTENTS_SOLID) return true;
        if (positive < 0 && negative < 0) return false;
        const auto cut = [&](int a, int b)
        {
            return vertices[a] + (vertices[b] - vertices[a]) * (d[a] / (d[a] - d[b]));
        };
        if (nf != 2)
        {
            const bool singleFront = nf == 1;
            const int a = singleFront ? front[0] : back[0];
            const auto& others = singleFront ? back : front;
            const Vector p = cut(a, others[0]), q = cut(a, others[1]), r = cut(a, others[2]);
            const int small = singleFront ? positive : negative, large = singleFront ? negative : positive;
            if (small >= 0 && InSolid(hull, small, {vertices[a], p, q, r})) return true;
            if (large < 0) return false;
            const auto &b = vertices[others[0]], &c = vertices[others[1]], &e = vertices[others[2]];
            return InSolid(hull, large, {b,c,e,p}) || InSolid(hull, large, {c,e,p,q}) ||
                InSolid(hull, large, {e,p,q,r});
        }
        const auto a = front[0], b = front[1], c = back[0], e = back[1];
        const Vector ac = cut(a,c), ae = cut(a,e), bc = cut(b,c), be = cut(b,e);
        const auto prism = [&](int child, const Vector& v, const Vector& p, const Vector& q,
                               const Vector& w, const Vector& r, const Vector& s)
        {
            return child >= 0 && (InSolid(hull,child,{v,p,q,w}) ||
                InSolid(hull,child,{p,q,w,r}) || InSolid(hull,child,{q,w,r,s}));
        };
        return prism(positive,vertices[a],ac,ae,vertices[b],bc,be) ||
               prism(negative,vertices[c],ac,bc,vertices[e],ae,be);
    }
    return node == CONTENTS_SOLID;
}

struct BodyBox
{
    Vector corner;
    std::array<Vector, 3> edges;

    bool Intersects(const hull_t& hull) const
    {
        const auto opposite = corner + edges[0] + edges[1] + edges[2];
        for (int i = 0; i < 3; ++i)
        {
            const auto u = corner + edges[i];
            for (int j = 0; j < 3; ++j)
                if (i != j && InSolid(hull, hull.firstclipnode, {corner,u,u+edges[j],opposite})) return true;
        }
        return false;
    }

    bool SweptInto(const hull_t& hull, const Vector& delta) const
    {
        if (Intersects(hull)) return true;
        // The swept volume adds a prism at each outward-facing moving face.
        for (int i = 0; i < 3; ++i)
        {
            const float speed = DotProduct(delta, edges[i]);
            if (speed == 0) continue;
            const BodyBox face{speed > 0 ? corner + edges[i] : corner,
                {edges[(i+1)%3], edges[(i+2)%3], delta}};
            if (face.Intersects(hull)) return true;
        }
        return false;
    }
};

// Exact contact for the axis-aligned foot hull used by Terrain::Duck when
// a player-only clip brush masks the engine trace. absmin/absmax include a
// link margin, so use the entity's actual mins and maxs for the narrow phase.
inline float FootContact(const BodyBox& feet, const Vector& delta, const entvars_t& v)
{
    float enter = 0, leave = 1;
    for (int axis = 0; axis < 3; ++axis)
    {
        const float low = v.origin[axis] + v.mins[axis] - feet.corner[axis] - feet.edges[axis][axis];
        const float high = v.origin[axis] + v.maxs[axis] - feet.corner[axis];
        if (delta[axis] == 0)
        {
            if (low >= 0 || high <= 0) return 1;
            continue;
        }
        const float a = low / delta[axis], b = high / delta[axis];
        enter = std::max(enter,std::min(a,b));
        leave = std::min(leave,std::max(a,b));
        if (enter >= leave) return 1;
    }
    return enter;
}

inline bool PhysicalSpace(const ModelData& model, const BodyBox& box, const Vector& delta,
                          const edict_t* skip, bool includeActors, int* footBlocker = nullptr)
{
    if (footBlocker) *footBlocker = 0;
    int nearestActor = 0;
    float firstContact = 1;
    const auto scene = CSOL_ScenarioBrushScene(*model.collision);
    if (!scene.world || !scene.entities || box.SweptInto(*scene.world, delta)) return false;
    Vector low = box.corner, high = low;
    for (int i = 0; i < 3; ++i)
    {
        for (const auto& edge : box.edges)
        {
            low[i] += std::min(0.f,edge[i]);
            high[i] += std::max(0.f,edge[i]);
        }
        low[i] += std::min(0.f,delta[i]);
        high[i] += std::max(0.f,delta[i]);
    }
    for (int i = 1; i < scene.count; ++i)
    {
        const auto& ent = scene.entities[i];
        const auto& v = ent.v;
        if (ent.free || &ent == skip || v.solid <= SOLID_TRIGGER ||
            (v.flags & (FL_KILLME | FL_MONSTERCLIP))) continue;
        if (v.solid != SOLID_BSP && !includeActors && v.movetype != MOVETYPE_PUSHSTEP) continue;
        if (low.x >= v.absmax.x || low.y >= v.absmax.y || low.z >= v.absmax.z ||
            high.x <= v.absmin.x || high.y <= v.absmin.y || high.z <= v.absmin.z) continue;
        if (v.solid != SOLID_BSP)
        {
            if (v.solid != SOLID_BBOX && v.solid != SOLID_SLIDEBOX) continue;
            if (!footBlocker) return false;
            const float entry = FootContact(box,delta,v);
            if (entry < firstContact)
            {
                firstContact = entry;
                nearestActor = i;
            }
            continue;
        }
        const auto* hull = CSOL_ScenarioSolidHull(*model.collision, v.modelindex);
        if (!hull) return false;
        BodyBox local = box;
        local.corner = box.corner - v.origin;
        Vector movement = delta;
        if (v.angles != g_vecZero)
        {
            Vector forward, right, up;
            AngleVectors(v.angles, forward, right, up);
            const auto rotate = [&](const Vector& p)
            { return Vector(DotProduct(p,forward),-DotProduct(p,right),DotProduct(p,up)); };
            local.corner = rotate(local.corner);
            for (auto& edge : local.edges) edge = rotate(edge);
            movement = rotate(movement);
        }
        if (local.SweptInto(*hull, movement)) return false;
    }
    if (footBlocker) *footBlocker = nearestActor;
    return !nearestActor;
}
}
