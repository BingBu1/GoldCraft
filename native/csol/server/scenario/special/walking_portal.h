// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../core/scenario_nav_portal.h"
#include "game_shared/bot/nav_area.h"

namespace csol::special
{
inline bool JumpPortal(const CNavArea& from, const CNavArea& to)
{
    return ((from.GetAttributes() | to.GetAttributes()) & NAV_JUMP) != 0;
}

// A narrow NAV_JUMP strip can interpolate the entire height of a ledge over
// one mesh cell. Its low end can still be a real walking entrance to a ramp.
inline bool CanWalkStrip(const CNavArea& area, int direction, const Vector& crossing)
{
    if (!(area.GetAttributes() & NAV_JUMP)) return true;
    const int axis = (direction == EAST || direction == WEST) ? 0 : 1;
    const auto& bounds = *area.GetExtent();
    if (bounds.hi[axis] - bounds.lo[axis] > GenerationStepSize) return true;
    Vector low = crossing, high = crossing;
    low[axis] = bounds.lo[axis];
    high[axis] = bounds.hi[axis];
    const float rise = area.GetZ(&high) - area.GetZ(&low);
    return (direction == EAST || direction == SOUTH ? rise : -rise) <= StepHeight;
}

// Both A* and waypoint construction call this for marked ground links. Start
// near the middle, then try the other original lateral samples. No engine
// callbacks or random draws are needed while the SDK open list is borrowed.
inline bool WalkingPortal(const CNavArea& from, const CNavArea& to, int direction, Vector& point)
{
    CSOLScenarioPortalRange range;
    if (!CSOL_ScenarioPortalRange(from, to, direction, range)) return false;
    constexpr int samples[] = {4, 5, 3, 6, 2, 7, 1, 8, 0, 9};
    for (int index : samples)
    {
        Vector candidate;
        range.Point(index, candidate);
        if (to.GetZ(&candidate) - from.GetZ(&candidate) <= StepHeight &&
            CanWalkStrip(from, direction, candidate) && CanWalkStrip(to, direction, candidate))
        {
            point.x = candidate.x;
            point.y = candidate.y;
            return true;
        }
        if (range.span == 0.0f) break;
    }
    return false;
}
}
