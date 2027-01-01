// SPDX-License-Identifier: GPL-3.0-or-later
// Local field test only. Observe real server props and outgoing MPToCL.
// Only a named test character can be positioned. No synthetic HUD packets.
#include <amxmodx>
#include <fakemeta>
#include <reapi>

new bool:enabled, user, serial, lastPage, lastValue, lastReason, lastHeld, sent, bad;
new Float:home[3];
new const models[][] = {
    "models/goldcraft/raid/obelisk.mdl",
    "models/goldcraft/raid/purifier.mdl",
    "models/goldcraft/raid/altar.mdl"
};

public plugin_init()
{
    register_plugin("Raid panel field observer", "1", "GoldCraft contributors");
    new ip[32], map[32], label[64];
    get_cvar_string("ip", ip, charsmax(ip));
    get_cvar_string("hostname", label, charsmax(label));
    get_mapname(map, charsmax(map));
    if (!is_dedicated_server() || !equal(ip, "127.0.0.1") || !get_cvar_num("sv_lan") ||
        !equal(label, "Nine Maps isolated") || !equal(map, "zs_lostcity")) return;
    enabled = true;
    register_srvcmd("gc_panel_qa", "Control");
}
public plugin_cfg()
{
    if (!enabled) return;
    new id = get_user_msgid("MPToCL");
    if (id > 0) RegisterMessage(id, "Observe", 1);
}
bool:Local()
{
    if (!enabled || !is_user_connected(1) || !is_user_alive(1) || is_user_bot(1) ||
        is_user_hltv(1) || pev_valid(1) != 2 || get_playersnum(1) != 1 ||
        get_cvar_num("sypb_quota") || get_cvar_num("csol_game_mode") != 2 ||
        !(get_user_flags(1) & ADMIN_CFG)) return false;
    new ip[32], name[32];
    get_user_ip(1, ip, charsmax(ip), 1);
    get_user_name(1, name, charsmax(name));
    return equal(ip, "127.0.0.1") && equal(name, "RoomTester") &&
        (!user || (get_user_userid(1) == user && pev_serial(1) == serial));
}
public Observe(msg, dest, id)
{
    if (!user || id != 1 || !is_user_connected(1) || get_user_userid(1) != user ||
        pev_serial(1) != serial || GetMessageArgsNum() < 2 || GetMessageArgType(1) != ArgByte ||
        GetMessageData(MsgArg, 1) != 253 || GetMessageArgType(2) != ArgByte ||
        GetMessageData(MsgArg, 2) != 'R') return HC_CONTINUE;
    if (dest != MSG_ONE || GetMessageArgsNum() != 8) { bad++; return HC_CONTINUE; }
    for (new i = 3; i <= 8; i++)
        if (GetMessageArgType(i) != ArgByte) { bad++; return HC_CONTINUE; }
    if (GetMessageData(MsgArg, 3) != 1) { bad++; return HC_CONTINUE; }
    lastPage = GetMessageData(MsgArg, 4);
    lastValue = GetMessageData(MsgArg, 5);
    lastReason = GetMessageData(MsgArg, 6);
    lastHeld = GetMessageData(MsgArg, 7) | (GetMessageData(MsgArg, 8) << 8);
    sent++;
    return HC_CONTINUE;
}
bool:Place(const Float:target[3], id, skip)
{
    new tr = create_tr2();
    new Float:pos[3], Float:look[3], Float:vel[3], Float:from[3], Float:to[3];
    new bool:valid, Float:fraction;
    for (new i = 0; i < 24; i++)
    {
        new Float:angle = float((i + skip) * 15);
        new Float:distance = id == 1 ? 80.0 : 62.0;
        pos[0] = target[0] - distance * floatcos(angle, degrees);
        pos[1] = target[1] - distance * floatsin(angle, degrees);
        pos[2] = target[2] + (id == 2 ? 22.0 : 43.0);
        to = pos;
        to[2] -= 28.0;
        engfunc(EngFunc_TraceHull, pos, to, DONT_IGNORE_MONSTERS, HULL_HUMAN, 1, tr);
        get_tr2(tr, TR_flFraction, fraction);
        if (get_tr2(tr, TR_AllSolid) || get_tr2(tr, TR_StartSolid) || fraction >= 1.0)
            continue;
        get_tr2(tr, TR_vecEndPos, pos);
        pos[2] += 1.0;
        from = pos;
        from[2] += 17.0;
        for (new j; j < 3; j++) to[j] = target[j];
        if (id != 2) to[2] += 32.0;
        engfunc(EngFunc_TraceLine, from, to, IGNORE_MONSTERS, 1, tr);
        get_tr2(tr, TR_flFraction, fraction);
        if (get_tr2(tr, TR_StartSolid) || (id != 1 && fraction < 1.0)) continue;
        look[0] = id == 2 ? 32.0 : 14.0;
        look[1] = angle;
        valid = true;
        break;
    }
    free_tr2(tr);
    if (valid && Local())
    {
        engfunc(EngFunc_SetOrigin, 1, pos);
        set_entvar(1, var_velocity, vel);
        set_entvar(1, var_v_angle, look);
        set_entvar(1, var_fixangle, 1);
        return true;
    }
    return false;
}
// Only move the local test player onto an already spawned pickup.
// Normal trigger touch, reward selection and the wallet stay in the game.
bool:VisitPickup()
{
    new const loot[][] = { "zbsitem", "csol_road_supply" };
    new trace = create_tr2();
    new Float:at[3], Float:stop[3], Float:velocity[3];
    for (new type; type < sizeof loot; type++)
    {
        for (new ent = -1; (ent = rg_find_ent_by_class(ent, loot[type])) > MaxClients;)
        {
            if (pev_valid(ent) != 2 || get_entvar(ent, var_solid) != SOLID_TRIGGER ||
                (get_entvar(ent, var_flags) & FL_KILLME)) continue;
            get_entvar(ent, var_origin, at);
            at[2] += 42.0;
            stop = at;
            stop[2] -= 20.0;
            engfunc(EngFunc_TraceHull, at, stop, DONT_IGNORE_MONSTERS, HULL_HUMAN, 1, trace);
            new Float:fraction;
            get_tr2(trace, TR_flFraction, fraction);
            if (get_tr2(trace, TR_StartSolid) || get_tr2(trace, TR_AllSolid) ||
                fraction >= 1.0 || !Local()) continue;
            get_tr2(trace, TR_vecEndPos, at);
            at[2] += 1.0;
            engfunc(EngFunc_SetOrigin, 1, at);
            set_entvar(1, var_velocity, velocity);
            free_tr2(trace);
            return true;
        }
    }
    free_tr2(trace);
    return false;
}
public Control()
{
    if (!Local())
    {
        server_print("GC_PANEL unavailable alive=%d players=%d", is_user_alive(1), get_playersnum(1));
        return PLUGIN_HANDLED;
    }
    new feature[12], action = read_argc() == 2 ? read_argv_int(1) : 0;
    get_user_info(1, "_gcrp", feature, charsmax(feature));
    if (!user)
    {
        user = get_user_userid(1);
        serial = pev_serial(1);
        get_entvar(1, var_origin, home);
    }
    new ok = 1, ids[3], model[96], Float:pt[3], Float:vel[3];
    for (new ent = -1; (ent = rg_find_ent_by_class(ent, "gc_raid_artifact")) > 0;)
    {
        if (pev_valid(ent) != 2 || (get_entvar(ent, var_flags) & FL_KILLME)) continue;
        get_entvar(ent, var_model, model, charsmax(model));
        for (new i; i < sizeof models; i++)
            if (equal(model, models[i]) && (i || get_entvar(ent, var_solid) == SOLID_BBOX)) ids[i] = ent;
    }
    if (action == 4) set_entvar(1, var_health, 30000.0);
    else if (action == 5)
    {
        engfunc(EngFunc_SetOrigin, 1, home);
        set_entvar(1, var_velocity, vel);
    }
    else if (action == 6) ok = rg_remove_items_by_slot(1, PISTOL_SLOT);
    else if (action == 7) ok = rg_give_item(1, "weapon_usp", GT_REPLACE) > MaxClients;
    else if (action == 8) ok = VisitPickup();
    else if (action >= 1 && action <= 3 || action >= 11 && action <= 13)
    {
        new id = action % 10;
        ok = 0;
        if (ids[id - 1])
        {
            get_entvar(ids[id - 1], var_origin, pt);
            ok = Place(pt, id, action > 10 ? 12 : 0);
        }
    }
    else if (action) ok = 0;
    server_print("GC_PANEL ok=%d cap=%d t=%.2f ob=%d core=%d altar=%d pistol=%d page=%d value=%d reason=%d held=%d sent=%d bad=%d",
        ok, str_to_num(feature), get_gametime(), ids[0], ids[1], ids[2],
        get_member(1, m_rgpPlayerItems, PISTOL_SLOT), lastPage, lastValue, lastReason, lastHeld, sent, bad);
    return PLUGIN_HANDLED;
}
