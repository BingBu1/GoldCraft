// SPDX-License-Identifier: GPL-3.0-or-later
// Local integration test only. The isolated operator issues single-use
// requests through files, with no commands registered for players.
#include <amxmodx>
#include <csol_scenario_admin>

new const Enabled[] = "addons/amxmodx/data/classic_cards.test";
new const Replay[] = "addons/amxmodx/data/classic_cards.replay";
new const Vote[] = "addons/amxmodx/data/classic_cards.vote";
new const Output[] = "classic_cards.log";
new stage, total, generation, revision, lastCount, lastAlive = -1;

public plugin_init()
{
    register_plugin("Classic challenge observation", "2", "GoldCraft contributors");
    new bind[32];
    get_cvar_string("ip", bind, charsmax(bind));
    if (!is_dedicated_server() || !equal(bind, "127.0.0.1") || !file_exists(Enabled)) return;
    new clock = get_user_msgid("MPToCL"), ballot = get_user_msgid("CSOMapVote");
    if (!clock || !ballot) return;
    register_message(clock, "ClockMessage");
    register_message(ballot, "BallotMessage");
    set_task(0.25, "Poll", 0, "", 0, "b");
    new map[40];
    get_mapname(map, charsmax(map));
    log_to_file(Output, "map=%s", map);
}

bool:Solo()
{
    if (get_cvar_num("sv_lan") != 1 || get_cvar_num("csol_game_mode") != 2 ||
        get_playersnum(1) != 1 || !is_user_connected(1) || is_user_bot(1) || is_user_hltv(1)) return false;
    new addr[32];
    get_user_ip(1, addr, charsmax(addr), 1);
    return equal(addr, "127.0.", 6) != 0;
}

public ClockMessage(msg, destination, recipient)
{
    if (get_msg_args() == 5 && get_msg_arg_int(1) == 27 && get_msg_arg_int(2) == 3)
    {
        new current = get_msg_arg_int(3), count = get_msg_arg_int(4);
        if (current != stage || count != total)
        {
            stage = current;
            total = count;
            log_to_file(Output, "stage=%d total=%d", stage, total);
        }
    }
    return PLUGIN_CONTINUE;
}

Read16(i)
{
    return get_msg_arg_int(i) | (get_msg_arg_int(i+1) << 8);
}

public BallotMessage(msg, destination, recipient)
{
    if (recipient != 1 || get_msg_args() < 18 || get_msg_arg_int(1) != 1) return PLUGIN_CONTINUE;
    new count = get_msg_arg_int(18);
    if (count < 1 || count > 30 || get_msg_args() != 18 + 3 * count) return PLUGIN_CONTINUE;
    new key = Read16(3) | (Read16(5) << 16), rev = Read16(7) | (Read16(9) << 16);
    if (key == generation && rev == revision && count == lastCount) return PLUGIN_CONTINUE;
    generation = key;
    revision = rev;
    lastCount = count;
    new choices[192], used;
    for (new i = 0; i < count; ++i)
        used += formatex(choices[used], charsmax(choices) - used, " %d", Read16(19 + i * 3));
    log_to_file(Output, "gen=%d rev=%d phase=%d selected=%d winner=%d count=%d%s",
        generation, revision, get_msg_arg_int(2), Read16(13), Read16(15), count, choices);
    return PLUGIN_CONTINUE;
}

public Poll()
{
    if (!Solo()) return;
    new active, requested, maximum, mapId;
    if (!csol_scenario_difficulty_info(active, requested, maximum, mapId)) return;
    new alive = is_user_alive(1);
    if (alive != lastAlive)
    {
        log_to_file(Output, "alive=%d id=%d active=%d requested=%d maximum=%d", alive, mapId, active, requested, maximum);
        lastAlive = alive;
    }
    if (!alive || !file_exists(Enabled)) return;
    if (!active && !requested && !maximum && file_exists(Replay) && delete_file(Replay))
    {
        log_to_file(Output, "replay id=%d", mapId);
        server_cmd("amx_scenario_replay");
    }
    else if (file_exists(Vote) && delete_file(Vote))
    {
        log_to_file(Output, "vote id=%d", mapId);
        server_cmd("amx_scenario_vote");
    }
}
