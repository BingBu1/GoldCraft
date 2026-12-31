// SPDX-License-Identifier: GPL-3.0-or-later
// Test-only observer for a single loopback Lost City client. Pickup and fire use real inputs.
#include <amxmodx>
#include <fakemeta>
#include <hamsandwich>
#include <reapi>

// ReGameDLL hintmessage.h DHF_AMMO_EXHAUSTED
const HintAmmoExhausted = (1 << 15);
new pulses, hits;
new Float:minDamage, Float:maxDamage;
new Float:impact, Float:swing;
new const siren[] = "monster_siren_head";
new const salvage[] = "models/goldcraft/raid/emitter.mdl";

public plugin_init()
{
    register_plugin("Siren salvage field test", "1", "GoldCraft");
    new ip[32], map[32], label[64];
    get_cvar_string("ip", ip, charsmax(ip));
    get_cvar_string("hostname", label, charsmax(label));
    get_mapname(map, charsmax(map));
    if (is_dedicated_server() && equal(ip, "127.0.0.1") && get_cvar_num("sv_lan") &&
        equal(label, "Nine Maps isolated") && equal(map, "zs_lostcity"))
    {
        register_srvcmd("gc_siren_qa", "Control");
        RegisterHam(Ham_TakeDamage, "monster_entity", "ObserveDamage");
        register_forward(FM_EmitSound, "Pulse");
        register_forward(FM_PlayerPostThink, "Observe", 1);
    }
}

public ObserveDamage(victim, inflictor, attacker, Float:damage, bits)
{
    if (inflictor != 1 || attacker != 1 || !(bits & DMG_SONIC)) return HAM_IGNORED;
    new active = get_member(1, m_pActiveItem);
    if (active > 0 && get_member(active, m_iId) == 1019)
    {
        if (!hits || damage < minDamage) minDamage = damage;
        if (!hits || damage > maxDamage) maxDamage = damage;
        hits++;
    }
    return HAM_IGNORED;
}

public Observe(id)
{
    if (id == 1 && swing == 0.0 && is_user_alive(1) && get_entvar(1, var_weaponanim) == 2)
    {
        new active = get_member(1, m_pActiveItem);
        if (active > 0 && get_member(active, m_iId) == 1019) swing = get_gametime();
    }
    return FMRES_IGNORED;
}

public Pulse(id, channel, const sample[])
{
    if (id == 1 && channel == CHAN_WEAPON && equal(sample, "siren_head/shockwave.wav"))
    {
        pulses++;
        impact = get_gametime();
    }
    return FMRES_IGNORED;
}

bool:Local()
{
    if (get_playersnum(1) != 1 || !is_user_alive(1) || is_user_bot(1) || is_user_hltv(1) ||
        get_cvar_num("sypb_quota") || get_cvar_num("csol_game_mode") != 2) return false;
    new ip[32], name[32];
    get_user_ip(1, ip, charsmax(ip), 1);
    get_user_name(1, name, charsmax(name));
    return equal(ip, "127.0.0.1") && equal(name, "RoomTester");
}

SpawnSiren()
{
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
        if (fraction < 1.0) continue;
        for (new k; k < 3; k++) down[k] = point[k];
        down[2] -= 256.0;
        engfunc(EngFunc_TraceLine, point, down, DONT_IGNORE_MONSTERS, 1, tr);
        get_tr2(tr, TR_vecPlaneNormal, normal);
        get_tr2(tr, TR_flFraction, fraction);
        if (get_tr2(tr, TR_StartSolid) || fraction >= 1.0 || normal[2] < 0.7) continue;
        get_tr2(tr, TR_vecEndPos, point);
        point[2] += 2.0;
        new ent = rg_create_entity(siren);
        if (is_nullent(ent)) break;
        set_entvar(ent, var_iuser3, get_user_userid(1));
        set_entvar(ent, var_origin, point);
        dllfunc(DLLFunc_Spawn, ent);
        if (pev_valid(ent) == 2 && !(get_entvar(ent, var_flags) & FL_KILLME)) break;
    }
    free_tr2(tr);
}

public Control()
{
    if (!Local())
    {
        server_print("GC_SIREN unavailable alive=%d", is_user_alive(1));
        return PLUGIN_HANDLED;
    }
    new arg[16];
    read_argv(1, arg, charsmax(arg));
    new ready = !get_member_game(m_bFreezePeriod) && !get_member_game(m_bRoundTerminating);
    if (ready && equal(arg, "rifle"))
    {
        new existing = get_member(1, m_rgpPlayerItems, PRIMARY_WEAPON_SLOT);
        if (existing <= 0) existing = rg_give_item(1, "weapon_ak47", GT_APPEND);
        if (existing > 0 && existing != get_member(1, m_pActiveItem)) rg_switch_weapon(1, existing);
    }
    new target = engfunc(EngFunc_FindEntityByString, -1, "classname", siren);
    if (ready && equal(arg, "spawn") && target <= 0)
    {
        set_entvar(1, var_health, 30000.0);
        SpawnSiren();
        target = engfunc(EngFunc_FindEntityByString, -1, "classname", siren);
    }
    if (target > 0 && pev_valid(target) == 2)
    {
        if (equal(arg, "kill")) ExecuteHamB(Ham_TakeDamage, target, 1, 1, 10000000.0, DMG_BULLET);
        if (equal(arg, "again") && get_entvar(target, var_deadflag) != DEAD_NO)
            ExecuteHamB(Ham_Killed, target, 1, GIB_NEVER);
    }
    new ent = -1, drops, name[80], Float:spot[3];
    while ((ent = engfunc(EngFunc_FindEntityByString, ent, "classname", "gc_raid_artifact")) > 0)
    {
        if (get_entvar(ent, var_flags) & FL_KILLME) continue;
        get_entvar(ent, var_model, name, charsmax(name));
        if (!equal(name, salvage)) continue;
        drops++;
        get_entvar(ent, var_origin, spot);
    }
    if (drops && equal(arg, "near"))
    {
        spot[2] += 37.0;
        engfunc(EngFunc_SetOrigin, 1, spot);
        set_entvar(1, var_velocity, Float:{0.0, 0.0, 0.0});
    }
    new view[80], hand[80], Float:hp;
    get_entvar(1, var_viewmodel, view, charsmax(view));
    get_entvar(1, var_weaponmodel, hand, charsmax(hand));
    if (target > 0 && pev_valid(target) == 2) hp = get_entvar(target, var_health);
    new active = get_member(1, m_pActiveItem);
    new item = get_member(1, m_rgpPlayerItems, PRIMARY_WEAPON_SLOT);
    new n, count, original, clip = -1;
    while (item > 0 && n++ < 6)
    {
        if (get_member(item, m_iId) == 1019)
        {
            count++;
            clip = get_member(item, m_Weapon_iClip);
        }
        else original = item;
        item = get_member(item, m_pNext);
    }
    server_print("GC_SIREN ready=%d ent=%d hp=%.1f drops=%d v=%d p=%d seq=%d gun=%d slot1=%d other=%d clip=%d pulses=%d delay=%.3f hint=%d hits=%d low=%.1f high=%.1f",
                 ready, target, hp, drops, equal(view, "models/goldcraft/raid/v_emitter.mdl"),
                 equal(hand, "models/goldcraft/raid/p_emitter.mdl"), get_entvar(1, var_weaponanim),
                 active > 0 ? get_member(active, m_iId) : 0, count, original, clip, pulses, impact-swing,
                 bool:(get_member(1, m_flDisplayHistory) & HintAmmoExhausted), hits, minDamage, maxDamage);
    return PLUGIN_HANDLED;
}
