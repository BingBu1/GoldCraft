// SPDX-License-Identifier: GPL-3.0-or-later
#if defined _siren_terrain_included
    #endinput
#endif
#define _siren_terrain_included

// Cache model-space sequence bounds at precache. The game uses hull 1 for
// every strip: unlike hull 2 its dimensions are stable across scenario maps.
enum _:SirenSpace { Float:Back, Float:Front, Float:LeftEdge, Float:RightEdge, Float:LowTop, Float:TallTop };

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
stock bool:SirenFooting(ent, Float:next[3], const Float:fwd[3], trace)
{
    static const Float:feet[][2] = { {0.0,0.0}, {56.0,42.0}, {56.0,-42.0}, {-52.0,42.0}, {-52.0,-42.0} };
    new Float:from[3], Float:to[3], Float:normal[3], Float:hit[3], Float:fraction;
    new Float:highest = next[2]-20.0, Float:lowest = next[2]+20.0;
    for (new i; i<sizeof feet; i++)
    {
        from[0] = to[0] = next[0]+feet[i][0]*fwd[0]-feet[i][1]*fwd[1];
        from[1] = to[1] = next[1]+feet[i][0]*fwd[1]+feet[i][1]*fwd[0];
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

// Upper envelope measured from the authored sit at eight-frame intervals.
// The padding allows for Studio interpolation and the transition into a stride.
stock Float:SirenTransitionHeight(Float:t, const space[SirenSpace])
{
    static const Float:heights[] = { 439.0,439.0,436.0,427.0,409.0,381.0,341.0,290.0,
        234.0,181.0,141.0,125.0,125.0,125.0,125.0 };
    new Float:k = floatclamp(t,0.0,1.0)*float(sizeof heights-1);
    new i = min(floatround(k,floatround_floor),sizeof heights-2);
    return floatclamp(heights[i]+(heights[i+1]-heights[i])*(k-float(i)),space[LowTop],space[TallTop]);
}
