// SPDX-License-Identifier: GPL-3.0-or-later
#include <amxmodx>
#include <fakemeta>
#include <hamsandwich>
#include <reapi>
#include <csol_scenario_admin>

new const Reptile[] = "monster_scp682";
new const Siren[] = "monster_siren_head";
const SampleTask = 27045;
const VoteOptions = 16;

new stream, slots, events[3];
new HookChain:playerDamage[2], HamHook:monsterDamage[2];
new waves, wave, waveTime, center[3], emitter, emitterSerial;
new rosterUser[MAX_PLAYERS+1], rosterSpawn[MAX_PLAYERS+1];

public plugin_init()
{
    register_plugin("Special infected team observer", "1.0", "GoldCraft");
    new ip[32];
    get_cvar_string("ip", ip, charsmax(ip));
    if (!is_dedicated_server() || !equal(ip, "127.0.0.1")) return;
    slots = get_maxplayers();
    register_srvcmd("si_team_observe", "Control");
    register_clcmd("csol_scenario_vote", "VoteInput");
}

bool:human(id)
{
    return id > 0 && id <= slots && is_user_connected(id) && !is_user_bot(id) && !is_user_hltv(id);
}

bool:kind(e, const name[])
{
    if (e <= slots || !pev_valid(e)) return false;
    new classname[32];
    pev(e, pev_classname, classname, charsmax(classname));
    return equal(classname, name) != 0;
}

Float:health(e, field = pev_health)
{
    new Float:hp;
    pev(e, field, hp);
    return hp;
}

setHooks(bool:active)
{
    for (new i; i < sizeof events; ++i) {
        if (!events[i]) continue;
        if (active) enable_event(events[i]);
        else disable_event(events[i]);
    }
    for (new i; i < sizeof playerDamage; ++i) {
        if (playerDamage[i]) {
            if (active) EnableHookChain(playerDamage[i]);
            else DisableHookChain(playerDamage[i]);
        }
        if (monsterDamage[i]) {
            if (active) EnableHamForward(monsterDamage[i]);
            else DisableHamForward(monsterDamage[i]);
        }
    }
}

bool:prepare()
{
    // Long wave and vote messages are observed after MessageEnd in the AMXX event manager.
    static const messages[][] = {"SirenWave", "SirenShock", "CSOMapVote"};
    static const callbacks[][] = {"Wave", "Shock", "Ballot"};
    for (new i; i < sizeof events; ++i) if (!get_user_msgid(messages[i])) return false;
    for (new i; i < sizeof events; ++i) {
        if (!events[i])
            events[i] = register_event_ex(messages[i], callbacks[i], i ? RegisterEvent_Single : RegisterEvent_Global);
    }
    if (!playerDamage[0]) playerDamage[0] = RegisterHookChain(RG_CBasePlayer_TakeDamage, "PlayerBefore");
    if (!playerDamage[1]) playerDamage[1] = RegisterHookChain(RG_CBasePlayer_TakeDamage, "PlayerAfter", 1);
    if (!monsterDamage[0]) monsterDamage[0] = RegisterHam(Ham_TakeDamage, Reptile, "ReptileBefore");
    if (!monsterDamage[1]) monsterDamage[1] = RegisterHam(Ham_TakeDamage, Reptile, "ReptileAfter", 1);
    setHooks(false);
    return events[0] && events[1] && events[2] && playerDamage[0] && playerDamage[1] && monsterDamage[0] && monsterDamage[1];
}

public Control()
{
    new action[16];
    read_argv(1, action, charsmax(action));
    if (equal(action, "stop")) {
        stop();
    } else if (equal(action, "sample") && stream) {
        Sample();
    } else if (equal(action, "start") && !stream) {
        if (!prepare()) {
            server_print("[SI] Required special infected observation hooks are unavailable.");
            return;
        }
        new dir[160], path[208], map[32];
        get_localinfo("amxx_logs", dir, charsmax(dir));
        formatex(path, charsmax(path), "%s/si_team_observer.csv", dir);
        stream = fopen(path, "at");
        if (!stream) {
            server_print("[SI] Could not open %s", path);
            return;
        }
        wave = waves = 0;
        get_mapname(map, charsmax(map));
        fprintf(stream, "begin,%d,%s,%.6f^n", get_systime(), map, get_gametime());
        setHooks(true);
        Sample();
        set_task(0.5, "Sample", SampleTask, _, _, "b");
        server_print("[SI] Recording %s", path);
    } else {
        server_print("[SI] si_team_observe start|sample|stop (active=%d)", stream != 0);
    }
}

stop()
{
    if (!stream) return;
    remove_task(SampleTask);
    setHooks(false);
    fprintf(stream, "end,%.6f^n", get_gametime());
    fclose(stream);
    stream = wave = 0;
}

public plugin_end() { stop(); }

players(cast)
{
    new Float:now = get_gametime(), Float:p[3];
    for (new id = 1; id <= slots; ++id) {
        if (!human(id)) {
            if (cast) rosterUser[id] = 0;
            continue;
        }
        new user = get_user_userid(id), spawn = get_member(id, m_iNumSpawns);
        if (cast) {
            rosterUser[id] = user;
            rosterSpawn[id] = spawn;
        }
        pev(id, pev_origin, p);
        fprintf(stream, "player,%.6f,%d,%d,%d,%d,%d,%d,%.2f,%.2f,%.2f,%.2f^n", now,
            cast, id, user, spawn, get_member(id, m_iTeam), is_user_alive(id), health(id), p[0], p[1], p[2]);
    }
}

actors(const name[])
{
    new e = -1, Float:p[3];
    while ((e = rg_find_ent_by_class(e, name)) > 0) {
        pev(e, pev_origin, p);
        fprintf(stream, "actor,%.6f,%s,%d,%d,%d,%.2f,%.2f,%.2f,%.2f,%.2f^n", get_gametime(), name,
            e, pev_serial(e), pev(e, pev_deadflag), health(e), health(e, pev_max_health), p[0], p[1], p[2]);
    }
}

public Sample()
{
    if (!stream) return;
    new active, requested, maximum, map;
    if (csol_scenario_difficulty_info(active, requested, maximum, map))
        fprintf(stream, "difficulty,%.6f,%d,%d^n", get_gametime(), map, active);
    else
        fprintf(stream, "difficulty_unavailable,%.6f^n", get_gametime());
    players(0);
    actors(Reptile);
    actors(Siren);
    fflush(stream);
}

// read_datanum() includes the recipient at index zero. The native wave has
// 10 words and 64 bytes. Its public packet has no entity index.
public Wave(id)
{
    if (!stream || id) return;
    wave = 0;
    if (read_datanum() != 1 + 74) return;
    wave = ++waves;
    waveTime = _:get_gametime();
    for (new i; i < sizeof center; ++i) center[i] = read_data(i + 1);
    new e = -1, Float:p[3];
    emitter = emitterSerial = 0;
    while ((e = rg_find_ent_by_class(e, Siren)) > 0) {
        if (pev(e, pev_deadflag) != DEAD_NO) continue;
        pev(e, pev_origin, p);
        p[2] += 180.0; // siren_wave::SourceHeight
        if (_:p[0] != center[0] || _:p[1] != center[1] || _:p[2] != center[2]) continue;
        if (emitter) { emitter = emitterSerial = 0; break; }
        emitter = e;
        emitterSerial = pev_serial(e);
    }
    fprintf(stream, "wave,%d,%.6f,%d,%d,%d,%d,%d,%d^n", wave, Float:waveTime,
        waveTime, emitter, emitterSerial, center[0], center[1], center[2]);
    players(wave);
}

matchingCast(id, source, serial)
{
    return wave && source && source == emitter && serial == emitterSerial && _:get_gametime() == waveTime &&
        rosterUser[id] == get_user_userid(id) && rosterSpawn[id] == get_member(id, m_iNumSpawns) ? wave : 0;
}

public Shock(id)
{
    if (!stream || !human(id) || read_datanum() != 1 + 11) return;
    new source = read_data(11), serial = kind(source, Siren) ? pev_serial(source) : -1;
    new release = read_data(6), cast;
    if (release == waveTime && read_data(7) == center[0] && read_data(8) == center[1] && read_data(9) == center[2])
        cast = matchingCast(id, source, serial);
    // Packet generation, wire life and per-recipient seed are kept independently.
    fprintf(stream, "shock,%.6f,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d^n", get_gametime(), cast,
        id, get_user_userid(id), get_member(id, m_iNumSpawns), source, serial, release, read_data(1),
        read_data(2), read_data(3), read_data(4), read_data(5), read_data(10));
}

damage(const event[], const phase[], id, actor, inflictor, victim, Float:amount, bits, bool:incoming)
{
    if (!stream || !human(id) || !pev_valid(victim) || !pev_valid(actor)) return;
    new bool:siren = incoming && kind(actor, Siren);
    if (!siren && !kind(actor, Reptile)) return;
    new serial = pev_serial(actor), cast;
    if (incoming && siren && (bits & DMG_SONIC)) cast = matchingCast(id, actor, serial);
    fprintf(stream, "%s,%s,%.6f,%d,%d,%d,%d,%s,%d,%d,%d,%d,%.3f,%.3f^n", event, phase,
        get_gametime(), cast, id, get_user_userid(id), get_member(id, m_iNumSpawns), siren ? Siren : Reptile,
        actor, serial, inflictor, bits, amount, health(victim));
}

public PlayerBefore(id, inflictor, attacker, Float:amount, bits)
{
    damage("hurt", "pre", id, attacker, inflictor, id, amount, bits, true);
    return HC_CONTINUE;
}
public PlayerAfter(id, inflictor, attacker, Float:amount, bits)
{
    damage("hurt", "post", id, attacker, inflictor, id, amount, bits, true);
    return HC_CONTINUE;
}
public ReptileBefore(victim, inflictor, attacker, Float:amount, bits)
{
    damage("focus", "pre", attacker, victim, inflictor, victim, amount, bits, false);
    return HAM_IGNORED;
}
public ReptileAfter(victim, inflictor, attacker, Float:amount, bits)
{
    damage("focus", "post", attacker, victim, inflictor, victim, amount, bits, false);
    return HAM_IGNORED;
}

public VoteInput(id)
{
    if (stream && human(id) && read_argc() == 3) {
        new generation[12], choice[7];
        new genLength = read_argv(1, generation, charsmax(generation));
        new choiceLength = read_argv(2, choice, charsmax(choice));
        if (genLength <= 10 && choiceLength <= 5 && is_str_num(generation) && is_str_num(choice))
            fprintf(stream, "vote_input,%.6f,%d,%d,%d,%s,%s^n", get_gametime(), id,
                get_user_userid(id), get_member(id, m_iNumSpawns), generation, choice);
    }
    return PLUGIN_CONTINUE;
}

word16(pos) { return read_data(pos) | (read_data(pos + 1) << 8); }
word32(pos) { return word16(pos) | (word16(pos + 2) << 16); }

public Ballot(id)
{
    if (!stream || !human(id) || read_datanum() < 1 + 18 || read_data(1) != 1) return;
    new count = read_data(18);
    if (count < 1 || count > VoteOptions || read_datanum() != 1 + 18 + 3 * count) return;
    new phase = read_data(2), generation = word32(3), revision = word32(7), seconds = word16(11);
    new selected = word16(13), winner = word16(15), eligible = read_data(17);
    if (!generation || !revision || phase < 1 || phase > 3 || eligible > MAX_PLAYERS ||
        seconds > 120 || (phase != 1 && seconds) || (phase != 2 && winner)) return;
    new ids[VoteOptions], total, highest, selectedVotes, winnerVotes = -1;
    for (new i; i < count; ++i) {
        new pos = 19 + 3 * i, map = word16(pos), votes = read_data(pos + 2);
        if (!map || votes > MAX_PLAYERS) return;
        for (new j; j < i; ++j) if (ids[j] == map) return;
        ids[i] = map;
        total += votes;
        if (votes > highest) highest = votes;
        if (map == selected) selectedVotes = votes;
        if (map == winner) winnerVotes = votes;
    }
    if (total > eligible || (selected && !selectedVotes) || (phase == 2 && winnerVotes != highest)) return;
    fprintf(stream, "ballot,%.6f,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d^n", get_gametime(), id,
        get_user_userid(id), get_member(id, m_iNumSpawns), generation, revision, phase, selected, selectedVotes,
        winner, eligible, count, total, seconds);
}
