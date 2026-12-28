// SPDX-License-Identifier: GPL-3.0-or-later
// Local, opt-in acceptance only. Exercise the server's real monster and
// player slots. The fixture only observes MPToCL; it never sends a HUD row.
#include <amxmodx>
#include <reapi>
#include <fakemeta>
#include <hamsandwich>

new owner, stage, actors[3], users[3], serials[3], victim, generation;
new const labels[][] = { "突击队员", "队员_2", "Alpha && Beta" };

public plugin_init()
{
    register_plugin("Boss contribution field check", "1", "GoldCraft contributors");
    new bind[32], map[48];
    get_cvar_string("ip", bind, charsmax(bind));
    if (!is_dedicated_server() || !equal(bind, "127.0.0.1") ||
        !file_exists("addons/amxmodx/data/boss_meter_field.test") || !IsHamValid(Ham_TakeDamage)) return;
    new msg = get_user_msgid("MPToCL");
    if (!msg) return;
    register_message(msg, "Observe");
    register_clcmd("gc_meter_check", "Control");
    RegisterHookChain(RG_CBasePlayer_TakeDamage, "Reserve");
    RegisterHookChain(RG_CBasePlayer_Spawn, "Spawned", true);
    set_task(0.25, "Track", 0, "", 0, "b");
    get_mapname(map, charsmax(map));
    Report("level %s", map);
}

Report(const format[], any:...)
{
    new line[240];
    vformat(line, charsmax(line), format, 2);
    log_to_file("boss_meter_field.log", "%.4f %s", get_gametime(), line);
}

public Observe(msg, dest, recipient)
{
    if (get_msg_args() != 5) return PLUGIN_CONTINUE;
    if (get_msg_arg_int(1) == 76)
        Report("entry dest=%d to=%d rank=%d slot=%d value=%d pct=%d", dest, recipient,
            get_msg_arg_int(2), get_msg_arg_int(3), get_msg_arg_int(4), get_msg_arg_int(5));
    if (get_msg_arg_int(1) == 27 && get_msg_arg_int(2) == 3)
    {
        stage = get_msg_arg_int(3);
        Report("stage %d total=%d", stage, get_msg_arg_int(4));
    }
    return PLUGIN_CONTINUE;
}

public client_putinserver(id)
{
    if (id != 1 || is_user_bot(id) || is_user_hltv(id)) return;
    new ip[48];
    get_user_ip(id, ip, charsmax(ip), 1);
    if (equal(ip, "127.0.", 6) && get_cvar_num("sv_lan") == 1) owner = get_user_userid(id);
}
public client_disconnected(id, bool:drop, message[], maxlen)
{
    if (id == 1) owner = 0;
    for (new i = 0; i < sizeof actors; ++i) if (actors[i] == id) actors[i] = 0;
}

bool:Mine(i)
{
    new id = actors[i];
    return id > 1 && is_user_connected(id) && get_user_userid(id) == users[i] &&
        pev_valid(id) == 2 && pev_serial(id) == serials[i];
}
bool:Isolated()
{
    if (!owner || !is_user_connected(1) || get_user_userid(1) != owner || get_cvar_num("sv_lan") != 1 ||
        get_cvar_num("csol_game_mode") != 2) return false;
    new n = 1;
    for (new i = 0; i < sizeof actors; ++i) if (Mine(i)) ++n;
    return get_playersnum(1) == n;
}
public Spawned(id)
{
    for (new i = 0; i < sizeof actors; ++i)
        if (id == actors[i] && Mine(i) && IsReapiHookOriginalWasCalled(RG_CBasePlayer_Spawn))
            set_entvar(id, var_flags, get_entvar(id, var_flags) | FL_FAKECLIENT | FL_CLIENT);
    return HC_CONTINUE;
}
public Reserve(id, inflictor, attacker, Float:damage, bits)
{
    if (Isolated() && is_user_alive(id) && Float:get_entvar(id, var_health) < 100000.0)
        set_entvar(id, var_health, 200000.0);
    return HC_CONTINUE;
}
Create(i)
{
    new id = engfunc(EngFunc_CreateFakeClient, labels[i]);
    if (id <= 1 || !is_user_connected(id)) return;
    actors[i] = id;
    users[i] = get_user_userid(id);
    if (pev_valid(id) == 2) engfunc(EngFunc_FreeEntPrivateData, id);
    serials[i] = pev_serial(id);
    set_pev(id, pev_flags, pev(id, pev_flags) | FL_FAKECLIENT | FL_CLIENT);
    dllfunc(DLLFunc_ClientPutInServer, id);
    if (!Mine(i)) return;
    set_entvar(id, var_flags, get_entvar(id, var_flags) | FL_FAKECLIENT | FL_CLIENT);
    set_member(id, m_iMenu, Menu_ChooseTeam);
    set_member(id, m_iJoiningState, PICKINGTEAM);
    engclient_cmd(id, "jointeam", "2");
    engclient_cmd(id, "specmode", "3");
    engclient_cmd(id, "joinclass", "1");
    if (Mine(i) && get_member(id, m_iJoiningState) == GETINTOGAME)
    {
        new Float:angle[3];
        engfunc(EngFunc_RunPlayerMove, id, angle, 0.0, 0.0, 0.0, 0, 0, 10);
    }
    // The room can already be in combat when a test teammate joins.
    if (Mine(i) && !is_user_alive(id)) rg_round_respawn(id);
    Report("actor slot=%d valid=%d alive=%d", id, Mine(i), is_user_alive(id));
}

bool:Boss(id)
{
    if (id <= MaxClients || pev_valid(id) != 2 || get_entvar(id, var_deadflag) != DEAD_NO ||
        Float:get_entvar(id, var_health) <= 0.0 || get_entvar(id, var_solid) == SOLID_NOT ||
        Float:get_entvar(id, var_takedamage) == DAMAGE_NO) return false;
    new model[96], classname[32];
    get_entvar(id, var_classname, classname, charsmax(classname));
    get_entvar(id, var_model, model, charsmax(model));
    return equal(classname, "monster_entity") && containi(model, "boss") >= 0;
}
public Track()
{
    if (!Isolated() || !is_user_alive(1)) return;
    for (new j = 0; j <= sizeof actors; ++j)
    {
        new id = j ? actors[j-1] : 1;
        if (id && is_user_alive(id) && Float:get_entvar(id, var_health) < 100000.0)
            set_entvar(id, var_health, 200000.0);
    }
    victim = 0;
    for (new i = 0; (i = engfunc(EngFunc_FindEntityByString, i, "classname", "monster_entity")) > 0;)
    {
        if (!Boss(i)) continue;
        new Float:eye[3], Float:view[3], Float:pos[3], Float:lo[3], Float:hi[3], Float:dir[3], Float:a[3], model[96];
        victim = i;
        generation = pev_serial(i);
        get_entvar(i, var_model, model, charsmax(model));
        get_entvar(1, var_origin, eye);
        get_entvar(1, var_view_ofs, view);
        get_entvar(i, var_origin, pos);
        get_entvar(i, var_mins, lo);
        get_entvar(i, var_maxs, hi);
        for (new j = 0; j < 3; ++j) dir[j] = pos[j] + (lo[j]+hi[j])*0.5 - eye[j] - view[j];
        vector_to_angle(dir, a);
        if (a[1] > 180.0) a[1] -= 360.0;
        if (a[0] > 180.0) a[0] -= 360.0;
        Report("boss %d %s hp=%.1f armor=%.1f dist=%.0f view=%.0f %.0f", i, model,
            Float:get_entvar(i, var_health), Float:get_entvar(i, var_armorvalue), vector_length(dir), a[1], -a[0]);
        break;
    }
}
Hit(id, Float:amount)
{
    if (!id || !is_user_alive(id) || !Isolated() || !Boss(victim) || pev_serial(victim) != generation) return;
    Report("damage slot=%d value=%.1f", id, amount);
    ExecuteHamB(Ham_TakeDamage, victim, id, id, amount, DMG_GENERIC);
}
public Control(id)
{
    if (id != 1 || !Isolated()) return PLUGIN_HANDLED;
    new op = read_argv_int(1);
    Report("action %d", op);
    switch (op)
    {
        case 0: {
            if (get_playersnum(1) == 1)
                for (new i = 0; i < sizeof actors; ++i) if (Isolated() && !actors[i]) Create(i);
        }
        case 1: {
            Hit(actors[0], 49000.0);
            Hit(actors[1], 32000.0);
            Hit(actors[2], 21000.0);
            Hit(1, 12000.0);
        }
        case 2: Hit(1, 28000.0);
        case 3: Hit(1, 90000.0);
        case 4: if (is_user_alive(1)) rg_round_respawn(1);
        case 5: {
            for (new i = 0; i < sizeof actors; ++i)
                if (Mine(i) && is_user_bot(actors[i])) server_cmd("kick #%d", users[i]);
        }
        case 6: Hit(1, 7000.0);
        case 7: Hit(1, 3000000.0);
        case 8: if (Mine(0)) set_user_info(actors[0], "name", "长名字0123456789_ABCDEF");
        case 9: Hit(actors[0], 15000.0);
    }
    return PLUGIN_HANDLED;
}
