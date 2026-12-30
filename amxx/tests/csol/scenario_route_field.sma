// SPDX-License-Identifier: GPL-3.0-or-later
// Temporary loopback-only observation. No changes to clocks, damage or map state.
#include <amxmodx>
#include <csol_scenario_admin>

new stage, total, updates;
new candidates[29], choiceCount;

public plugin_init()
{
    register_plugin("Scenario route observation", "1", "GoldCraft contributors");
    new ip[32], map[32];
    get_cvar_string("ip", ip, charsmax(ip));
    get_mapname(map, charsmax(map));
    if (!is_dedicated_server() || !equal(ip, "127.0.0.1") ||
        (!equal(map, "zs_chaos") && !equal(map, "zs_nightmare") &&
         !equal(map, "zs_nightmare_event") && !equal(map, "zs_nightmare_lightzombie") &&
         !equal(map, "zs_lostcity") && !equal(map, "zs_2gate") && !equal(map, "zs_trap") &&
         !equal(map, "zs_angra") && !equal(map, "zs_lastclue") && !equal(map, "zs_deadend"))) return;
    register_srvcmd("gc_route_state", "StateReport");
    register_srvcmd("gc_route_vote", "VoteReport");
    register_srvcmd("gc_route_select", "SelectCharacter");
    new msg = get_user_msgid("MPToCL");
    if (msg) register_message(msg, "ClockMessage");
    msg = get_user_msgid("CSOMapVote");
    if (msg) register_message(msg, "VoteMessage");
}

public ClockMessage(msg, destination, recipient)
{
    if (get_msg_args() == 5 && get_msg_argtype(1) == ARG_BYTE && get_msg_argtype(2) == ARG_BYTE &&
        get_msg_arg_int(1) == 27 && get_msg_arg_int(2) == 3)
    {
        stage = get_msg_arg_int(3);
        total = get_msg_arg_int(4);
        ++updates;
    }
    return PLUGIN_CONTINUE;
}

bool:LocalPlayer()
{
    if (get_playersnum(1) != 1 || !is_user_connected(1) || is_user_bot(1) || is_user_hltv(1)) return false;
    new ip[32];
    get_user_ip(1, ip, charsmax(ip), 1);
    return equal(ip, "127.0.0.1") != 0 && get_cvar_num("csol_game_mode") == 2;
}

// map_vote.cpp Encode sends byte fields, then little-endian IDs and counts.
public VoteMessage(msg, destination, recipient)
{
    if (recipient != 1 || get_msg_args() < 18 || get_msg_arg_int(1) != 1) return PLUGIN_CONTINUE;
    new count = get_msg_arg_int(18);
    if (count < 1 || count > sizeof candidates || get_msg_args() != 18 + count * 3) return PLUGIN_CONTINUE;
    choiceCount = count;
    for (new i = 0; i < count; ++i)
        candidates[i] = get_msg_arg_int(19 + i * 3) | (get_msg_arg_int(20 + i * 3) << 8);
    return PLUGIN_CONTINUE;
}

public VoteReport()
{
    new line[192], used;
    for (new i = 0; i < choiceCount; ++i)
        used += formatex(line[used], charsmax(line) - used, " %d", candidates[i]);
    server_print("GC_CHOICES %d%s", choiceCount, line);
    return PLUGIN_HANDLED;
}

public SelectCharacter()
{
    if (LocalPlayer() && !is_user_alive(1)) engclient_cmd(1, "csol_character_select", "1");
    return StateReport();
}

public StateReport()
{
    new active, pending, maximum, mapId, pos[3];
    new ready = _:csol_scenario_difficulty_info(active, pending, maximum, mapId);
    new alive = LocalPlayer() && is_user_alive(1);
    if (alive) get_user_origin(1, pos);
    server_print("GC_ROUTE %d %d %d %d %d %d %d %d %d %d %d %d", ready, mapId, active, pending,
        maximum, alive, stage, total, updates, pos[0], pos[1], pos[2]);
    return PLUGIN_HANDLED;
}
