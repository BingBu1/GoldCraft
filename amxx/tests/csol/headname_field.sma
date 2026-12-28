// SPDX-License-Identifier: GPL-3.0-or-later
// Loopback-only fixture. Uses a real server player slot and native score
// messages. No HUD messages, synthetic name labels or client rendering.
#include <amxmodx>
#include <reapi>
#include <fakemeta>

new bot, serial, userid, owner;
new Float:position[3], bool:holding;

public plugin_init()
{
    register_plugin("Head name field check", "1", "GoldCraft contributors");
    new bind[32];
    get_cvar_string("ip", bind, charsmax(bind));
    if (!is_dedicated_server() || !equal(bind, "127.0.0.1") ||
        !file_exists("addons/amxmodx/data/headname_field.test")) return;
    register_clcmd("gc_name_check", "Check");
    RegisterHookChain(RG_CBasePlayer_Spawn, "Spawned", true);
    set_task(0.1, "Maintain", 0, "", 0, "b");
}

bool:Owned()
{
    return bot > 1 && is_user_connected(bot) && get_user_userid(bot) == userid &&
        pev_valid(bot) == 2 && pev_serial(bot) == serial;
}
public Spawned(id)
{
    if (id == bot && Owned() && IsReapiHookOriginalWasCalled(RG_CBasePlayer_Spawn))
        set_entvar(bot, var_flags, get_entvar(bot, var_flags) | FL_FAKECLIENT | FL_CLIENT);
    return HC_CONTINUE;
}
public client_disconnected(id, bool:drop, message[], maxlen)
{
    if (id == bot || id == 1) holding = false;
    if (id == bot) bot = 0;
    if (id == 1) owner = 0;
}
public Maintain()
{
    if (!owner || !is_user_connected(1) || get_user_userid(1) != owner || !is_user_alive(1)) return;
    set_entvar(1, var_health, 200000.0);
    if (!holding || !Owned() || !is_user_alive(bot)) return;
    set_entvar(bot, var_health, 200000.0);
    set_entvar(bot, var_velocity, Float:{0.0,0.0,0.0});
    set_entvar(bot, var_movetype, MOVETYPE_FLY);
    engfunc(EngFunc_SetOrigin, bot, position);
}

CreateActor()
{
    bot = engfunc(EngFunc_CreateFakeClient, "同队测试_27");
    if (bot <= 1 || !is_user_connected(bot)) { bot = 0; return; }
    userid = get_user_userid(bot);
    if (pev_valid(bot) == 2) engfunc(EngFunc_FreeEntPrivateData, bot);
    serial = pev_serial(bot);
    set_pev(bot, pev_flags, pev(bot, pev_flags) | FL_FAKECLIENT | FL_CLIENT);
    dllfunc(DLLFunc_ClientPutInServer, bot);
    if (!Owned()) return;
    set_entvar(bot, var_flags, get_entvar(bot, var_flags) | FL_FAKECLIENT | FL_CLIENT);
    set_member(bot, m_iMenu, Menu_ChooseTeam);
    set_member(bot, m_iJoiningState, PICKINGTEAM);
    engclient_cmd(bot, "jointeam", "2");
    engclient_cmd(bot, "specmode", "3");
    engclient_cmd(bot, "joinclass", "1");
    // Drive JoiningThink -> GetIntoGame; a fake client has no real usercmd.
    if (Owned() && get_member(bot, m_iJoiningState) == GETINTOGAME)
    {
        new Float:angles[3];
        engfunc(EngFunc_RunPlayerMove, bot, angles, 0.0, 0.0, 0.0, 0, 0, 10);
    }
}
public Check(id)
{
    if (id != 1 || !is_user_alive(id) || is_user_bot(id) || is_user_hltv(id) ||
        get_cvar_num("sv_lan") != 1 || get_cvar_num("csol_game_mode") != 2) return PLUGIN_HANDLED;
    new ip[48], cmd[24];
    get_user_ip(id, ip, charsmax(ip), 1);
    if (!equal(ip,"127.0.",6)) return PLUGIN_HANDLED;
    read_argv(1, cmd, charsmax(cmd));
    if (equal(cmd, "create") && !bot && get_playersnum(1) == 1)
    {
        owner = get_user_userid(id);
        CreateActor();
    }
    if (!Owned() || get_user_userid(id) != owner) return PLUGIN_HANDLED;
    if (equal(cmd, "front") || equal(cmd, "behind"))
    {
        new Float:angle[3];
        get_entvar(id, var_origin, position);
        get_entvar(id, var_v_angle, angle);
        new Float:distance = equal(cmd, "front") ? 170.0 : -120.0;
        position[0] += distance * floatcos(angle[1], degrees);
        position[1] += distance * floatsin(angle[1], degrees);
        holding = true;
        Maintain();
    }
    else if (equal(cmd,"kill")) { holding = false; user_kill(bot); }
    else if (equal(cmd,"revive") && !is_user_alive(bot)) rg_round_respawn(bot);
    else if (equal(cmd,"other")) rg_set_user_team(bot, TEAM_TERRORIST);
    else if (equal(cmd,"same")) rg_set_user_team(bot, TEAM_CT);
    else if (equal(cmd,"rename")) set_user_info(bot,"name","Alpha_27");
    else if (equal(cmd,"leave")) { holding = false; server_cmd("kick #%d", userid); }
    if (Owned()) log_to_file("headname_field.log",
        "%s actor=%d humanTeam=%d team=%d bot=%d alive=%d state=%d solid=%d pos=%.0f,%.0f,%.0f",
        cmd, bot, get_member(id,m_iTeam), get_member(bot,m_iTeam), is_user_bot(bot),
        is_user_alive(bot), get_member(bot,m_iJoiningState), get_entvar(bot,var_solid),
        position[0],position[1],position[2]);
    return PLUGIN_HANDLED;
}
