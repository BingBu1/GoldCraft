// SPDX-License-Identifier: GPL-3.0-or-later
// Temporary field controls for the single player in the managed loopback game.
#include <amxmodx>
#include <fakemeta>
#include <reapi>

new revokedUserid, deletedFlags, lastPrediction = -1;
new flightCount, flightEntity, flightSerial, flightUser, touchCount, lastTouch;
new Float:flightUntil, Float:flightTime[100], Float:flightOrigin[100][3], flightWeapon[100];
new Float:contactTime, contactWeapon, contactName[48];

ActiveWeapon(id)
{
    new item = get_member(id, m_pActiveItem);
    return item > 0 && pev_valid(item) ? get_member(item, m_iId) : 0;
}

public FlightFrame()
{
    if (!flightUser || get_gametime() > flightUntil || !is_user_connected(1) ||
        flightUser != get_user_userid(1) || flightCount >= sizeof flightTime) return FMRES_IGNORED;
    if (!flightEntity)
    {
        new ent = -1;
        while ((ent = engfunc(EngFunc_FindEntityByString, ent, "classname", "janus1_rocket")) > 0)
        {
            if (get_entvar(ent, var_owner) != 1) continue;
            flightEntity = ent;
            flightSerial = pev_serial(ent);
            break;
        }
    }
    if (flightEntity <= 0 || !pev_valid(flightEntity) || pev_serial(flightEntity) != flightSerial)
        return FMRES_IGNORED;
    flightTime[flightCount] = get_gametime();
    flightWeapon[flightCount] = ActiveWeapon(1);
    get_entvar(flightEntity, var_origin, flightOrigin[flightCount]);
    flightCount++;
    return FMRES_IGNORED;
}

public FlightTouch(ent, other)
{
    if (!flightUser || get_gametime() > flightUntil || ent < 1 || !pev_valid(ent) ||
        !FClassnameIs(ent, "janus1_rocket") || get_entvar(ent, var_owner) != 1 || other == 1 ||
        !is_user_connected(1) || flightUser != get_user_userid(1)) return FMRES_IGNORED;
    if (!flightEntity) { flightEntity = ent; flightSerial = pev_serial(ent); }
    if (ent == flightEntity && pev_serial(ent) == flightSerial)
    {
        touchCount++;
        contactTime = get_gametime();
        contactWeapon = ActiveWeapon(1);
        lastTouch = other;
        if (other > 0 && pev_valid(other)) get_entvar(other, var_classname, contactName, charsmax(contactName));
        else copy(contactName, charsmax(contactName), "worldspawn");
    }
    return FMRES_IGNORED;
}

public plugin_init()
{
    register_plugin("Scenario weapon menu field observer", "1.0", "GoldCraft contributors");
    new ip[32];
    get_cvar_string("ip", ip, charsmax(ip));
    if (is_dedicated_server() && equal(ip, "127.0.0.1"))
    {
        register_srvcmd("scenario_field_weapon", "Control");
        register_forward(FM_StartFrame, "FlightFrame");
        register_forward(FM_Touch, "FlightTouch");
    }
}

ShowMenuState(id)
{
    new legacy, menu, page, keys, ignored;
    player_menu_info(id, legacy, menu, page);
    get_user_menu(id, ignored, keys);
    server_print("menu=%d page=%d keys=%d admin=%d pred=%d userid=%d",
        menu, page, keys, !!(get_user_flags(id) & ADMIN_CFG), lastPrediction, get_user_userid(id));
    if (menu < 0) return;
    new count = menu_items(menu), label[128], value[40];
    server_print("items=%d", count);
    for (new i = page * 7; i < min(count, page * 7 + 7); i++)
    {
        menu_item_getinfo(menu, i, _, value, charsmax(value), label, charsmax(label));
        server_print("row=%d data=[%s] label=[%s]", i % 7 + 1, value, label);
    }
}

public Prediction(id, const cvar[], const value[])
{
    if (id == 1 && equal(cvar, "cl_lw")) lastPrediction = str_to_num(value);
}

public client_disconnected(id)
{
    if (id == 1)
    {
        flightUser = revokedUserid = deletedFlags = 0;
        lastPrediction = -1;
    }
}

bool:FieldWeapon(const name[])
{
    return equal(name, "chainsaw") || equal(name, "sfsniper") || equal(name, "janus1");
}

public Control()
{
    const id = 1;
    new addr[48], op[24], val[32];
    if (!is_user_connected(id) || is_user_bot(id)) return PLUGIN_HANDLED;
    get_user_ip(id, addr, charsmax(addr), 1);
    if (!equal(addr, "127.0.0.1")) return PLUGIN_HANDLED;
    read_argv(1, op, charsmax(op));
    read_argv(2, val, charsmax(val));
    if (equal(op, "menu")) ShowMenuState(id);
    else if (equal(op, "m")) client_cmd(id, "chooseteam");
    else if (equal(op, "key") && strlen(val) == 1 && val[0] >= '0' && val[0] <= '9')
        client_cmd(id, "menuselect %s", val);
    else if (equal(op, "prediction") && (equal(val, "0") || equal(val, "1")))
        client_cmd(id, "cl_lw %s", val);
    else if (equal(op, "query")) query_client_cvar(id, "cl_lw", "Prediction");
    else if (equal(op, "revoke") && !revokedUserid && (get_user_flags(id) & ADMIN_CFG))
    {
        revokedUserid = get_user_userid(id);
        deletedFlags = get_user_flags(id) & ADMIN_CFG;
        remove_user_flags(id, deletedFlags);
    }
    else if (equal(op, "restore") && revokedUserid && get_user_userid(id) == revokedUserid)
    {
        set_user_flags(id, deletedFlags);
        revokedUserid = deletedFlags = 0;
    }
    else if (equal(op, "drop"))
    {
        if (!val[0]) copy(val, charsmax(val), "chainsaw");
        if (!FieldWeapon(val)) return PLUGIN_HANDLED;
        new name[48];
        formatex(name, charsmax(name), "weapon_%s", val);
        engclient_cmd(id, "drop", name);
    }
    else if (equal(op, "track"))
    {
        flightCount = flightEntity = touchCount = lastTouch = contactWeapon = 0;
        flightUser = get_user_userid(id);
        flightUntil = get_gametime() + 4.0;
        contactTime = 0.0;
        contactName[0] = 0;
    }
    else if (equal(op, "flight"))
    {
        new start = clamp(str_to_num(val), 0, sizeof flightTime);
        server_print("count=%d rocket=%d serial=%d contacts=%d target=%d class=%s weapon=%d time=%.4f",
            flightCount, flightEntity, flightSerial, touchCount, lastTouch, contactName, contactWeapon, contactTime);
        for (new i = start; i < min(start + 10, flightCount); ++i)
            server_print("sample=%d t=%.4f x=%.2f y=%.2f z=%.2f weapon=%d", i, flightTime[i],
                flightOrigin[i][0], flightOrigin[i][1], flightOrigin[i][2], flightWeapon[i]);
    }
    else if (equal(op, "state") && is_user_alive(id))
    {
        new weapon = get_member(id, m_pActiveItem);
        if (weapon > 0 && pev_valid(weapon))
            server_print("active=%d state=%d clip=%d fov=%d time=%.4f", get_member(weapon, m_iId),
                get_member(weapon, m_Weapon_iWeaponState), get_member(weapon, m_Weapon_iClip),
                get_member(id, m_iFOV), get_gametime());
    }
    else if (equal(op, "boxes"))
    {
        new ent = -1;
        while ((ent = engfunc(EngFunc_FindEntityByString, ent, "classname", "weaponbox")) > 0)
        {
            new model[80], Float:pos[3];
            get_entvar(ent, var_model, model, charsmax(model));
            get_entvar(ent, var_origin, pos);
            server_print("box=%d model=%s pos=%.1f,%.1f,%.1f", ent, model, pos[0], pos[1], pos[2]);
        }
    }
    else if (equal(op, "pickup") && is_user_alive(id))
    {
        if (!val[0]) copy(val, charsmax(val), "chainsaw");
        if (!FieldWeapon(val)) return PLUGIN_HANDLED;
        new ent = -1, Float:p[3], Float:q[3], model[80], wanted[64];
        formatex(wanted, charsmax(wanted), "models/w_%s.mdl", val);
        get_entvar(id, var_origin, p);
        while ((ent = engfunc(EngFunc_FindEntityByString, ent, "classname", "weaponbox")) > 0)
        {
            get_entvar(ent, var_model, model, charsmax(model));
            get_entvar(ent, var_origin, q);
            if (!equal(model, wanted) || get_distance_f(p, q) > 280.0) continue;
            // Place the player on the box. The following physics frame performs native pickup.
            q[2] += 20.0;
            engfunc(EngFunc_SetOrigin, id, q);
            break;
        }
    }
    return PLUGIN_HANDLED;
}
