// Exercise the live player's Use and weapon paths on the unattended zs_trace fixture.
#include <amxmodx>
#include <cstrike>
#include <fakemeta>

new owner, buttons, applied;
new Float:look[3], Float:aimUntil, Float:buttonUntil;

public plugin_init()
{
    register_plugin("Scenario route input fixture", "1.0", "GoldCraft");
    new ip[32], map[32];
    get_cvar_string("ip", ip, charsmax(ip));
    get_mapname(map, charsmax(map));
    if (is_dedicated_server() && equal(ip, "127.0.0.1") && equal(map, "zs_trace"))
    {
        register_srvcmd("si_route_input", "configureInput");
        register_forward(FM_CmdStart, "onPlayerCommand");
    }
}

public configureInput()
{
    new op[12];
    read_argv(1, op, charsmax(op));
    if (equal(op, "release")) owner = 0;
    if (is_user_alive(1) && (get_user_flags(1) & ADMIN_CFG))
    {
        new Float:now = get_gametime();
        if (equal(op, "aim") && read_argc() == 4)
        {
            new value[24];
            read_argv(2, value, charsmax(value));
            look[0] = floatclamp(str_to_float(value), -89.0, 89.0);
            read_argv(3, value, charsmax(value));
            look[1] = str_to_float(value);
            owner = get_user_userid(1);
            aimUntil = now + 15.0;
            buttonUntil = now;
            applied = 0;
        }
        else if (owner == get_user_userid(1) && now < aimUntil)
        {
            if (equal(op, "use")) buttons = IN_USE;
            else if (equal(op, "fire")) buttons = IN_ATTACK;
            else if (equal(op, "reload")) buttons = IN_RELOAD;
            if (equal(op, "use") || equal(op, "fire") || equal(op, "reload"))
                buttonUntil = now + 0.5;
        }
    }
    server_print("route_user=%d commands=%d money=%d", owner, applied,
        is_user_connected(1) ? cs_get_user_money(1) : 0);
    return PLUGIN_HANDLED;
}

public onPlayerCommand(id, command, seed)
{
    if (id != 1 || !owner || owner != get_user_userid(id) || !is_user_alive(id))
        return FMRES_IGNORED;
    new Float:now = get_gametime();
    if (now >= aimUntil) return FMRES_IGNORED;
    set_uc(command, UC_ViewAngles, look);
    new pressed = get_uc(command, UC_Buttons) & ~(IN_ATTACK | IN_USE | IN_RELOAD);
    set_uc(command, UC_Buttons, now < buttonUntil ? pressed | buttons : pressed);
    ++applied;
    return FMRES_HANDLED;
}
