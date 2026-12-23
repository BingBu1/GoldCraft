// SPDX-License-Identifier: GPL-3.0-or-later
// Read-only, bounded MG3 shot samples for the dedicated single-client loopback fixture.
#include <amxmodx>
#include <fakemeta>
#include <reapi>

const LIMIT = 96;
enum _:Shot
{
    Seed, Before, Accuracy, OnGround, VelocityX, VelocityY, OffsetX, OffsetY
}
new samples[LIMIT][Shot], total, errors, userId, item, serial, weapon, eventId;
new bool:armed, bool:pending, bool:observed;
new startClip, startAccuracy, commandSeed, buttons;

public plugin_init()
{
    register_plugin("Scenario MG3 motion samples", "1", "GoldCraft");
    new address[32], map[32];
    get_cvar_string("ip", address, charsmax(address));
    get_mapname(map, charsmax(map));
    if (!is_dedicated_server() || !equal(address, "127.0.0.1") || !equal(map, "zs_deadend")) return;
    register_srvcmd("gc_mg_motion", "Control");
    register_forward(FM_CmdStart, "BeginCommand");
    register_forward(FM_PlaybackEvent, "AfterEvent", 1);
    register_forward(FM_CmdEnd, "EndCommand");
}

bool:SameOwner()
{
    return is_user_alive(1) && get_user_userid(1) == userId && get_member(1, m_pActiveItem) == item &&
        item > MaxClients && pev_valid(item) == 2 && pev_serial(item) == serial &&
        get_member(item, m_iId) == weapon;
}

public Control()
{
    new op[16], value[16];
    read_argv(1, op, charsmax(op));
    if (equal(op, "start") && !armed && get_playersnum(1) == 1 && is_user_alive(1) &&
        !is_user_bot(1) && !is_user_hltv(1))
    {
        new address[32];
        get_user_ip(1, address, charsmax(address), true);
        if (equal(address, "127.0.0.1") && get_cvar_num("csol_game_mode") == 2)
        {
            userId = get_user_userid(1);
            item = get_member(1, m_pActiveItem);
            if (item > MaxClients && pev_valid(item) == 2)
            {
                weapon = get_member(item, m_iId);
                serial = pev_serial(item);
                if ((weapon == 45 || weapon == 77) && SameOwner())
                {
                    total = errors = eventId = 0;
                    observed = pending = false;
                    armed = true;
                }
            }
        }
    }
    else if (equal(op, "stop") && armed)
    {
        if (pending || !SameOwner() || get_playersnum(1) != 1 || get_cvar_num("csol_game_mode") != 2)
            ++errors;
        armed = pending = false;
    }
    else if (equal(op, "read") && !armed && !errors && read_argc() == 3)
    {
        read_argv(2, value, charsmax(value));
        new i = str_to_num(value);
        if (is_str_num(value) && i >= 0 && i < total)
        {
            server_print("MPVECTOR i=%d g=%d s=%d clip=%d acc=%d ground=%d vx=%d vy=%d x=%d y=%d",
                i, weapon, samples[i][Seed], samples[i][Before], samples[i][Accuracy], samples[i][OnGround],
                samples[i][VelocityX], samples[i][VelocityY], samples[i][OffsetX], samples[i][OffsetY]);
            return PLUGIN_HANDLED;
        }
    }
    server_print("MOTION active=%d gun=%d count=%d errors=%d event=%d", armed, weapon, total, errors, eventId);
    return PLUGIN_HANDLED;
}

public BeginCommand(id, cmd, seed)
{
    if (!armed || id != 1) return FMRES_IGNORED;
    if (pending || !SameOwner())
    {
        pending = false;
        ++errors;
        return FMRES_IGNORED;
    }
    commandSeed = seed;
    buttons = get_uc(cmd, UC_Buttons);
    startClip = get_member(item, m_Weapon_iClip);
    startAccuracy = get_member(item, m_Weapon_flAccuracy);
    pending = true;
    observed = false;
    return FMRES_IGNORED;
}

public AfterEvent(flags, id, event, Float:delay, const Float:origin[3], const Float:angles[3],
    Float:x, Float:y, i1, i2, b1, b2)
{
    if (!armed || id != 1) return FMRES_IGNORED;
    if (!pending || observed || total >= LIMIT || !(buttons & IN_ATTACK) || !SameOwner() ||
        flags != FEV_NOTHOST || !event || (eventId && event != eventId) || delay != 0.0 || b1 || b2 ||
        startClip < 1 || startClip > 200 || get_member(item, m_Weapon_iClip) != startClip - 1)
    {
        ++errors;
        return FMRES_IGNORED;
    }
    new Float:velocity[3];
    pev(id, pev_velocity, velocity);
    eventId = event;
    samples[total][Seed] = commandSeed;
    samples[total][Before] = startClip;
    samples[total][Accuracy] = startAccuracy;
    samples[total][OnGround] = (pev(id, pev_flags) & FL_ONGROUND) != 0;
    samples[total][VelocityX] = _:velocity[0];
    samples[total][VelocityY] = _:velocity[1];
    samples[total][OffsetX] = _:x;
    samples[total][OffsetY] = _:y;
    observed = true;
    return FMRES_IGNORED;
}

public EndCommand(id)
{
    if (!armed || id != 1 || !pending) return FMRES_IGNORED;
    pending = false;
    if (!SameOwner() || get_member(item, m_Weapon_iClip) != startClip - _:observed) ++errors;
    else if (observed) ++total;
    return FMRES_IGNORED;
}
