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

enum class Clearance { Open, LowCeiling, SideBlocked };
inline constexpr float MaxWalkGrade = 1.020205f; // sqrt(1 - .7^2) / .7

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
        // A player hull can stop at CLIP before the first actual blocker.
        // Never use a clip-only hit as either a solid or proof of clear space.
        if (tr.pHit && !tr.pHit->free && tr.pHit != skip &&
            (tr.pHit->v.solid == SOLID_BBOX || tr.pHit->v.solid == SOLID_SLIDEBOX) &&
            !(tr.pHit->v.flags & (FL_MONSTERCLIP | FL_KILLME)) &&
            (actors || tr.pHit->v.movetype == MOVETYPE_PUSHSTEP))
        {
            if (blocker) *blocker = tr.pHit;
            return false;
        }
        const BodyBox feet{a - Vector(16,16,0), {Vector(32,0,0),Vector(0,32,0),Vector(0,0,36)}};
        int actor = 0;
        const bool clear = PhysicalSpace(model, feet, b-a, skip, actors, blocker ? &actor : nullptr);
        if (!guard.Current()) return false;
        if (blocker && actor) *blocker = INDEXENT(actor);
        return clear;
    }

    bool Step(const Vector& a, const Vector& b, edict_t** blocker = nullptr) const
    {
        if (std::abs(b.z - a.z) < .1f) return Duck(a,b,true,blocker);
        Vector corner = b.z > a.z ? a : b;
        corner.z = std::max(a.z, b.z);
        return Duck(a,corner,true,blocker) && Duck(corner,b,true,blocker);
    }

    bool Footing(Vector& at) const
    {
        // This is the same world-aligned 32-unit foot hull that Step sweeps.
        // Its high corner stays on the ramp when the monster turns in place.
        constexpr float half = 16, step = 18;
        constexpr float diagonal = 1.414214f * half;
        const Vector pads[] = {{0,0,0},{half,half,0},{half,-half,0},
                               {-half,half,0},{-half,-half,0}};
        float highest = 0;
        Vector center, normal;
        for (const Vector& pad : pads)
        {
            TraceResult tr{};
            const Vector p = at + pad;
            UTIL_TraceLine(p + Vector(0,0,step), p - Vector(0,0,step+1+2*diagonal*MaxWalkGrade),
                           ignore_monsters, skip, &tr);
            if (!guard.Current() || tr.fStartSolid || tr.fAllSolid || tr.flFraction >= 1 ||
                tr.vecPlaneNormal.z <= .7f || (tr.pHit && tr.pHit->v.solid != SOLID_BSP)) return false;
            if (pad.x == 0)
            {
                highest = tr.vecEndPos.z;
                center = tr.vecEndPos;
                normal = tr.vecPlaneNormal;
            }
            else
            {
                // At the foot or crest the centre and corner can be on two
                // different walkable faces. Reject unsupported ledges using
                // both tangent planes, so a continuous ramp still qualifies.
                const Vector span = tr.vecEndPos - center;
                const float residual = std::min(std::abs(DotProduct(normal,span)/normal.z),
                    std::abs(DotProduct(tr.vecPlaneNormal,span)/tr.vecPlaneNormal.z));
                if (residual > step) return false;
            }
            highest = std::max(highest,tr.vecEndPos.z);
        }
        const float landed = highest + 1;
        if (std::abs(landed-at.z) > step+1) return false;
        at.z = landed;
        return true;
    }

    BodyBox UprightBox(const Vector& at, const Vector& f, float bottom, float top) const
    {
        const auto& lo = model.hullMin;
        const auto& hi = model.hullMax;
        const Vector side(-f.y, f.x, 0);
        return {FromLocal(at,f,{lo.x,lo.y,bottom}),
            {f*(hi.x-lo.x),side*(hi.y-lo.y),Vector(0,0,top-bottom)}};
    }

    BodyBox LegBox(const Vector& at, float bottom, float top) const
    {
        return {at + Vector(-16,-16,bottom),
            {Vector(32,0,0),Vector(0,32,0),Vector(0,0,top-bottom)}};
    }

    bool Standing(const Vector& at, const Vector& f, const Vector& delta = g_vecZero,
                  bool actors = false) const
    {
        if (!guard.Current()) return false;
        // The outer corners of the walking envelope can reach into an uphill
        // face before the feet arrive. Test the leg column below that reach.
        const float top = model.standMax.z;
        if (PhysicalSpace(model,UprightBox(at,f,18,top),delta,skip,actors)) return true;
        const auto& lo = model.hullMin;
        const auto& hi = model.hullMax;
        const float reach = std::hypot(std::max(-lo.x,hi.x),std::max(-lo.y,hi.y));
        const float shin = std::min(top,18.f+reach*MaxWalkGrade);
        return guard.Current() && PhysicalSpace(model,LegBox(at,18,shin),delta,skip,actors) &&
            PhysicalSpace(model,UprightBox(at,f,shin,top),delta,skip,actors);
    }

    Clearance Passage(const Vector& at, const Vector& facing, bool placing = false) const
    {
        if (Standing(at,facing,g_vecZero,placing)) return Clearance::Open;
        if (!guard.Current()) return Clearance::SideBlocked;
        // A blocked shoulder at spawn is occupied space, never a signal
        // to crouch through a player. Walking has its own push resolution.
        if (placing && Standing(at,facing)) return Clearance::SideBlocked;
        if (!guard.Current()) return Clearance::SideBlocked;
        // A lateral ledge can touch a shoulder without covering the path.
        // Only commit to ducking where the foot corridor fits under a solid.
        const auto low = LegBox(at,18,36);
        const auto overhead = LegBox(at,36,model.standMax.z);
        if (!PhysicalSpace(model,low,g_vecZero,skip,false)) return Clearance::SideBlocked;
        if (!PhysicalSpace(model,overhead,g_vecZero,skip,false)) return Clearance::LowCeiling;
        const float footFront = 16*(std::abs(facing.x)+std::abs(facing.y));
        const Vector ahead = facing * std::max(0.f,model.hullMax.x-footFront);
        return PhysicalSpace(model,low,ahead,skip,false) && !PhysicalSpace(model,overhead,ahead,skip,false)
            ? Clearance::LowCeiling : Clearance::SideBlocked;
    }
};
}
