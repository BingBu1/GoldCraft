// SPDX-License-Identifier: GPL-3.0-or-later
#if defined _siren_terrain_included
    #endinput
#endif
#define _siren_terrain_included

// Cache model-space sequence bounds at precache. The game uses hull 1 for
// every strip: unlike hull 2 its dimensions are stable across scenario maps.
enum _:SirenSpace { Float:Back, Float:Front, Float:LeftEdge, Float:RightEdge, Float:TallTop };
// ReHLDS gHullMins/Maxs[HULL_HEAD], with the actor origin at the floor.
const Float:SirenDuckRadius = 16.0;
const Float:SirenDuckHeight = 36.0;

stock bool:SirenDuckTrace(ent, const Float:start[3], const Float:end[3], trace)
{
    new Float:a[3], Float:b[3], Float:fraction;
    xs_vec_copy(start,a);
    xs_vec_copy(end,b);
    a[2] += SirenDuckHeight*0.5;
    b[2] += SirenDuckHeight*0.5;
    rg_trace_hull(a,b,DONT_IGNORE_MONSTERS,HULL_HEAD,ent,trace);
    get_tr2(trace,TR_flFraction,fraction);
    return fraction >= 1.0 && !get_tr2(trace,TR_StartSolid) && !get_tr2(trace,TR_AllSolid);
}

stock bool:SirenDuckStep(ent, const Float:p[3], const Float:next[3], trace)
{
    if (floatabs(next[2]-p[2]) < 0.1) return SirenDuckTrace(ent,p,next,trace);
    new Float:corner[3];
    if (next[2] > p[2]) { xs_vec_copy(p,corner); corner[2] = next[2]; }
    else { xs_vec_copy(next,corner); corner[2] = p[2]; }
    return SirenDuckTrace(ent,p,corner,trace) && SirenDuckTrace(ent,corner,next,trace);
}

stock bool:SirenClear(ent, const Float:p[3], const Float:fwd[3], const space[SirenSpace],
    Float:travel, Float:bottom, Float:top, trace)
{
    new rows = max(1, floatround((space[RightEdge]-space[LeftEdge])/32.0, floatround_ceil));
    new layers = max(1, floatround((top-bottom)/72.0, floatround_ceil));
    new Float:rowStep = (space[RightEdge]-space[LeftEdge])/float(rows);
    new Float:zStep = (layers > 1) ? (top-bottom-72.0)/float(layers-1) : 0.0;
    new Float:from[3], Float:to[3], Float:fraction;
    for (new row; row < rows; row++)
    {
        new Float:side = space[LeftEdge]+(float(row)+0.5)*rowStep;
        from[0] = p[0]+space[Back]*fwd[0]-side*fwd[1];
        from[1] = p[1]+space[Back]*fwd[1]+side*fwd[0];
        to[0] = from[0]+(space[Front]-space[Back]+travel)*fwd[0];
        to[1] = from[1]+(space[Front]-space[Back]+travel)*fwd[1];
        for (new layer; layer < layers; layer++)
        {
            from[2] = to[2] = p[2]+bottom+36.0+float(layer)*zStep;
            rg_trace_hull(from, to, DONT_IGNORE_MONSTERS, HULL_HUMAN, ent, trace);
            get_tr2(trace, TR_flFraction, fraction);
            if (fraction < 1.0 || get_tr2(trace, TR_StartSolid) || get_tr2(trace, TR_AllSolid)) return false;
        }
    }
    return true;
}

// Sample the ground under the hips and both ends of the swept foot contacts.
// Preserve small steps and stop before a foot reaches a ledge or a steep face.
stock bool:SirenFooting(ent, Float:next[3], const Float:fwd[3], trace, bool:compact = false)
{
    static const Float:feet[][2] = { {0.0,0.0}, {56.0,42.0}, {56.0,-42.0}, {-52.0,42.0}, {-52.0,-42.0} };
    new Float:from[3], Float:to[3], Float:normal[3], Float:hit[3], Float:fraction;
    new Float:highest = next[2]-20.0, Float:lowest = next[2]+20.0;
    new Float:span = compact ? 0.2 : 1.0;
    for (new i; i<sizeof feet; i++)
    {
        from[0] = to[0] = next[0]+span*(feet[i][0]*fwd[0]-feet[i][1]*fwd[1]);
        from[1] = to[1] = next[1]+span*(feet[i][0]*fwd[1]+feet[i][1]*fwd[0]);
        from[2] = next[2]+18.0;
        to[2] = next[2]-19.0;
        rg_trace_line(from, to, IGNORE_MONSTERS, ent, trace);
        get_tr2(trace, TR_flFraction, fraction);
        get_tr2(trace, TR_vecPlaneNormal, normal);
        if (fraction >= 1.0 || normal[2] < 0.70 || get_tr2(trace, TR_StartSolid)) return false;
        get_tr2(trace, TR_vecEndPos, hit);
        highest = floatmax(highest, hit[2]);
        lowest = floatmin(lowest, hit[2]);
    }
    if (highest-lowest > 18.0) return false;
    next[2] = highest+1.0;
    return true;
}

stock bool:SirenCanStand(ent, const Float:p[3], const Float:fwd[3], const space[SirenSpace],
    Float:travel, trace)
{
    new Float:support[3];
    xs_vec_copy(p,support);
    return SirenFooting(ent,support,fwd,trace) && SirenClear(ent,p,fwd,space,travel,0.0,space[TallTop],trace);
}

// Fold the blocking hull independently of the visible arms and horns.
stock Float:SirenTransitionHeight(Float:t, const space[SirenSpace])
{
    t = floatclamp(t,0.0,1.0);
    return space[TallTop]+(SirenDuckHeight-space[TallTop])*t*t*(3.0-2.0*t);
}
