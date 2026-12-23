// SPDX-License-Identifier: GPL-3.0-or-later
// Local server console only. Observe outgoing CsoTime packets and fade colors.
// Equipment requests go through the ordinary shop and client selection commands.
#include <amxmodx>
#include <fakemeta>
#include <reapi>

new phase = -1, revision, challengeLow, challengeHigh, flags, packets, errors, entries;
new Float:remaining, Float:changed, Float:displayed;
new fades, white, alpha, fadeDuration, fadeHold;
new impulses, kicks, kickFlags, ownerState, updates;

public plugin_init()
{
    register_plugin("Scenario lighting receipt", "1", "GoldCraft");
    new address[32], map[32];
    get_cvar_string("ip", address, charsmax(address));
    get_mapname(map, charsmax(map));
    if (!is_dedicated_server() || !equal(address, "127.0.0.1") || !equal(map, "zs_deadend")) return;
    new clock = get_user_msgid("CsoTime"), fade = get_user_msgid("ScreenFade");
    if (!clock || !fade) return;
    register_message(clock, "Clock");
    register_message(fade, "Fade");
    new kick = get_user_msgid("CsoKick");
    if (kick) register_message(kick, "KickState");
    register_forward(FM_CmdStart, "Input");
    register_forward(FM_UpdateClientData, "PostData", true);
    register_srvcmd("gc_lighting_sample", "Sample");
}

DWord(i)
{
    return get_msg_arg_int(i) | (get_msg_arg_int(i+1) << 8) |
        (get_msg_arg_int(i+2) << 16) | (get_msg_arg_int(i+3) << 24);
}

public Input(id, cmd, seed)
{
    if (id == 1 && get_uc(cmd, UC_Impulse) == 100) ++impulses;
    return FMRES_IGNORED;
}

public PostData(id, weapons, cd)
{
    if (id == 1 && cd) {
        ownerState = get_cd(cd, CD_iUser4);
        ++updates;
    }
    return FMRES_IGNORED;
}

public KickState(msg, dest, id)
{
    if (id != 1 || get_msg_args() != 10 || get_msg_arg_int(1) != 1) return PLUGIN_CONTINUE;
    new next = get_msg_arg_int(2);
    if ((next & 4) && !(kickFlags & 4)) ++kicks;
    kickFlags = next;
    return PLUGIN_CONTINUE;
}

public Clock(msg, dest, id)
{
    if (id != 1) return PLUGIN_CONTINUE;
    if (get_msg_args() != 19 || get_msg_arg_int(1) != 1) {
        ++errors;
        return PLUGIN_CONTINUE;
    }
    new p = get_msg_arg_int(2), f = get_msg_arg_int(3);
    if (p > 4 || f > 3 || ((f & 2) && p != 2)) ++errors;
    new low = DWord(8), high = DWord(12);
    remaining = Float:DWord(16);
    if (p != phase || low != challengeLow || high != challengeHigh || ((f ^ flags) & 1)) {
        changed = get_gametime();
        displayed = remaining;
    }
    if (f & 2) ++entries;
    phase = p;
    flags = f;
    revision = DWord(4);
    challengeLow = low;
    challengeHigh = high;
    ++packets;
    return PLUGIN_CONTINUE;
}

public Fade(msg, dest, id)
{
    if (id != 1 || get_msg_args() != 7) return PLUGIN_CONTINUE;
    ++fades;
    if (get_msg_arg_int(4) == 255 && get_msg_arg_int(5) == 255 && get_msg_arg_int(6) == 255) {
        ++white;
        fadeDuration = get_msg_arg_int(1);
        fadeHold = get_msg_arg_int(2);
        alpha = get_msg_arg_int(7);
    }
    return PLUGIN_CONTINUE;
}

// A read-only server-console snapshot. Class scans only run on request.
// Keep the spent world entity distinct from a held or newly created flare.
ObserveFlare()
{
    new held[96], model[96], index, count, entity, serial, body, ground, trigger, worldModel, rounds;
    new Float:position[3], Float:origin[3], Float:angles[3];
    pev(1, pev_weaponmodel2, held, charsmax(held));
    get_entvar(1, var_origin, origin);
    get_entvar(1, var_v_angle, angles);
    while ((index = rg_find_ent_by_class(index, "weapon_cof_flare")))
    {
        if (pev_valid(index) != 2 || get_entvar(index, var_owner) > 0 ||
            (get_entvar(index, var_flags) & FL_KILLME)) continue;
        ++count;
        if (count != 1) continue;
        entity = index;
        serial = pev_serial(index);
        get_entvar(index, var_model, model, charsmax(model));
        worldModel = equal(model, "models/guest/cof/flare/w_flare.mdl");
        get_entvar(index, var_origin, position);
        body = get_entvar(index, var_body);
        rounds = get_member(index, m_Weapon_iClip);
        ground = !!(get_entvar(index, var_flags) & FL_ONGROUND);
        trigger = get_entvar(index, var_solid) == SOLID_TRIGGER;
    }
    server_print("FLARE held=%d lit=%d worlds=%d entity=%d serial=%d model=%d body=%d ground=%d trigger=%d stock=%d x=%d y=%d z=%d",
        equal(held, "models/guest/cof/flare/p_flare.mdl"), equal(held, "models/guest/cof/flare/p_flare_lit.mdl"),
        count, entity, serial, worldModel, body, ground, trigger, rounds,
        floatround(position[0]*8.0), floatround(position[1]*8.0), floatround(position[2]*8.0));
    server_print("VIEW ox=%d oy=%d oz=%d pitch=%d yaw=%d light=%d",
        floatround(origin[0]*8.0), floatround(origin[1]*8.0), floatround(origin[2]*8.0),
        floatround(angles[0]*100.0), floatround(angles[1]*100.0), get_cvar_num("csol_custom_night_player_lights"));
}

public Sample()
{
    if (get_playersnum(1) != 1 || !is_user_alive(1) || is_user_bot(1) || is_user_hltv(1) ||
        get_cvar_num("csol_game_mode") != 2) return PLUGIN_HANDLED;
    new address[32], op[16];
    get_user_ip(1, address, charsmax(address), true);
    if (!equal(address, "127.0.0.1")) return PLUGIN_HANDLED;
    read_argv(1, op, charsmax(op));
    if (equal(op, "world")) ObserveFlare();
    if (equal(op, "flash")) client_cmd(1, "flash");
    if (equal(op, "selectflash")) client_cmd(1, "weapon_flashbang");
    if (equal(op, "lantern")) client_cmd(1, "weapon_cof_lantern");
    if (equal(op, "flare")) client_cmd(1, "weapon_cof_flare");
    new active = get_member(1, m_pActiveItem), item, clip;
    if (active > MaxClients && pev_valid(active) == 2) {
        item = get_member(active, m_iId);
        clip = get_member(active, m_Weapon_iClip);
    }
    server_print("PHASE p=%d rev=%d flags=%d low=%d high=%d time=%d ms=%d start=%d left=%d count=%d errors=%d tips=%d",
        phase, revision, flags, challengeLow, challengeHigh, floatround(get_gametime()*1000.0),
        floatround(changed*1000.0), floatround(displayed*1000.0), floatround(remaining*1000.0), packets, errors, entries);
    server_print("LIGHT id=%d clip=%d anim=%d fades=%d white=%d alpha=%d duration=%d hold=%d",
        item, clip, pev(1, pev_weaponanim), fades, white, alpha, fadeDuration, fadeHold);
    server_print("CARRY impulses=%d kicks=%d kickFlags=%d ownerState=%d updates=%d",
        impulses, kicks, kickFlags, ownerState, updates);
    return PLUGIN_HANDLED;
}
