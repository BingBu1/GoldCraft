#include <amxmodx>
#include <cstrike>
#include <fakemeta>
#include <hamsandwich>

new bool:activeCourse;
new sprintStarts, sprintStops, grants, revocations, eligible, energyFlags;
new Float:energy, Float:capacity, Float:walkEnd, Float:firstPosition[3], owner, moveCommands;
new Float:peak, Float:distanceMoved, Float:firstCap, Float:lowestCap, Float:highestCap;
new Float:armedUntil, Float:waveAt, Float:walkStart, Float:lastMotion;
new firstGrant, motionSawGrant;

public plugin_init()
{
    register_plugin("Siren sprint course", "1.0", "GoldCraft");
    new host[32], map[32];
    get_cvar_string("ip", host, charsmax(host));
    get_mapname(map, charsmax(map));
    if (!is_dedicated_server() || !equal(host, "127.0.0.1") || !equal(map, "zs_decoy")) return;
    activeCourse = true;
    register_srvcmd("si_sprint", "control");
    register_clcmd("sprintON", "observeStart");
    register_clcmd("sprintOFF", "observeStop");
    RegisterHam(Ham_TakeDamage, "player", "observeShockDamage", 1);
    register_forward(FM_CmdStart, "move");
    register_forward(FM_PlayerPostThink, "observeMovement", 1);
}

public plugin_cfg()
{
    if (!activeCourse) return;
    new run = get_user_msgid("CsoRun"), stamina = get_user_msgid("CsoEnergy");
    if (run) register_message(run, "observeGrant");
    if (stamina) register_message(stamina, "observeEnergy");
}

public observeStart(id) { if (id == 1) sprintStarts++; return PLUGIN_CONTINUE; }
public observeStop(id) { if (id == 1) sprintStops++; return PLUGIN_CONTINUE; }

public observeGrant(message, dest, id)
{
    if (id == 1 && get_msg_args() == 14 && get_msg_arg_int(1) == 2) {
        switch (get_msg_arg_int(2)) {
            case 0: { eligible = 0; revocations++; }
            case 1: { eligible = 1; grants++; }
        }
    }
    return PLUGIN_CONTINUE;
}

Float:readFloatBytes(start)
{
    new bits;
    for (new i = 0; i < 4; i++) bits |= (get_msg_arg_int(start + i) & 255) << (i * 8);
    return Float:bits;
}

public observeEnergy(message, dest, id)
{
    if (id == 1 && get_msg_args() == 22 && get_msg_arg_int(1) == 1) {
        energyFlags = get_msg_arg_int(2);
        energy = readFloatBytes(15);
        capacity = readFloatBytes(19);
    }
    return PLUGIN_CONTINUE;
}

startMovement()
{
    owner = get_user_userid(1);
    walkStart = get_gametime();
    walkEnd = walkStart + 0.48;
    lastMotion = 0.0;
    pev(1, pev_origin, firstPosition);
    pev(1, pev_maxspeed, firstCap);
    lowestCap = highestCap = firstCap;
    distanceMoved = peak = 0.0;
    moveCommands = 0;
    firstGrant = motionSawGrant = eligible;
}

public observeShockDamage(id, inflictor, attacker, Float:damage, bits)
{
    if (id != 1 || armedUntil <= get_gametime() || !is_user_alive(1) || owner != get_user_userid(1) ||
        !(bits & DMG_SONIC) || damage <= 0.0 || !pev_valid(attacker)) return HAM_IGNORED;
    new classname[40];
    pev(attacker, pev_classname, classname, charsmax(classname));
    if (!equal(classname, "monster_siren_head")) return HAM_IGNORED;
    armedUntil = 0.0;
    waveAt = get_gametime();
    set_task(0.75, "moveAfterShock");
    return HAM_IGNORED;
}

public moveAfterShock()
{
    if (is_user_alive(1) && owner == get_user_userid(1)) startMovement();
}

public control()
{
    if (!is_user_alive(1) || !(get_user_flags(1) & ADMIN_CFG)) {
        server_print("alive=0");
        return PLUGIN_HANDLED;
    }
    new op[16];
    read_argv(1, op, charsmax(op));
    if (equal(op, "move")) startMovement();
    if (equal(op, "arm")) {
        owner = get_user_userid(1);
        armedUntil = get_gametime() + 12.0;
        waveAt = 0.0;
    }
    new Float:cap;
    pev(1, pev_maxspeed, cap);
    server_print("alive=1 user=%d t=%.4f cap=%.2f energy=%.2f capacity=%.2f flags=%d grant=%d grants=%d revokes=%d on=%d off=%d commands=%d peak=%.2f travelled=%.2f cap0=%.2f capMin=%.2f capMax=%.2f money=%d",
        get_user_userid(1), get_gametime(), cap, energy, capacity, energyFlags, eligible,
        grants, revocations, sprintStarts, sprintStops, moveCommands, peak, distanceMoved,
        firstCap, lowestCap, highestCap, cs_get_user_money(1));
    server_print("clock=1 waveAt=%.4f walkStart=%.4f lastMotion=%.4f startGrant=%d sawGrant=%d",
        waveAt, walkStart, lastMotion, firstGrant, motionSawGrant);
    return PLUGIN_HANDLED;
}

bool:walking(id)
{
    return id == 1 && walkEnd > get_gametime() && is_user_alive(id) && owner == get_user_userid(id);
}

public move(id, cmd, seed)
{
    if (!walking(id)) return FMRES_IGNORED;
    new Float:look[3] = {0.0, 180.0, 0.0};
    set_uc(cmd, UC_ViewAngles, look);
    set_uc(cmd, UC_ForwardMove, 400.0);
    set_uc(cmd, UC_SideMove, 0.0);
    set_uc(cmd, UC_Buttons, get_uc(cmd, UC_Buttons) | IN_FORWARD);
    moveCommands++;
    return FMRES_HANDLED;
}

public observeMovement(id)
{
    if (!walking(id)) return FMRES_IGNORED;
    lastMotion = get_gametime();
    motionSawGrant |= eligible;
    new Float:pos[3], Float:velocity[3], Float:cap;
    pev(id, pev_origin, pos);
    pev(id, pev_velocity, velocity);
    pev(id, pev_maxspeed, cap);
    new Float:x = pos[0] - firstPosition[0], Float:y = pos[1] - firstPosition[1];
    distanceMoved = floatmax(distanceMoved, floatsqroot(x*x + y*y));
    peak = floatmax(peak, floatsqroot(velocity[0]*velocity[0] + velocity[1]*velocity[1]));
    lowestCap = floatmin(cap, lowestCap);
    highestCap = floatmax(cap, highestCap);
    return FMRES_IGNORED;
}
