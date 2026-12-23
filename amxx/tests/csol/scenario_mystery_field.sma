// SPDX-License-Identifier: GPL-3.0-or-later
// Local zs_deadend fixture only. No direct edits to player funds or identities.
#include <amxmodx>
#include <fakemeta>
#include <hamsandwich>
#include <reapi>
#include <csol_scenario_admin>

new vguiCount, lastVgui, lastVguiZone, lastVguiFields;
bool:InBuyZone()
{
    new signals[UnifiedSignals];
    get_member(1, m_signals, signals);
    return (signals[US_State] & _:SIGNAL_BUY) != 0;
}
public VguiMenu(msg, dest, id)
{
    if (id == 1 && get_msg_args() && is_user_connected(id))
    {
        ++vguiCount;
        lastVgui = get_msg_arg_int(1);
        lastVguiZone = _:InBuyZone();
        lastVguiFields = get_msg_args();
    }
    return PLUGIN_CONTINUE;
}

public plugin_init()
{
    register_plugin("Scenario mystery field test", "1", "GoldCraft");
    new ip[32], map[32];
    get_cvar_string("ip", ip, charsmax(ip));
    get_mapname(map, charsmax(map));
    if (!is_dedicated_server() || !equal(ip, "127.0.0.1") || !equal(map, "zs_deadend")) return;
    register_srvcmd("gc_mystery_field", "Check");
    register_message(get_user_msgid("VGUIMenu"), "VguiMenu");
}

bool:SingleLocalPlayer()
{
    if (get_playersnum(1) != 1 || !is_user_alive(1) || is_user_bot(1) || is_user_hltv(1)) return false;
    new address[32];
    get_user_ip(1, address, charsmax(address), true);
    return equal(address, "127.0.0.1") != 0 && get_cvar_num("csol_game_mode") == 2;
}

EnterArea()
{
    // Hull-tested points in the first contact trigger on zs_deadend.
    static const Float:points[][3] = {
        {1088.0, -1728.0, 36.0}, {1088.0, -1600.0, 36.0}, {1152.0, -1800.0, 36.0}
    };
    new trace = create_tr2(), entered;
    for (new i; i < sizeof points; ++i)
    {
        engfunc(EngFunc_TraceHull, points[i], points[i], 0, HULL_HUMAN, 1, trace);
        if (get_tr2(trace, TR_StartSolid) || get_tr2(trace, TR_AllSolid)) continue;
        engfunc(EngFunc_SetOrigin, 1, points[i]);
        entered = i + 1;
        break;
    }
    free_tr2(trace);
    return entered;
}

LivingMonster()
{
    new ent;
    while ((ent = rg_find_ent_by_class(ent, "monster_entity")))
    {
        if (pev_valid(ent) != 2 || pev(ent, pev_flags) & FL_KILLME) continue;
        if (get_entvar(ent, var_solid) != SOLID_NOT && get_entvar(ent, var_deadflag) == DEAD_NO
            && Float:get_entvar(ent, var_health) > 0.0 && Float:get_entvar(ent, var_takedamage) != DAMAGE_NO)
            return ent;
    }
    return 0;
}

Coins()
{
    new balance[32];
    return csol_scenario_coin_balance(1, balance, sizeof balance) ? str_to_num(balance) : -1;
}

Inventory()
{
    new row[320], n;
    for (new slot; slot <= _:C4_SLOT; ++slot)
    {
        new item = get_member(1, m_rgpPlayerItems, slot);
        while (item > MaxClients)
        {
            if (pev_valid(item) != 2 || ++n > 24 || strlen(row) > charsmax(row) - 36)
            {
                server_print("INVENTORY invalid=1");
                return;
            }
            new part[36];
            formatex(part, charsmax(part), "%d/%d/%d/%d,", slot, item, pev_serial(item), get_member(item, m_iId));
            add(row, charsmax(row), part);
            item = get_member(item, m_pNext);
        }
    }
    server_print("INVENTORY count=%d items=%s", n, row);
}

public Check()
{
    if (!SingleLocalPlayer()) return PLUGIN_HANDLED;
    new action[16], entered, target, serial, killed, touched, removed, repeated = -1;
    read_argv(1, action, charsmax(action));
    new before = Coins();
    if (before < 0) return PLUGIN_HANDLED;
    if (equal(action, "enter")) entered = EnterArea();
    if (equal(action, "collect") && before == 0)
    {
        touched = rg_find_ent_by_class(0, "zbsitem");
        if (!touched && (target = LivingMonster()))
        {
            serial = pev_serial(target);
            ExecuteHamB(Ham_TakeDamage, target, 1, 1, 10000.0, DMG_GENERIC);
            killed = pev_valid(target) != 2 || pev_serial(target) != serial ||
                get_entvar(target, var_deadflag) != DEAD_NO || Float:get_entvar(target, var_health) <= 0.0;
            touched = rg_find_ent_by_class(0, "zbsitem");
        }
        if (touched && pev_valid(touched) == 2 && !(pev(touched, pev_flags) & FL_KILLME))
        {
            new boxSerial = pev_serial(touched);
            dllfunc(DLLFunc_Touch, touched, 1);
            removed = pev_valid(touched) != 2 || pev_serial(touched) != boxSerial || !!(pev(touched, pev_flags) & FL_KILLME);
            if (pev_valid(touched) == 2 && pev_serial(touched) == boxSerial)
            {
                dllfunc(DLLFunc_Touch, touched, 1);
                repeated = Coins();
            }
        }
    }
    if (equal(action, "shop")) client_cmd(1, "csol_weapon_shop");
    server_print("LOOT zone=%d uid=%d entered=%d target=%d killed=%d box=%d removed=%d before=%d after=%d repeated=%d",
        _:InBuyZone(), get_user_userid(1), entered, target, killed, touched, removed, before, Coins(), repeated);
    new voteVar = get_xvar_id("csol_difficulty_ballot_map");
    new ballot = voteVar < 0 ? -1 : get_xvar_num(voteVar);
    new legacy, menu, page, count, root, mystery, weapons, retired;
    if (player_menu_info(1, legacy, menu, page) && menu >= 0)
    {
        count = menu_items(menu);
        for (new i; i < count && i < 10; ++i)
        {
            new info[48], title[128], access, callback;
            if (!menu_item_getinfo(menu, i, access, info, charsmax(info), title, charsmax(title), callback)) continue;
            if (equal(info, "0") && equal(title, "购买系统")) root = 1;
            if (equal(info, "mystery") && equal(title, "神秘盲盒  200 战利品金币（奖池暂未开放）")) mystery = 1;
            if (equal(info, "weapons") && contain(title, "武器商店") >= 0) weapons = 1;
            if (contain(info, "cof ") == 0 || contain(info, "cs16 ") == 0 || contain(info, "csol ") == 0 ||
                contain(info, "pistol ") == 0 || contain(info, "melee ") == 0) retired = 1;
        }
    }
    server_print("MENU vgui=%d last=%d buyzone=%d fields=%d ballot=%d newMenu=%d count=%d root=%d offer=%d weapons=%d old=%d",
        vguiCount, lastVgui, lastVguiZone, lastVguiFields, ballot, menu, count, root, mystery, weapons, retired);
    Inventory();
    return PLUGIN_HANDLED;
}
