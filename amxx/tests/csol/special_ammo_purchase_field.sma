// SPDX-License-Identifier: GPL-3.0-or-later
// Dedicated-server acceptance fixture. Load temporarily on the local test server.
#include <amxmodx>
#include <fakemeta>
#include <reapi>

new actor, actorSerial, actorUser, request;

public plugin_init()
{
    register_plugin("CSOL special ammunition purchase check", "1", "GoldCraft contributors");
    register_srvcmd("gc_ammo_field", "Command");
    RegisterHookChain(RG_CBasePlayer_Spawn, "PostSpawn", true);
}

bool:SameConnection()
{
    return actor > 0 && is_user_connected(actor)
        && pev_serial(actor) == actorSerial && get_user_userid(actor) == actorUser;
}

bool:Owned()
{
    return SameConnection() && is_user_bot(actor);
}

public PostSpawn(id)
{
    if (id == actor && Owned())
        set_pev(id, pev_flags, pev(id, pev_flags) | FL_FAKECLIENT | FL_CLIENT);
}

CreateActor()
{
    if (get_playersnum() || Owned()) return;
    actor = engfunc(EngFunc_CreateFakeClient, "LocalAmmoCheck");
    if (!actor || !is_user_connected(actor) || !is_user_bot(actor)) return;
    actorSerial = pev_serial(actor);
    actorUser = get_user_userid(actor);
    if (pev_valid(actor) == 2) engfunc(EngFunc_FreeEntPrivateData, actor);
    PostSpawn(actor);
    dllfunc(DLLFunc_ClientPutInServer, actor);
    if (!Owned()) return;
    PostSpawn(actor);
    set_user_info(actor, "csol_protocol", "1");
    set_user_info(actor, "csol_ammo_protocol", "1");
    set_member(actor, m_iMenu, Menu_ChooseTeam);
    set_member(actor, m_iJoiningState, PICKINGTEAM);
    engclient_cmd(actor, "jointeam", "2");
    engclient_cmd(actor, "specmode", "3");
    engclient_cmd(actor, "joinclass", "1");
    new Float:angles[3];
    engfunc(EngFunc_RunPlayerMove, actor, angles, 0.0, 0.0, 0.0, 0, 0, 10);
}

EnterZone()
{
    new zone = rg_find_ent_by_class(0, "func_buyzone");
    if (!zone) return;
    new Float:low[3], Float:high[3], Float:center[3];
    get_entvar(zone, var_absmin, low);
    get_entvar(zone, var_absmax, high);
    for (new i; i < 3; ++i) center[i] = (low[i] + high[i]) * 0.5;
    set_entvar(actor, var_takedamage, DAMAGE_NO);
    set_entvar(actor, var_movetype, MOVETYPE_FLY);
    engfunc(EngFunc_SetOrigin, actor, center);
    dllfunc(DLLFunc_Touch, zone, actor);
    new Float:angles[3];
    get_entvar(actor, var_v_angle, angles);
    engfunc(EngFunc_RunPlayerMove, actor, angles, 0.0, 0.0, 0.0, 0, 0, 10);
}

Case(gun, const label[], const command[], const menuItem[], clip, reserve, cash)
{
    new ammo = get_member(gun, m_Weapon_iPrimaryAmmoType);
    if (ammo < 0 || ammo >= 32) return;
    set_member(gun, m_Weapon_iClip, clip);
    set_member(actor, m_rgAmmo, reserve, ammo);
    rg_add_account(actor, cash, AS_SET, false);
    new activeBefore = get_member(actor, m_pActiveItem);
    if (menuItem[0]) {
        new token[12];
        num_to_str(++request, token, charsmax(token));
        engclient_cmd(actor, "csol_buy_menu", token);
        engclient_cmd(actor, "csol_buy", token, menuItem);
    } else {
        engclient_cmd(actor, command);
    }
    if (!SameConnection() || pev_valid(gun) != 2) return;
    server_print("[ammo] %s id=%d clip=%d/%d reserve=%d/%d cash=%d/%d activeSame=%d active=%d",
        label, get_member(gun, m_iId), clip, get_member(gun, m_Weapon_iClip),
        reserve, get_member(actor, m_rgAmmo, ammo), cash, get_member(actor, m_iAccount),
        activeBefore == get_member(actor, m_pActiveItem),
        activeBefore > MaxClients ? get_member(activeBefore, m_iId) : 0);
}

Run()
{
    new flags = pev(actor, pev_flags);
    set_pev(actor, pev_flags, flags & ~FL_FAKECLIENT);
    new rail = rg_find_weapon_bpack_by_name(actor, "weapon_sfsniper");
    if (!rail) rail = rg_give_item(actor, "weapon_sfsniper", GT_REPLACE);
    new janus = rg_find_weapon_bpack_by_name(actor, "weapon_janus1");
    if (!janus) janus = rg_give_item(actor, "weapon_janus1", GT_REPLACE);
    if (rail > MaxClients && janus > MaxClients && pev_valid(rail) == 2 && pev_valid(janus) == 2
        && get_member(rail, m_iId) == 181 && get_member(janus, m_iId) == 228) {
        rg_switch_weapon(actor, janus);
        Case(rail, "rail-one", "buyammo1", "", 18, 20, 180);
        Case(rail, "rail-menu", "", "2001", 16, 20, 1000);
        Case(rail, "rail-full", "buyammo1", "", 20, 0, 180);
        Case(rail, "rail-short", "buyammo1", "", 19, 0, 179);
        rg_switch_weapon(actor, rail);
        Case(janus, "janus-one", "buyammo2", "", 3, 5, 400);
        Case(janus, "janus-menu", "", "2002", 1, 5, 2000);
        Case(janus, "janus-full", "buyammo2", "", 5, 0, 400);
        Case(janus, "janus-short", "buyammo2", "", 4, 0, 399);
    } else {
        server_print("[ammo] equip failed rail=%d janus=%d", rail, janus);
    }
    if (SameConnection()) set_pev(actor, pev_flags, flags);
}

public Command()
{
    new action[16];
    read_argv(1, action, charsmax(action));
    if (get_cvar_num("csol_game_mode") != 2) return PLUGIN_HANDLED;
    if (equal(action, "create")) CreateActor();
    if (!Owned() || !is_user_alive(actor)) {
        server_print("[ammo] ready=0");
        return PLUGIN_HANDLED;
    }
    if (equal(action, "zone")) EnterZone();
    new signals[UnifiedSignals];
    get_member(actor, m_signals, signals);
    new bool:inZone = bool:(signals[US_State] & _:SIGNAL_BUY);
    server_print("[ammo] ready=1 zone=%d", inZone);
    if (equal(action, "run") && inZone) Run();
    return PLUGIN_HANDLED;
}
