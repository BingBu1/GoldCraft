// SPDX-License-Identifier: GPL-3.0-or-later
// Explicit test on a dedicated loopback zs_deadend server, with a single human
// observer and one engine bot. The bot stays a bot and never receives a gun.
// Replay one observed shot on that actor's own command, preserving the original
// flags and parameters. Synthetic spin packets exercise the receiver separately.
#include <amxmodx>
#include <fakemeta>
#include <reapi>

new actor, actorSerial, actorUser, observerUser;
new Float:nextMove;
new capturedGun, capturedItem, capturedSerial, capturedCount, capturedEvent, capturedFlags, replays;
new Float:shotDelay, Float:shotOrigin[3], Float:shotAngles[3], Float:shotF1, Float:shotF2;
new shotI1, shotI2, shotB1, shotB2;
new pending, spinMessage, spinPackets, rejected, stopEvents;
new firstFire, secondFire, stopEvent;


public plugin_init()
{
    register_plugin("Scenario machine gun observer test", "1", "GoldCraft");
    new ip[32], map[32];
    get_cvar_string("ip", ip, charsmax(ip));
    get_mapname(map, charsmax(map));
    if (!is_dedicated_server() || !equal(ip, "127.0.0.1") || !equal(map, "zs_deadend")) return;
    register_srvcmd("gc_mg_observer", "Command");
    register_forward(FM_StartFrame, "MoveActor");
    RegisterHookChain(RG_CBasePlayer_Spawn, "PostSpawn", true);
    register_forward(FM_PlaybackEvent, "PostPlayback", 1);
    register_forward(FM_CmdStart, "ActorCommand");
    spinMessage = get_user_msgid("CSOLMGSpin");
}

bool:Viewer()
{
    if (!is_user_connected(1) || is_user_bot(1) || is_user_hltv(1) || !is_user_alive(1)) return false;
    new ip[32];
    get_user_ip(1, ip, charsmax(ip), true);
    return equal(ip, "127.0.0.1") != 0 && get_cvar_num("csol_game_mode") == 2 &&
        (!observerUser || get_user_userid(1) == observerUser);
}

bool:Owned()
{
    return actor > 1 && actor <= MaxClients && is_user_connected(actor) && is_user_bot(actor)
        && get_user_userid(actor) == actorUser && pev_serial(actor) == actorSerial;
}

public PostSpawn(index)
{
    if (index == actor && Owned())
        set_pev(index, pev_flags, pev(index, pev_flags) | FL_FAKECLIENT | FL_CLIENT);
    return HC_CONTINUE;
}

bool:ActiveGun()
{
    return capturedGun && Viewer() && Owned() && is_user_alive(actor) &&
        capturedItem > MaxClients && pev_valid(capturedItem) == 2 &&
        pev_serial(capturedItem) == capturedSerial && get_member(1, m_pActiveItem) == capturedItem &&
        get_member(capturedItem, m_iId) == capturedGun;
}

Arm()
{
    capturedGun = capturedCount = capturedEvent = pending = 0;
    new item = get_member(1, m_pActiveItem);
    if (item <= MaxClients || pev_valid(item) != 2) return;
    new gun = get_member(item, m_iId);
    if (gun != 45 && gun != 59 && gun != 76 && gun != 77) return;
    capturedItem = item;
    capturedSerial = pev_serial(item);
    capturedGun = gun;
}

public PostPlayback(flags, id, event, Float:delay, const Float:origin[3], const Float:angles[3],
    Float:f1, Float:f2, i1, i2, b1, b2)
{
    if (id != 1 || !ActiveGun()) return FMRES_IGNORED;
    // The ID comes from the active item, never the two event booleans.
    new bool:rotary = capturedGun == 59 || capturedGun == 76;
    new bool:stopping = rotary && pev(1, pev_weaponanim) == 5;
    #if defined GC_MG_LEGACY
        new expected = !stopping && (capturedGun == 76 || capturedGun == 77) ? 1 : 0;
    #else
        const expected = 0;
    #endif
    if (flags != FEV_NOTHOST || !event || b1 != expected || b2 || delay != 0.0)
    {
        ++rejected;
        return FMRES_IGNORED;
    }
    if (stopping)
    {
        if (event != capturedEvent && capturedEvent && (!stopEvent || event == stopEvent)
            && !i1 && !i2 && f1 == 0.0 && f2 == 0.0)
        {
            stopEvent = event;
            ++stopEvents;
        }
        else ++rejected;
        return FMRES_IGNORED;
    }
    new familyEvent = rotary ? secondFire : firstFire;
    if ((rotary && pev(1, pev_weaponanim) != 4) || (familyEvent && familyEvent != event) ||
        (capturedEvent && event != capturedEvent) || get_member(capturedItem, m_Weapon_iClip) >= 200)
    {
        ++rejected;
        return FMRES_IGNORED;
    }
    if (!rotary) firstFire = event;
    else secondFire = event;
    if (!capturedCount)
    {
        capturedEvent = event;
        capturedFlags = flags;
        shotDelay = delay;
        shotOrigin = origin;
        shotAngles = angles;
        shotF1 = f1;
        shotF2 = f2;
        shotI1 = i1;
        shotI2 = i2;
        shotB1 = b1;
        shotB2 = b2;
    }
    ++capturedCount;
    return FMRES_IGNORED;
}

public ActorCommand(id, cmd, seed)
{
    if (id != actor || !pending) return FMRES_IGNORED;
    pending = 0;
    if (!ActiveGun() || !capturedCount || !capturedEvent || get_playersnum(1) != 2)
        return FMRES_IGNORED;
    // RunPlayerMove binds host_client to this bot for the duration of CmdStart.
    // No instruction to attack or user command change is needed.
    engfunc(EngFunc_PlaybackEvent, capturedFlags, actor, capturedEvent, shotDelay, shotOrigin, shotAngles,
        shotF1, shotF2, shotI1, shotI2, shotB1, shotB2);
    ++replays;
    return FMRES_IGNORED;
}

SendSpin(volume, direction, source)
{
    if (!spinMessage || !ActiveGun() || (capturedGun != 59 && capturedGun != 76) || get_playersnum(1) != 2) return;
    message_begin(MSG_ONE, spinMessage, _, 1);
    write_byte(volume);
    write_byte(direction);
    write_byte(source);
    message_end();
    ++spinPackets;
}

Cleanup()
{
    pending = capturedGun = capturedCount = capturedEvent = 0;
    if (Owned()) rh_drop_client(actor, "Machine gun observer test complete");
    actor = actorSerial = actorUser = observerUser = 0;
}

public plugin_end() { Cleanup(); }

Create()
{
    if (actor || !Viewer() || get_playersnum(1) != 1) return;
    observerUser = get_user_userid(1);
    new slot = engfunc(EngFunc_CreateFakeClient, "Local_Scenario_MG");
    if (slot <= 1 || !is_user_connected(slot) || !is_user_bot(slot)) return;
    actor = slot;
    actorUser = get_user_userid(slot);
    if (pev_valid(slot) == 2) engfunc(EngFunc_FreeEntPrivateData, slot);
    actorSerial = pev_serial(slot);
    PostSpawn(slot);
    dllfunc(DLLFunc_ClientPutInServer, slot);
    if (!Owned() || pev_valid(slot) != 2) return;
    PostSpawn(slot);
    set_member(slot, m_iMenu, Menu_ChooseTeam);
    set_member(slot, m_iJoiningState, PICKINGTEAM);
    engclient_cmd(slot, "jointeam", "2");
    engclient_cmd(slot, "specmode", "3");
    engclient_cmd(slot, "joinclass", "1");
}

public MoveActor()
{
    if (!actor || !Owned() || pev_valid(actor) != 2) return FMRES_IGNORED;
    new Float:now = get_gametime();
    if (now < nextMove) return FMRES_IGNORED;
    nextMove = now + 0.01;
    // Point down at a nearby section of the floor. No user input is sent.
    new Float:angles[3] = {65.0, 180.0, 0.0};
    engfunc(EngFunc_RunPlayerMove, actor, angles, 0.0, 0.0, 0.0, 0, 0, 10);
    return FMRES_IGNORED;
}

Place()
{
    new Float:pos[3], Float:spot[3], Float:stop[3], trace = create_tr2(), placed;
    get_entvar(1, var_origin, pos);
    static const Float:offsets[][2] = {
        {-96.0, -32.0}, {-96.0, 32.0}, {96.0, 32.0}, {96.0, -32.0},
        {0.0, -96.0}, {0.0, 96.0}
    };
    for (new i; i < sizeof offsets; ++i)
    {
        spot[0] = pos[0] + offsets[i][0];
        spot[1] = pos[1] + offsets[i][1];
        spot[2] = pos[2] + 2.0;
        engfunc(EngFunc_TraceHull, spot, spot, 0, HULL_HUMAN, actor, trace);
        if (get_tr2(trace, TR_StartSolid) || get_tr2(trace, TR_AllSolid)) continue;
        stop = spot;
        stop[2] -= 18.0;
        engfunc(EngFunc_TraceHull, spot, stop, 0, HULL_HUMAN, actor, trace);
        new Float:frac;
        get_tr2(trace, TR_flFraction, frac);
        if (frac >= 1.0) continue;
        engfunc(EngFunc_TraceLine, pos, spot, IGNORE_MONSTERS, 1, trace);
        get_tr2(trace, TR_flFraction, frac);
        if (frac < 1.0) continue;
        engfunc(EngFunc_SetOrigin, actor, spot);
        placed = i + 1;
        break;
    }
    free_tr2(trace);
    return placed;
}

public Command()
{
    new op[16], placed;
    read_argv(1, op, charsmax(op));
    if (equal(op, "end"))
    {
        Cleanup();
        server_print("OBSERVER stopped=1");
        return PLUGIN_HANDLED;
    }
    if (!Viewer()) return PLUGIN_HANDLED;
    if (equal(op, "create")) Create();
    new live, current, clip, anim, ready, joining = -1, gun, flags, dist, yaw;
    if (Owned() && pev_valid(actor) == 2)
    {
        live = is_user_alive(actor);
        joining = get_member(actor, m_iJoiningState);
        if (live)
        {
            if (equal(op, "place")) placed = Place();
            if (equal(op, "capture")) Arm();
            if (equal(op, "replay") && ActiveGun() && capturedEvent) pending = 1;
            if (equal(op, "up")) SendSpin(191, 0, actor);
            if (equal(op, "down")) SendSpin(127, 1, actor);
            if (equal(op, "filters"))
            {
                SendSpin(191, 0, 1);
                SendSpin(191, 1, 1);
                SendSpin(0, 0, actor);
                SendSpin(127, 2, actor);
                SendSpin(191, 0, 0);
                SendSpin(127, 1, 33);
            }
            current = get_member(actor, m_pActiveItem);
            if (current > MaxClients && pev_valid(current)==2)
            {
                gun = get_member(current, m_iId);
                clip = get_member(current, m_Weapon_iClip);
            }
            anim = pev(actor, pev_weaponanim);
            ready = get_member(actor, m_bCanShoot);
            flags = !!(pev(actor, pev_flags) & FL_FAKECLIENT);
            new Float:at[3], Float:from[3], Float:delta[3], Float:look[3];
            get_entvar(actor, var_origin, at);
            get_entvar(1, var_origin, from);
            dist = floatround(get_distance_f(at, from));
            for (new k; k < 3; ++k) delta[k] = at[k] - from[k];
            vector_to_angle(delta, look);
            yaw = floatround(look[1]);
        }
    }
    server_print("OBSERVER bot=%d owned=%d userid=%d flags=%d live=%d joining=%d ready=%d freeze=%d placed=%d dist=%d yaw=%d ent=%d gun=%d clip=%d anim=%d captured=%d count=%d event=%d replays=%d pending=%d spin=%d rejected=%d stops=%d mg3=%d m134=%d stop=%d b1=%d b2=%d",
        actor, Owned(), actorUser, flags, live, joining, ready, get_member_game(m_bFreezePeriod), placed, dist, yaw,
        current, gun, clip, anim, capturedGun, capturedCount, capturedEvent, replays, pending, spinPackets, rejected,
        stopEvents, firstFire, secondFire, stopEvent, capturedCount ? shotB1 : -1, capturedCount ? shotB2 : -1);
    return PLUGIN_HANDLED;
}
