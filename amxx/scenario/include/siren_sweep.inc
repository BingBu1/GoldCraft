// SPDX-License-Identifier: GPL-3.0-or-later
#if defined _siren_sweep_included
    #endinput
#endif
#define _siren_sweep_included

const MaxSweepPoses = 63; // Up to 32 authored poses plus their midpoints.
const Float:SweepThickness = 8.0;

// Event 4 belongs to the custom crouch_attack sequence. Each record carries
// three model-space positions in game units: elbow, wrist, distal fingertip.
stock bool:ReadSirenSweep(file, base, Float:poses[][3][3], &count, &Float:startTime,
    &Float:sampleRate, Float:boundsMin[3], Float:boundsMax[3])
{
    new events = ReadStudioInt(file,base+48), table = ReadStudioInt(file,base+52);
    new frames = ReadStudioInt(file,base+56), lastFrame = -1;
    new Float:fps = Float:ReadStudioInt(file,base+32);
    for (new i; i<events; i++)
    {
        new at = table+76*i;
        if (ReadStudioInt(file,at+4) != 4) continue;
        new frame = ReadStudioInt(file,at), slot = count ? count+1 : 0;
        if (slot >= MaxSweepPoses || frame < 0 || frame >= frames ||
            (count && frame != lastFrame+1)) return false;
        new data[65], pos, consumed;
        fseek(file,at+12,SEEK_SET);
        fread_blocks(file,data,64,BLOCK_BYTE);
        if (strlen(data) >= 64) return false;
        for (new point; point<3; point++) for (new axis; axis<3; axis++)
        {
            new value = strtol(data[pos],consumed,10);
            if (!consumed || value < -2048 || value > 2048) return false;
            pos += consumed;
            poses[slot][point][axis] = float(value);
            if (count)
                poses[slot-1][point][axis] = (poses[slot-2][point][axis]+float(value))*0.5;
            if (!count && !point) boundsMin[axis] = boundsMax[axis] = float(value);
            else
            {
                boundsMin[axis] = floatmin(boundsMin[axis],float(value));
                boundsMax[axis] = floatmax(boundsMax[axis],float(value));
            }
        }
        if (data[pos]) return false;
        if (!count) startTime = float(frame)/fps;
        lastFrame = frame;
        count = slot+1;
    }
    sampleRate = fps*2.0;
    return count >= 3;
}

stock SweepWorldPoint(const Float:p[3], const Float:fwd[3], const Float:local[3], Float:out[3])
{
    out[0] = p[0]+local[0]*fwd[0]-local[1]*fwd[1];
    out[1] = p[1]+local[0]*fwd[1]+local[1]*fwd[0];
    out[2] = p[2]+local[2];
}

// Clip the animated limb segment to the player's current standing or ducked
// hull, expanded by the limb thickness. Trace cover to the actual hull surface.
stock bool:SweepContact(const Float:a[3], const Float:b[3], const Float:lo[3],
    const Float:hi[3], Float:contact[3])
{
    new Float:enter = 0.0, Float:leave = 1.0, Float:d[3];
    xs_vec_sub(b,a,d);
    for (new axis; axis<3; axis++)
    {
        new Float:low = lo[axis]-SweepThickness-a[axis], Float:high = hi[axis]+SweepThickness-a[axis];
        if (floatabs(d[axis]) < 0.0001)
        {
            if (low > 0.0 || high < 0.0) return false;
            continue;
        }
        new Float:t0 = low/d[axis], Float:t1 = high/d[axis];
        enter = floatmax(enter,floatmin(t0,t1));
        leave = floatmin(leave,floatmax(t0,t1));
        if (enter > leave) return false;
    }
    for (new axis; axis<3; axis++)
        contact[axis] = floatclamp(a[axis]+d[axis]*enter,lo[axis],hi[axis]);
    return true;
}

stock bool:SweepVisible(ent, id, Float:from[3], Float:to[3], trace)
{
    rg_trace_line(from,to,DONT_IGNORE_MONSTERS,ent,trace);
    new Float:fraction;
    get_tr2(trace,TR_flFraction,fraction);
    return !get_tr2(trace,TR_StartSolid) && !get_tr2(trace,TR_AllSolid) &&
        (fraction >= 1.0 || get_tr2(trace,TR_pHit) == id);
}
