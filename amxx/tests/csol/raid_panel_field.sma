// SPDX-License-Identifier: GPL-3.0-or-later
// Local field test only. Observe real server props and outgoing MPToCL.
// Only a named test character can be positioned. No synthetic HUD packets.
#include <amxmodx>
#include <fakemeta>
#include <hamsandwich>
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
    RegisterHookChain(RG_CBasePlayerWeapon_ItemPostFrame, "BeforeFrame", false);
    RegisterHookChain(RG_CBasePlayerWeapon_ItemPostFrame, "AfterFrame", true);
    register_srvcmd("gc_panel_qa", "Control");
}
public plugin_cfg()
{
    if (!enabled) return;
    new id = get_user_msgid("MPToCL");
    if (id > 0) RegisterMessage(id, "Observe", 1);
    id = get_user_msgid("GCEnchant");
    if (id > 0) RegisterMessage(id, "Timing", 1);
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
// Observe the final server cooldown only after a real USP round leaves
// the magazine. Observe the matching private timing message independently.
new frameGun, frameSerial, frameClip, shots, timingWeapon, timingUpdates, timingActive;
new Float:lastCooldown, Float:timingScale = 1.0;
public BeforeFrame(ent)
{
    frameGun = 0;
    if (user && is_user_alive(1) && ent > MaxClients && ent == get_member(1, m_pActiveItem) &&
        pev_valid(ent) == 2 && get_member(ent, m_iId) == CSW_USP)
    {
        frameGun = ent;
        frameSerial = pev_serial(ent);
        frameClip = get_member(ent, m_Weapon_iClip);
    }
    return HC_CONTINUE;
}
public AfterFrame(ent)
{
    if (ent == frameGun && frameGun && frameClip > 0 && pev_valid(ent) == 2 &&
        pev_serial(ent) == frameSerial && get_member(ent, m_Weapon_iClip) < frameClip && Local())
    {
        lastCooldown = Float:get_member(ent, m_Weapon_flNextPrimaryAttack);
        shots++;
    }
    frameGun = 0;
    return HC_CONTINUE;
}
public Timing(msg, dest, id)
{
    if (dest != MSG_ONE || id != 1 || !user || !is_user_connected(id) ||
        get_user_userid(id) != user || pev_serial(id) != serial || GetMessageArgsNum() < 2 ||
        GetMessageArgType(1) != ArgByte) return HC_CONTINUE;
    new kind = GetMessageData(MsgArg, 1);
    if (!kind && GetMessageArgsNum() == 2)
    {
        timingActive = GetMessageData(MsgArg, 2) & 1;
        timingWeapon = 0;
        timingScale = 1.0;
    }
    if (kind == 4 && GetMessageArgsNum() == 15 && GetMessageData(MsgArg, 2) == id)
    {
        for (new i = 2; i <= 15; i++)
            if (GetMessageArgType(i) != ArgByte) return HC_CONTINUE;
        timingWeapon = GetMessageData(MsgArg, 6) | (GetMessageData(MsgArg, 7) << 8);
        new bits;
        for (new i; i < 4; i++) bits |= GetMessageData(MsgArg, 8 + i) << (8 * i);
        timingScale = Float:bits;
        timingUpdates++;
    }
    return HC_CONTINUE;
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
// Probe the very same spawned life on each hit. Never touch a naturally
// scheduled special, or a slot recycled by the director after a reset.
new const specials[][] = { "monster_siren_head", "monster_scp682" };
new probe[2], probeSerial[2];

bool:BattleReady()
{
    return get_member_game(m_bGameStarted) && !get_member_game(m_bFreezePeriod) &&
        !get_member_game(m_bRoundTerminating);
}

bool:ProbeAlive(which)
{
    new ent = probe[which], name[32];
    if (ent <= MaxClients || pev_valid(ent) != 2 || pev_serial(ent) != probeSerial[which] ||
        (get_entvar(ent, var_flags) & FL_KILLME) || get_entvar(ent, var_deadflag) != DEAD_NO ||
        get_entvar(ent, var_health) <= 0.0) return false;
    get_entvar(ent, var_classname, name, charsmax(name));
    return equal(name, specials[which]) != 0;
}

bool:SpawnProbe(which)
{
    if (ProbeAlive(which) || rg_find_ent_by_class(-1, specials[which]) > MaxClients) return false;
    new Float:origin[3], Float:point[3], Float:down[3], Float:view[3], Float:normal[3];
    get_entvar(1, var_origin, origin);
    get_entvar(1, var_v_angle, view);
    new tr = create_tr2();
    for (new n; n < 24; n++)
    {
        new Float:yaw = view[1] + float(n % 12) * 30.0;
        new Float:radius = n < 12 ? 350.0 : 180.0;
        point[0] = origin[0] + floatcos(yaw, degrees) * radius;
        point[1] = origin[1] + floatsin(yaw, degrees) * radius;
        point[2] = origin[2] + 24.0;
        engfunc(EngFunc_TraceLine, origin, point, DONT_IGNORE_MONSTERS, 1, tr);
        new Float:fraction;
        get_tr2(tr, TR_flFraction, fraction);
        if (fraction < 1.0 || get_tr2(tr, TR_StartSolid)) continue;
        down = point;
        down[2] -= 256.0;
        engfunc(EngFunc_TraceLine, point, down, DONT_IGNORE_MONSTERS, 1, tr);
        get_tr2(tr, TR_vecPlaneNormal, normal);
        get_tr2(tr, TR_flFraction, fraction);
        if (get_tr2(tr, TR_StartSolid) || fraction >= 1.0 || normal[2] < 0.7) continue;
        get_tr2(tr, TR_vecEndPos, point);
        point[2] += 2.0;
        if (!Local()) break;
        new ent = rg_create_entity(specials[which]);
        if (is_nullent(ent)) break;
        probe[which] = ent;
        probeSerial[which] = pev_serial(ent);
        set_entvar(ent, var_origin, point);
        dllfunc(DLLFunc_Spawn, ent);
        if (ProbeAlive(which)) break;
    }
    free_tr2(tr);
    return ProbeAlive(which);
}

// 14 / 15: body damage and combat death. 16 / 17 / 18: cross a shell
// threshold, repeat the bullet and try a heavy knife hit. 19: observe only.
// Damage, thresholds, AI, death, loot, and their timing stay in the game DLL.
ProbeSpecial(action)
{
    new which = action >= 16 ? 1 : 0;
    if (!BattleReady())
    {
        server_print("GC_PANEL ok=0 probe=%d battle=0", action);
        return;
    }
    new expected = get_member(1, m_rgpPlayerItems, action == 18 ? KNIFE_SLOT : PISTOL_SLOT);
    if (action != 19 && expected > MaxClients && pev_valid(expected) == 2 &&
        expected != get_member(1, m_pActiveItem))
        rg_switch_weapon(1, expected);
    new active = get_member(1, m_pActiveItem);
    new weapon = active > MaxClients ? get_member(active, m_iId) : 0;
    new bool:ok = action == 19 || (active == expected && active > MaxClients &&
        (action == 18 || weapon == CSW_USP));
    if (ok && (action == 14 || action == 16)) ok = SpawnProbe(which);
    ok = ok && ProbeAlive(which) && Local();
    new ent = probe[which], seq = -1, drops, model[96];
    new Float:before, Float:maximum, Float:after, Float:amount;
    if (ok)
    {
        before = get_entvar(ent, var_health);
        maximum = get_entvar(ent, var_max_health);
        switch (action)
        {
            case 14, 17: amount = 100.0;
            case 15: amount = maximum * 4.0;
            case 16: amount = maximum * 0.4;
            case 18: amount = 40.0;
        }
        if (amount > 0.0)
            ExecuteHamB(Ham_TakeDamage, ent, 1, 1, amount, action == 18 ? DMG_SLASH : DMG_BULLET);
        if (ProbeAlive(which))
        {
            after = get_entvar(ent, var_health);
            seq = get_entvar(ent, var_sequence);
        }
        else if (action != 15) ok = false;
    }
    for (new prop = -1; (prop = rg_find_ent_by_class(prop, "gc_raid_artifact")) > MaxClients;)
    {
        if (pev_valid(prop) != 2 || (get_entvar(prop, var_flags) & FL_KILLME)) continue;
        get_entvar(prop, var_model, model, charsmax(model));
        if (equal(model, "models/goldcraft/raid/emitter.mdl")) drops++;
    }
    server_print("GC_PANEL ok=%d probe=%d ent=%d serial=%d weapon=%d t=%.2f hp=%.2f max=%.2f input=%.2f after=%.2f delta=%.2f seq=%d drops=%d",
        ok, action, ent, probeSerial[which], weapon, get_gametime(), before, maximum, amount, after, before - after, seq, drops);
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
    if (action == 20)
    {
        server_print("GC_PANEL ok=1 timing=1 time=%.3f shots=%d cooldown=%.5f speed=%.3f channel=%d gun=%d scale=%.4f updates=%d",
            get_gametime(), shots, lastCooldown, Float:get_entvar(1, var_maxspeed), timingActive,
            timingWeapon, timingScale, timingUpdates);
        return PLUGIN_HANDLED;
    }
    if (action >= 14 && action <= 19)
    {
        ProbeSpecial(action);
        return PLUGIN_HANDLED;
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
    server_print("GC_PANEL ok=%d cap=%d t=%.2f ob=%d core=%d altar=%d pistol=%d page=%d value=%d reason=%d held=%d sent=%d bad=%d battle=%d",
        ok, str_to_num(feature), get_gametime(), ids[0], ids[1], ids[2],
        get_member(1, m_rgpPlayerItems, PISTOL_SLOT), lastPage, lastValue, lastReason, lastHeld, sent, bad, BattleReady());
    return PLUGIN_HANDLED;
}
