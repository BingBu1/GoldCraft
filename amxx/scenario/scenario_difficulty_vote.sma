// SPDX-License-Identifier: GPL-3.0-or-later
#include <amxmodx>
#include <reapi>
#include <csol_game_mode>
#include <csol_scenario_admin>
#include <csol_difficulty_ballot>

const Float:VoteSeconds = 20.0;
const VoteCooldown = 60;
new const CooldownKey[] = "sc_diff_vote_until";
const TaskBallot = 4102;

// Read by the player's M menu. -1 unavailable, 0 ready, positive = map being voted on.
public csol_difficulty_ballot_map = -1;
new HookChain:g_OpeningHook;
new g_MenuId, g_DifficultyCvar, g_Maximum, g_KeepRank, g_Keys;
new Float:g_Deadline, Float:g_NextVote;
new bool:g_Dirty;
new g_Userid[33], g_Choice[33], g_Count[sizeof g_DifficultyNames];
new g_ShownSecond, g_Text[512];

public plugin_init()
{
    register_plugin(DIFFICULTY_BALLOT_PLUGIN, "1.1.0", "GoldCraft contributors");
    if (csol_game_mode_current() != _:CSOL_MODE_SCENARIO) return;
    g_DifficultyCvar = get_cvar_pointer("csol_scenario_difficulty");
    if (!g_DifficultyCvar || csol_scenario_admin_api_version() != 1 ||
        csol_scenario_replay_api_version() != 1)
    {
        set_fail_state("大灾变难度及重玩接口不可用");
        return;
    }
    g_MenuId = register_menuid(DIFFICULTY_BALLOT_MENU, 1);
    register_menucmd(g_MenuId, (1 << (sizeof g_DifficultyNames - 1)) - 1, "CastVote");
    register_clcmd(DIFFICULTY_BALLOT_COMMAND, "RequestVote");
    g_OpeningHook = RegisterHookChain(RG_CSGameRules_RestartRound, "AfterRoundStart", true);
    if (!g_OpeningHook)
    {
        set_fail_state("无法接入大灾变开局准备期");
        return;
    }
    // Localinfo survives a BSP load. The active game clock handles the exact
    // deadline within this map, including an in-place replay.
    new saved[16];
    get_localinfo(CooldownKey, saved, charsmax(saved));
    new remaining = clamp(str_to_num(saved) - get_systime(), 0, VoteCooldown);
    g_NextVote = get_gametime() + float(remaining);
    csol_difficulty_ballot_map = 0;
}

bool:Eligible(id)
{
    return id >= 1 && id <= MaxClients && is_user_connected(id) && !is_user_bot(id) &&
        !is_user_hltv(id) && get_member(id, m_iJoiningState) == JOINED;
}

// ScenarioRestartRound installs the freeze deadline before the ReAPI post hook.
// Disable this once per BSP, including for the in-place replay after the result.
public AfterRoundStart()
{
    if (!g_OpeningHook || !get_member_game(m_bGameStarted) || !get_member_game(m_bFreezePeriod))
        return HC_CONTINUE;
    new Float:deadline = Float:get_member_game(m_fRoundStartTime) + float(get_member_game(m_iRoundTimeSecs));
    if (deadline <= get_gametime()) return HC_CONTINUE;
    if (csol_difficulty_ballot_map > 0) g_Deadline = deadline;
    else if (!BeginVote(deadline)) return HC_CONTINUE;
    DisableHookChain(g_OpeningHook);
    g_OpeningHook = INVALID_HOOKCHAIN;
    return HC_CONTINUE;
}

public RequestVote(id)
{
    if (!Eligible(id)) return PLUGIN_HANDLED;
    new Float:now = get_gametime();
    if (csol_difficulty_ballot_map > 0) return PLUGIN_HANDLED;
    if (now < g_NextVote)
        client_print(id, print_chat, "[难度投票] %d 秒后可再次发起。", floatround(g_NextVote - now, floatround_ceil));
    else if (!BeginVote(now + VoteSeconds))
        client_print(id, print_chat, "[难度投票] 当前地图的难度尚未就绪。");
    return PLUGIN_HANDLED;
}

bool:BeginVote(Float:deadline)
{
    new active, pending, maximum, mapId;
    if (csol_difficulty_ballot_map != 0 ||
        !csol_scenario_difficulty_info(active, pending, maximum, mapId) || mapId <= 0 ||
        active < 1 || active > maximum || maximum >= sizeof g_DifficultyNames) return false;
    csol_difficulty_ballot_map = mapId;
    g_Maximum = maximum;
    g_KeepRank = active;
    g_Keys = (1 << maximum) - 1;
    g_Deadline = deadline;
    g_ShownSecond = -1;
    g_Dirty = true;
    arrayset(g_Count, 0, sizeof g_Count);
    arrayset(g_Userid, 0, sizeof g_Userid);
    arrayset(g_Choice, 0, sizeof g_Choice);
    set_task(0.25, "UpdateBallot", TaskBallot, .flags = "b");
    UpdateBallot();
    return true;
}

public client_disconnected(id)
{
    if (csol_difficulty_ballot_map > 0 && g_Choice[id])
    {
        g_Count[g_Choice[id]]--;
        g_Dirty = true;
    }
    g_Choice[id] = g_Userid[id] = 0;
}

public CastVote(id, key)
{
    new rank = key + 1;
    if (csol_difficulty_ballot_map <= 0 || !Eligible(id) || get_gametime() >= g_Deadline || rank < 1 || rank > g_Maximum ||
        get_user_userid(id) != g_Userid[id]) return PLUGIN_HANDLED;
    if (g_Choice[id] != rank)
    {
        if (g_Choice[id]) g_Count[g_Choice[id]]--;
        g_Choice[id] = rank;
        g_Count[rank]++;
        g_Dirty = true;
    }
    // AMXX releases the menu ID after a selection. The next tick restores
    // this player's ballot even when they press the already-selected number.
    return PLUGIN_HANDLED;
}

BuildText(seconds)
{
    new length = formatex(g_Text, charsmax(g_Text), "\y全服难度投票  \w%d 秒^n^n", seconds);
    for (new rank = 1; rank <= g_Maximum; rank++)
        length += formatex(g_Text[length], charsmax(g_Text) - length,
            rank == g_KeepRank ? "\r%d. \w维持当前难度（%s）    \y%d 票^n" : "\r%d. \w%s    \y%d 票^n",
            rank, g_DifficultyNames[rank], g_Count[rank]);
}

ShowBallot(id)
{
    new choice = g_Choice[id], text[576];
    g_Userid[id] = get_user_userid(id);
    if (choice) formatex(text, charsmax(text), "%s^n\w已选 %s，结束前可改投", g_Text,
        choice == g_KeepRank ? "维持当前难度" : g_DifficultyNames[choice]);
    else formatex(text, charsmax(text), "%s^n\w按数字键投票", g_Text);
    show_menu(id, g_Keys, text, -1, DIFFICULTY_BALLOT_MENU);
}

public UpdateBallot()
{
    new seconds = floatround(g_Deadline - get_gametime(), floatround_ceil);
    if (seconds <= 0) { FinishVote(); return; }
    new bool:refresh = g_Dirty || g_ShownSecond != seconds;
    if (refresh) { BuildText(seconds); g_Dirty = false; g_ShownSecond = seconds; }
    for (new id = 1, menu, keys; id <= MaxClients; id++)
    {
        if (!Eligible(id)) continue;
        get_user_menu(id, menu, keys);
        if (refresh || menu != g_MenuId || g_Userid[id] != get_user_userid(id)) ShowBallot(id);
    }
}

WinningRank(active)
{
    new winner;
    for (new rank = 1; rank <= g_Maximum; rank++)
    {
        if (g_Count[rank] > g_Count[winner] ||
            (g_Count[rank] && g_Count[rank] == g_Count[winner] && rank == active)) winner = rank;
    }
    return winner;
}

FinishVote()
{
    new mapId = csol_difficulty_ballot_map;
    csol_difficulty_ballot_map = 0;
    g_NextVote = get_gametime() + float(VoteCooldown);
    new saved[16];
    num_to_str(get_systime() + VoteCooldown, saved, charsmax(saved));
    set_localinfo(CooldownKey, saved);
    remove_task(TaskBallot);
    for (new id = 1, menu, keys; id <= MaxClients; id++)
    {
        if (!g_Userid[id] || !is_user_connected(id)) continue;
        get_user_menu(id, menu, keys);
        if (menu == g_MenuId) show_menu(id, 0, "^n", 1);
    }
    new active, pending, maximum, currentMap;
    if (!csol_scenario_difficulty_info(active, pending, maximum, currentMap) || currentMap != mapId)
        return;
    // A same-map replay can change the active rank during the ballot. Keep
    // votes follow the running difficulty along with any votes for that rank.
    if (active != g_KeepRank)
    {
        g_Count[active] += g_Count[g_KeepRank];
        g_Count[g_KeepRank] = 0;
    }
    new winner = WinningRank(active);
    if (!winner) { client_print(0, print_chat, "[难度投票] 无人投票，继续当前对局。"); return; }

    if (winner == active)
    {
        client_print(0, print_chat, "[难度投票] 维持当前难度（%s），共 %d 票，继续当前对局。", g_DifficultyNames[active], g_Count[active]);
        return;
    }

    new previous[64];
    get_pcvar_string(g_DifficultyCvar, previous, charsmax(previous));
    new bool:written = csol_scenario_difficulty_request(mapId, winner);
    if (!written || !csol_scenario_replay(mapId))
    {
        if (written && csol_scenario_difficulty_info(active, pending, maximum, currentMap) &&
            currentMap == mapId && pending == winner)
            set_pcvar_string(g_DifficultyCvar, previous);
        client_print(0, print_chat, "[难度投票] 当前地图无法重玩，表决未生效。");
        return;
    }
    client_print(0, print_chat, "[难度投票] %s 获得 %d 票，将立即重玩本图。", g_DifficultyNames[winner], g_Count[winner]);
}
