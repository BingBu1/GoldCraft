// A fixed brush for native NPC pursuit tests in the zs_decoy courtyard.
#include <amxmodx>
#include <cstrike>
#include <fakemeta>
#include <reapi>

new obstacle, obstacleSerial;
new bool:camera;

bool:hasObstacle()
{
    return obstacle > 0 && pev_valid(obstacle) && pev_serial(obstacle) == obstacleSerial;
}

public plugin_init()
{
    register_plugin("Special infected courtyard obstacle", "1.0", "GoldCraft");
    new ip[32], map[32];
    get_cvar_string("ip", ip, charsmax(ip));
    get_mapname(map, charsmax(map));
    if (is_dedicated_server() && equal(ip, "127.0.0.1") && equal(map, "zs_decoy"))
        {
        register_srvcmd("si_obstacle", "command");
        register_forward(FM_PlayerPreThink, "pinAngles");
    }
}

public pinAngles(id)
{
    if (camera && id==1 && is_user_alive(id)) {
        new const Float:look[3] = {-13.0,180.0,0.0};
        set_pev(id, pev_angles, look);
        set_pev(id, pev_v_angle, look);
        set_pev(id, pev_fixangle, 1);
    }
    return FMRES_IGNORED;
}

clearObstacle()
{
    if (hasObstacle()) engfunc(EngFunc_RemoveEntity, obstacle);
    obstacle = obstacleSerial = 0;
}

public plugin_end() { clearObstacle(); }

public command()
{
    new op[16];
    read_argv(1, op, charsmax(op));
    if (equal(op, "clear")) clearObstacle();
    if (equal(op, "camera")) camera = true;
    if (equal(op, "release")) camera = false;
    if (equal(op, "place") && read_argc() == 5 && !hasObstacle()) {
        new Float:offset[3], arg[24];
        for (new i = 0; i < 3; ++i) {
            read_argv(i+2, arg, charsmax(arg));
            offset[i] = str_to_float(arg);
        }
        new ent = rg_create_entity("func_wall");
        if (!is_nullent(ent)) {
            set_entvar(ent, var_model, "*162");
            dllfunc(DLLFunc_Spawn, ent);
            if (pev_valid(ent)) {
                engfunc(EngFunc_SetOrigin, ent, offset);
                obstacle = ent;
                obstacleSerial = pev_serial(ent);
            }
        }
    }
    new Float:lo[3], Float:hi[3];
    if (hasObstacle()) {
        pev(obstacle, pev_absmin, lo);
        pev(obstacle, pev_absmax, hi);
    }
    server_print("wall=%d bounds=%.2f,%.2f,%.2f/%.2f,%.2f,%.2f money=%d", hasObstacle()?obstacle:0,
        lo[0], lo[1], lo[2], hi[0], hi[1], hi[2], is_user_connected(1)?cs_get_user_money(1):0);
    new names[][] = {"monster_scp682","monster_siren_head"};
    for (new kind = 0; kind < sizeof names; ++kind) {
        new ent = -1;
        while ((ent=engfunc(EngFunc_FindEntityByString, ent, "classname", names[kind]))>0) {
            if (!pev_valid(ent) || (pev(ent, pev_flags) & FL_KILLME)) continue;
            new Float:hp, Float:point[3];
            pev(ent, pev_health, hp);
            pev(ent, pev_origin, point);
            server_print("actor=%s id=%d serial=%d hp=%.1f xyz=%.2f,%.2f,%.2f",
                names[kind], ent, pev_serial(ent), hp, point[0], point[1], point[2]);
        }
    }
    return PLUGIN_HANDLED;
}
