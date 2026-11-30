#include <amxmodx>
#include <fakemeta>
#include <cstrike>
#include <hamsandwich>

// Loopback-only regression course. Give real ordinary monsters a reproducible
// starting arrangement while leaving the native solidity and movement intact.
const MaxActors = 5;
new actors[MaxActors], serials[MaxActors], count, stream, thinking, stepping;
new cornerWalls[2], wallSerials[2];
new Float:expires, Float:from[3], Float:hpBefore;
new bool:damagePending, bool:reposition;
new Float:dodgeTo[3];
new contacted[64], contacts, victim[16], deaths, balance, frags;

stock Float:floatField(e, field)
{
    new Float:value;
    pev(e, field, value);
    return value;
}

bool:ordinary(e)
{
    if (e <= 0 || !pev_valid(e) || pev(e, pev_deadflag) != DEAD_NO ||
        floatField(e, pev_health) <= 0.0 || pev(e, pev_solid) != SOLID_SLIDEBOX)
        return false;
    new classname[32], model[80];
    pev(e, pev_classname, classname, charsmax(classname));
    pev(e, pev_model, model, charsmax(model));
    return equal(classname, "monster_entity") && contain(model, "models/player/") == 0;
}

bool:special(e)
{
    if (e <= 0 || !pev_valid(e)) return false;
    new classname[32];
    pev(e, pev_classname, classname, charsmax(classname));
    return equal(classname, "monster_scp682") || equal(classname, "monster_siren_head");
}

// Two short, fixed sides form a corner for the eastbound course. They leave
// the foot lane clear while blocking the zombie's outward and forward steps.
addCornerWall(slot, const Float:origin[3], const Float:mins[3], const Float:maxs[3])
{
    new e = engfunc(EngFunc_CreateNamedEntity, engfunc(EngFunc_AllocString, "info_target"));
    if (!pev_valid(e)) return;
    cornerWalls[slot] = e;
    wallSerials[slot] = pev_serial(e);
    set_pev(e, pev_classname, "si_pack_corner");
    set_pev(e, pev_solid, SOLID_BBOX);
    engfunc(EngFunc_SetSize, e, mins, maxs);
    engfunc(EngFunc_SetOrigin, e, origin);
    fprintf(stream, "corner,%.4f,%d,%d^n", get_gametime(), slot, e);
}

traceCorner(e, const Float:p[3], const phase[])
{
    // Endpoints match the four escape steps for the zombie placed to the
    // positive-Y side of the eastbound path. These reads leave both entities in place.
    static const Float:deltas[][2] = {{0.0,18.0}, {12.7279,12.7279}, {12.7279,-12.7279}, {18.0,0.0}};
    new tr = create_tr2(), Float:to[3], Float:fraction;
    to[2] = p[2];
    for (new i = 0; i < sizeof deltas; ++i) {
        to[0] = p[0] + deltas[i][0];
        to[1] = p[1] + deltas[i][1];
        engfunc(EngFunc_TraceMonsterHull, e, p, to, 0, e, tr);
        get_tr2(tr, TR_flFraction, fraction);
        fprintf(stream, "%s,%.4f,%d,%d,%d,%d,%d,%.4f^n", phase, get_gametime(), e, i,
            get_tr2(tr, TR_pHit), get_tr2(tr, TR_StartSolid), get_tr2(tr, TR_AllSolid), fraction);
    }
    free_tr2(tr);
}

stopCourse()
{
    for (new i = 0; i < sizeof cornerWalls; ++i) {
        new e = cornerWalls[i];
        if (e && pev_valid(e) && pev_serial(e) == wallSerials[i])
            engfunc(EngFunc_RemoveEntity, e);
        cornerWalls[i] = 0;
    }
    for (new i = 0; i < count; ++i) {
        new e = actors[i];
        if (!ordinary(e) || pev_serial(e) != serials[i]) continue;
        if (stream) {
            new Float:p[3];
            pev(e, pev_origin, p);
            fprintf(stream, "release,%.4f,%d,%.2f,%.2f,%.2f,%.1f^n",
                get_gametime(), e, p[0], p[1], p[2], floatField(e, pev_health));
        }
        set_pev(e, pev_nextthink, get_gametime() + 0.04);
    }
    count = thinking = stepping = 0;
    damagePending = reposition = false;
    if (stream) fclose(stream);
    stream = 0;
}

public plugin_init()
{
    register_plugin("Special infected crowd course", "1.1", "GoldCraft");
    new ip[32], map[32];
    get_cvar_string("ip", ip, charsmax(ip));
    get_mapname(map, charsmax(map));
    if (!is_dedicated_server() || !equal(ip, "127.0.0.1") || (!equal(map, "zs_trace") && !equal(map, "zs_decoy")))
        return;
    register_srvcmd("si_pack", "command");
    register_message(get_user_msgid("MPToCL"), "deathNotice");
    register_forward(FM_TraceMonsterHull, "bodyTrace", 1);
    register_forward(FM_TraceHull, "footTrace", 1);
    register_forward(FM_Think, "beforeThink");
    register_forward(FM_Think, "afterThink", 1);
    register_forward(FM_WalkMove, "beforeStep");
    register_forward(FM_WalkMove, "afterStep", 1);
    RegisterHam(Ham_TakeDamage, "player", "beforeDamage");
    RegisterHam(Ham_TakeDamage, "player", "afterDamage", 1);
}

public plugin_end() { stopCourse(); }

public beforeThink(e)
{
    if (!stream) return FMRES_IGNORED;
    if (get_gametime() >= expires) {
        stopCourse();
        return FMRES_IGNORED;
    }
    if (special(e) && is_user_connected(1)) {
        thinking = e;
        contacts = deaths = 0;
        balance = cs_get_user_money(1);
        frags = get_user_frags(1);
    }
    for (new i = 0; i < count; ++i) {
        if (actors[i] != e || !ordinary(e) || pev_serial(e) != serials[i]) continue;
        set_pev(e, pev_nextthink, get_gametime() + 0.075);
        return FMRES_SUPERCEDE;
    }
    return FMRES_IGNORED;
}

recordBodyHit(hit, const shape[])
{
    if (!ordinary(hit)) return;
    if (contacts < sizeof contacted) contacted[contacts++] = hit;
    fprintf(stream, "%s,%.4f,%d,%d,%d^n", shape, get_gametime(), thinking, hit, pev_serial(hit));
}

public bodyTrace(e, const Float:start[3], const Float:end[3], ignore, skip, trace)
{
    if (!stream || !thinking) return FMRES_IGNORED;
    new hit = get_tr2(trace, TR_pHit);
    if (e == thinking) {
        recordBodyHit(hit, "torsoHit");
    } else if (e == skip && ordinary(e)) {
        new Float:fraction;
        get_tr2(trace, TR_flFraction, fraction);
        fprintf(stream, "pushTrace,%.4f,%d,%d,%d,%d,%d,%.4f,%.2f,%.2f,%.2f,%.2f^n",
            get_gametime(), thinking, e, hit, get_tr2(trace, TR_StartSolid),
            get_tr2(trace, TR_AllSolid), fraction, start[0], start[1], end[0], end[1]);
    }
    return FMRES_IGNORED;
}

public footTrace(const Float:start[3], const Float:end[3], ignore, hull, skip, trace)
{
    if (stream && thinking && skip == thinking && !ignore && hull == HULL_HEAD)
        recordBodyHit(get_tr2(trace, TR_pHit), "footHit");
    return FMRES_IGNORED;
}

public deathNotice(msg, dest, id)
{
    if (!stream || !thinking || id != 1 || get_msg_args() != 2 || get_msg_arg_int(1) != 200)
        return PLUGIN_CONTINUE;
    new e = get_msg_arg_int(2), n;
    for (new i = 0; i < contacts; ++i) if (contacted[i] == e) ++n;
    fprintf(stream, "death,%.4f,%d,%d,%d,%d,%d,%d^n", get_gametime(), thinking, e,
        pev(e, pev_deadflag), pev(e, pev_solid), n, pev_serial(e));
    if (deaths < sizeof victim) victim[deaths++] = e;
    return PLUGIN_CONTINUE;
}

public afterThink(e)
{
    if (!stream || !thinking || e != thinking) return FMRES_IGNORED;
    for (new i = 0; i < deaths; ++i) {
        new v = victim[i];
        // A pooled monster can return in the same edict with the same serial.
        // End its hold as soon as the death owner has released the collision.
        if (pev(v, pev_deadflag) == DEAD_DEAD && pev(v, pev_solid) == SOLID_NOT) {
            for (new j = 0; j < count; ++j)
                if (actors[j] == v && serials[j] == pev_serial(v)) actors[j] = 0;
        }
        fprintf(stream, "afterDeath,%.4f,%d,%d,%d,%d,%d,%d,%d,%d^n", get_gametime(), thinking, v,
            pev(v, pev_deadflag), pev(v, pev_solid), balance, cs_get_user_money(1), frags, get_user_frags(1));
    }
    thinking = 0;
    if (!special(e) || !is_user_alive(1)) return FMRES_IGNORED;
    new Float:p[3], Float:b[3], Float:a[3];
    pev(e, pev_origin, p);
    pev(e, pev_angles, a);
    pev(1, pev_origin, b);
    new seq = pev(e, pev_sequence);
    fprintf(stream, "pose,%.4f,%d,%d,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f^n",
        get_gametime(), e, seq, floatField(e, pev_frame), p[0], p[1], p[2], a[1], b[0], b[1], b[2], floatField(1, pev_health));
    if (reposition && (seq == 2 || seq == 3)) {
        reposition = false;
        server_cmd("si_siren_course pin %.2f %.2f %.2f 20", dodgeTo[0], dodgeTo[1], dodgeTo[2]);
        server_exec();
        fprintf(stream, "dodge,%.4f^n", get_gametime());
    }
    return FMRES_IGNORED;
}

public beforeStep(e, Float:yaw, Float:stride, mode)
{
    if (stream && thinking && ordinary(e)) {
        stepping = e;
        pev(e, pev_origin, from);
    }
    return FMRES_IGNORED;
}

public afterStep(e, Float:yaw, Float:stride, mode)
{
    if (!stream || !stepping || stepping != e) return FMRES_IGNORED;
    stepping = 0;
    new Float:p[3];
    pev(e, pev_origin, p);
    fprintf(stream, "push,%.4f,%d,%d,%d,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%d^n",
        get_gametime(), thinking, e, get_orig_retval(), from[0], from[1], from[2], p[0], p[1], p[2], !!(pev(e, pev_flags) & FL_ONGROUND));
    return FMRES_IGNORED;
}

public beforeDamage(id, inflictor, attacker, Float:amount, bits)
{
    if (stream && id == 1 && special(attacker)) {
        damagePending = true;
        hpBefore = floatField(id, pev_health);
    }
    return HAM_IGNORED;
}

public afterDamage(id, inflictor, attacker, Float:amount, bits)
{
    if (stream && damagePending && id == 1 && special(attacker)) {
        damagePending = false;
        fprintf(stream, "hit,%.4f,%d,%d,%d,%.2f,%.2f,%.2f,%d^n",
            get_gametime(), attacker, inflictor, pev(attacker, pev_sequence), amount, hpBefore, floatField(id, pev_health), bits);
    }
    return HAM_IGNORED;
}

readPoint(first, Float:point[3])
{
    new arg[32];
    for (new i = 0; i < 3; ++i) {
        read_argv(first + i, arg, charsmax(arg));
        point[i] = str_to_float(arg);
    }
}

public command()
{
    new op[16], arg[16];
    read_argv(1, op, charsmax(op));
    if (equal(op, "end")) stopCourse();
    if (equal(op, "begin")) {
        stopCourse();
        stream = fopen("addons/amxmodx/logs/si_pack_course.csv", "wt");
        expires = get_gametime() + 90.0;
    }
    if (stream && equal(op, "dodge") && read_argc() == 5) {
        readPoint(2, dodgeTo);
        reposition = true;
    }
    if (stream && equal(op, "hold") && read_argc() == 6 && count < MaxActors) {
        read_argv(2, arg, charsmax(arg));
        new e = str_to_num(arg);
        if (ordinary(e)) {
            for (new i = 0; i < count; ++i)
                if (actors[i] == e) return PLUGIN_HANDLED;
            new Float:p[3], Float:v[3];
            readPoint(3, p);
            set_pev(e, pev_velocity, v);
            engfunc(EngFunc_SetOrigin, e, p);
            engfunc(EngFunc_DropToFloor, e);
            pev(e, pev_origin, p);
            actors[count] = e;
            serials[count++] = pev_serial(e);
            fprintf(stream, "hold,%.4f,%d,%.2f,%.2f,%.2f,%d,%.1f^n", get_gametime(), e, p[0], p[1], p[2], !!(pev(e, pev_flags) & FL_ONGROUND), floatField(e, pev_health));
        }
    }
    if (stream && equal(op, "corner") && count == 1 && !cornerWalls[0] && !cornerWalls[1] &&
        ordinary(actors[0]) && pev_serial(actors[0]) == serials[0]) {
        new Float:p[3];
        pev(actors[0], pev_origin, p);
        traceCorner(actors[0], p, "beforeCorner");
        addCornerWall(0, p, Float:{-40.0,17.0,-36.0}, Float:{40.0,21.0,36.0});
        addCornerWall(1, p, Float:{17.0,1.0,-36.0}, Float:{21.0,22.0,36.0});
        traceCorner(actors[0], p, "afterCorner");
    }
    server_print("pack=%d held=%d", !!stream, count);
    return PLUGIN_HANDLED;
}
