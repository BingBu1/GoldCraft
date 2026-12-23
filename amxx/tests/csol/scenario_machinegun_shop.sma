// Loopback-only witness for the four machine guns; never load in a public game.
#include <amxmodx>
#include <fakemeta>
#include <reapi>
#include <csol_scenario_admin>

// The protocol header remains 18 bytes for each of the 14/18/20 card catalogs.
new phase, generation, selected, winner, options[20], optionCount, stage, total;
new request, catalogEnds, price, offer, result, resultId, resultPrice, results, textSerial, rebuySeen, stripResult;
new notices[192], attackFrames;

bool:Loopback(id)
{
    if (id != 1 || !is_user_connected(id) || is_user_bot(id)) return false;
    new address[32];
    get_user_ip(id, address, charsmax(address), true);
    return equal(address, "127.0.0.1") != 0;
}
// An explicit local sample spans one F2. Keep the requested debit separate
// from the actual account change under the matching BuyGunAmmo call.
new auditUser, charges, debits, lastDebit, lastReason, otherReason, charges30, charges50;
new ammoCalls, ammoPaid, ammoFailures, ammoGun, ammoBefore, ammoEntity, auditInvalid;

bool:Auditing(id)
{
    return auditUser && id == 1 && Loopback(id) && get_user_userid(id) == auditUser;
}

public AuditAccount(id, amount, RewardType:reason, bool:track)
{
    if (amount < 0 && Auditing(id)) {
        ++charges;
        debits -= amount;
        if (amount == -30) ++charges30;
        if (amount == -50) ++charges50;
        lastDebit = -amount;
        lastReason = _:reason;
        if (reason != RT_PLAYER_BOUGHT_SOMETHING) ++otherReason;
    }
    return HC_CONTINUE;
}

public AmmoStart(id, weapon, bool:blink)
{
    if (Auditing(id)) {
        if (ammoEntity || weapon <= MaxClients || !pev_valid(weapon)) {
            ++auditInvalid;
        } else {
            ammoEntity = weapon;
            ammoBefore = get_member(id, m_iAccount);
            ++ammoCalls;
        }
    }
    return HC_CONTINUE;
}

public AmmoEnd(id, weapon, bool:blink)
{
    if (Auditing(id)) {
        if (!ammoEntity || weapon != ammoEntity || !pev_valid(weapon)) {
            ++auditInvalid;
        } else {
            new amount = ammoBefore - get_member(id, m_iAccount);
            if (amount > 0) {
                new item = get_member(weapon, m_iId);
                if (ammoGun && ammoGun != item) ++auditInvalid;
                ammoGun = item;
                ammoPaid += amount;
            } else if (amount == 0) ++ammoFailures;
            else ++auditInvalid;
        }
        ammoEntity = 0;
    }
    return HC_CONTINUE;
}

NativeReserve(id, index)
{
    // ReAPI's m_rgAmmo contains 32 integers. CSOL extension slots use
    // separate storage. Never report an adjacent field as a reserve count.
    return index > 0 && index < 32 ? get_member(id, m_rgAmmo, index) : -1;
}

AuditReport()
{
    new RebuyHandle:rebuy = get_member(1, m_rebuyStruct);
    new secondary = get_member(1, m_rgpPlayerItems, PISTOL_SLOT);
    new gun, clip, ammoType, primaryType;
    if (secondary > MaxClients && pev_valid(secondary)) {
        gun = get_member(secondary, m_iId);
        clip = get_member(secondary, m_Weapon_iClip);
        ammoType = get_member(secondary, m_Weapon_iPrimaryAmmoType);
    }
    new primary = get_member(1, m_rgpPlayerItems, PRIMARY_WEAPON_SLOT);
    if (primary > MaxClients && pev_valid(primary))
        primaryType = get_member(primary, m_Weapon_iPrimaryAmmoType);
    server_print("BILL uid=%d f2=%d money=%d charges=%d debits=%d last=%d reason=%d other=%d cost30=%d cost50=%d ammoCalls=%d paid=%d failures=%d ammoGun=%d invalid=%d",
        auditUser, rebuySeen, get_member(1, m_iAccount), charges, debits, lastDebit, lastReason,
        otherReason, charges30, charges50, ammoCalls, ammoPaid, ammoFailures, ammoGun, auditInvalid + (ammoEntity ? 1 : 0));
    server_print("GEAR primaryType=%d reserve=%d pistol=%d pistolEnt=%d pistolClip=%d secondaryType=%d secondaryReserve=%d savedPistol=%d savedReserve=%d he=%d flash=%d smoke=%d armor=%d",
        primaryType, NativeReserve(1, primaryType), gun, secondary, clip, ammoType, NativeReserve(1, ammoType),
        get_rebuy(rebuy, m_secondaryWeapon), get_rebuy(rebuy, m_secondaryAmmo),
        get_rebuy(rebuy, m_heGrenade), get_rebuy(rebuy, m_flashbang), get_rebuy(rebuy, m_smokeGrenade),
        get_rebuy(rebuy, m_armor));
}

public plugin_init()
{
    register_plugin("Gameplay cycle witness", "1", "GoldCraft");
    new address[32]; get_cvar_string("ip", address, charsmax(address));
    if (!is_dedicated_server() || !equal(address, "127.0.0.1")) return;
    register_message(get_user_msgid("CSOMapVote"), "Vote");
    register_message(get_user_msgid("MPToCL"), "Clock");
    register_message(get_user_msgid("CSOBuy"), "Buy");
    register_message(get_user_msgid("TextMsg"), "Notice");
    register_clcmd("cl_rebuy", "Rebuy");
    register_clcmd("rebuy_in", "Rebuy");
    register_clcmd("rebuy", "Rebuy");
    register_srvcmd("gameplay_witness", "Check");
    RegisterHookChain(RG_CBasePlayer_TakeDamage, "OnDamage", false);
    RegisterHookChain(RG_CBasePlayer_PreThink, "PreThink", false);
    RegisterHookChain(RG_CBasePlayer_AddAccount, "AuditAccount", false);
    RegisterHookChain(RG_BuyGunAmmo, "AmmoStart", false);
    RegisterHookChain(RG_BuyGunAmmo, "AmmoEnd", true);
}
public PreThink(id)
{
    if (id == 1 && is_user_alive(id) && (pev(id, pev_button) & IN_ATTACK)) ++attackFrames;
    return HC_CONTINUE;
}
public OnDamage(id, inflictor, attacker, Float:damage, damageType)
{
    if (!Loopback(id)) return HC_CONTINUE;
    SetHookChainReturn(ATYPE_INTEGER, 0);
    return HC_SUPERCEDE;
}
Word(i) { return get_msg_arg_int(i) | (get_msg_arg_int(i + 1) << 8); }
DWord(i) { return Word(i) | (Word(i + 2) << 16); }
public Vote(msg, dest, id)
{
    if (id != 1 || get_msg_args() < 18 || get_msg_arg_int(1) != 1) return;
    new count = get_msg_arg_int(18);
    if (count < 1 || count > sizeof options || get_msg_args() != 18 + count * 3) return;
    phase = get_msg_arg_int(2);
    generation = DWord(3);
    selected = Word(13);
    winner = Word(15);
    optionCount = count;
    for (new i; i < optionCount; i++) options[i] = Word(19 + i * 3);
    // The engine changes levels in the same frame as the terminal packet.
    // Local server info survives that map transition and disappears on quit.
    if (phase == 2 && winner > 0 && Loopback(id)) {
        new stamp[40];
        formatex(stamp, charsmax(stamp), "%d %d", generation, winner);
        set_localinfo("gc_cycle_vote", stamp);
    }
}
public Clock(msg, dest, id)
{
    if (id != 1 || get_msg_args() != 5 || get_msg_arg_int(1) != 27 || get_msg_arg_int(2) != 3) return;
    stage = get_msg_arg_int(3);
    total = get_msg_arg_int(4);
}
public Buy(msg, dest, id)
{
    if (id != 1 || get_msg_args() != 16 || get_msg_arg_int(1) != 1) return;
    new kind = get_msg_arg_int(2);
    if (kind == 1) {
        request = Word(3);
        offer = -1;
        price = 0;
    } else if (kind == 2 && Word(3) == request && Word(5) == 197) {
        offer = get_msg_arg_int(15);
        price = DWord(7);
    } else if (kind == 3 && Word(3) == request) {
        ++catalogEnds;
    } else if (kind == 4) {
        ++results;
        result = get_msg_arg_int(15);
        resultId = Word(5);
        resultPrice = DWord(7);
    }
}
public Notice(msg, dest, id)
{
    if (id != 1 || get_msg_args() < 2 || get_msg_argtype(2) != ARG_STRING) return;
    new text[192];
    get_msg_arg_string(2, text, charsmax(text));
    if (contain(text, "200") != -1) {
        copy(notices, charsmax(notices), text);
        ++textSerial;
    }
}
public Rebuy(id)
{
    if (Loopback(id)) ++rebuySeen;
    return PLUGIN_CONTINUE;
}
public Check()
{
    new op[22], list[144], name[32], coin[32], active, pending, maximum, mapId;
    read_argv(1, op, charsmax(op));
    new bool:local = Loopback(1);
    new bool:alive = local && is_user_alive(1) != 0;
    // The vote overlay consumes gameplay keys, including the diagnostic binding.
    if (local && phase == 1 && equal(op, "voteinfo"))
        client_cmd(1, "csol_scenario_hud_info");
    if (alive && equal(op, "billstart")) {
        charges = debits = lastDebit = lastReason = otherReason = charges30 = charges50 = 0;
        ammoCalls = ammoPaid = ammoFailures = ammoGun = ammoBefore = ammoEntity = auditInvalid = 0;
        auditUser = get_user_userid(1);
        AuditReport();
        return PLUGIN_HANDLED;
    }
    if (alive && Auditing(1) && equal(op, "billstop")) {
        AuditReport();
        auditUser = 0;
        return PLUGIN_HANDLED;
    }
    if (local && equal(op, "join")) engclient_cmd(1, "csol_character_select", "1");
    if (alive && equal(op, "fund")) rg_add_account(1,16000,AS_SET);
    if (alive && equal(op, "poor")) rg_add_account(1,1,AS_SET);
    if (alive && equal(op, "protect")) set_pev(1,pev_takedamage,0.0);
    if (alive && equal(op, "catalog")) client_cmd(1,"csol_buy_menu 48000");
    if (alive && equal(op, "purchase") && request > 0) client_cmd(1,"csol_buy %d 197",request);
    if (alive && equal(op, "mystery")) client_cmd(1,"csol_mystery_box");
    if (alive && equal(op, "retired")) client_cmd(1,"csol_blindbox");
    if (alive && equal(op, "strip")) stripResult = rg_remove_item(1,"weapon_k3",false);
    if (alive && equal(op, "closemenu")) client_cmd(1,"toggleconsole;hideconsole");
    if (alive && equal(op, "buygun") && request > 0)
    {
        new item = read_argv_int(2);
        if (item == 45 || item == 59 || item == 77 || item == 76) client_cmd(1, "csol_buy %d %d", request, item);
    }
    if (alive && equal(op, "ammo")) client_cmd(1, "buyammo1");
    if (alive && equal(op, "stripgun"))
    {
        stripResult = rg_remove_item(1, "weapon_mg3", false);
        if (!stripResult) stripResult = rg_remove_item(1, "weapon_m134", false);
        if (!stripResult) stripResult = rg_remove_item(1, "weapon_mg3xmas", false);
        if (!stripResult) stripResult = rg_remove_item(1, "weapon_m134xmas", false);
    }
    new chosen = read_argv_int(2);
    for (new i; i < optionCount; i++) {
        if (i) add(list, charsmax(list), ",");
        new item[8]; num_to_str(options[i], item, charsmax(item)); add(list, charsmax(list), item);
        if (local && equal(op, "vote") && phase == 1 && chosen == options[i])
            client_cmd(1,"csol_scenario_vote %d %d",generation,chosen);
    }
    if (local) csol_scenario_coin_balance(1, coin, charsmax(coin) + 1);
    csol_scenario_difficulty_info(active, pending, maximum, mapId);
    get_mapname(name, charsmax(name));
    new gun, entity, money, life, clip, savedPrimary, savedAmmo, health;
    if (alive) health = floatround(Float:get_entvar(1, var_health), floatround_floor);
    if (local) {
        entity = get_member(1, m_rgpPlayerItems, PRIMARY_WEAPON_SLOT);
        if (entity > MaxClients && pev_valid(entity)) {
            gun = get_member(entity, m_iId);
            clip = get_member(entity, m_Weapon_iClip);
        }
        money = get_member(1, m_iAccount);
        life = get_member(1, m_iNumSpawns);
        new RebuyHandle:rebuy = get_member(1, m_rebuyStruct);
        savedPrimary = get_rebuy(rebuy, m_primaryWeapon);
        savedAmmo = get_rebuy(rebuy, m_primaryAmmo);
    }
    new stamp[40], lastGen[16], lastWinner[16];
    get_localinfo("gc_cycle_vote", stamp, charsmax(stamp));
    parse(stamp,lastGen,charsmax(lastGen),lastWinner,charsmax(lastWinner));
    server_print("VOTE bsp=%s stage=%d total=%d phase=%d generation=%d selection=%d winner=%d uid=%d mapId=%d rules=%d lastGen=%d lastWinner=%d ids=%s",
        name, stage, total, phase, generation, selected, winner, local ? get_user_userid(1) : 0, mapId, get_cvar_num("csol_scenario_map_id"), str_to_num(lastGen), str_to_num(lastWinner), list);
    server_print("SHOP live=%d health=%d money=%d coin=%s weapon=%d ent=%d clip=%d life=%d active=%d pending=%d request=%d ends=%d offer=%d price=%d results=%d result=%d resultId=%d resultPrice=%d text=%d f2=%d saved=%d savedAmmo=%d stripped=%d",
        alive, health, money, coin, gun, entity, clip, life, active, pending, request, catalogEnds, offer, price, results, result, resultId, resultPrice, textSerial, rebuySeen, savedPrimary, savedAmmo, stripResult);
    if (alive && entity > MaxClients && pev_valid(entity))
    {
        new activeWeapon = get_member(1, m_pActiveItem);
        new ammoType = get_member(entity, m_Weapon_iPrimaryAmmoType);
        new ammo = NativeReserve(1, ammoType);
        server_print("GUN current=%d animation=%d reload=%d ammo=%d buttons=%d attackFrames=%d canShoot=%d freeze=%d next=%d nextPrimary=%d",
            activeWeapon == entity, pev(1, pev_weaponanim), get_member(entity, m_Weapon_fInReload), ammo,
            pev(1, pev_button), attackFrames, get_member(1, m_bCanShoot), get_member_game(m_bFreezePeriod),
            floatround(1000.0 * Float:get_member(1, m_flNextAttack)),
            floatround(1000.0 * Float:get_member(entity, m_Weapon_flNextPrimaryAttack)));
    }
    if (textSerial) server_print("NOTICE %s",notices);
    return PLUGIN_HANDLED;
}
