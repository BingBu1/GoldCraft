// SPDX-License-Identifier: GPL-3.0-or-later
// Dedicated loopback test only. Never installed by the game or release tools.
// Observe real account / life / MPToCL state. Optional one-shot test inputs
// come exclusively from the local operator's fixture directory.
#include <amxmodx>
#include <reapi>

new bool:enabled, bool:actor, stage, lastMoney, lastAlive;
new Float:lastHP, Float:lastMax;

public plugin_init()
{
    register_plugin("Scenario purchase observations","1","GoldCraft contributors");
    new bind[32], map[64];
    get_cvar_string("ip",bind,charsmax(bind));
    if (!is_dedicated_server() || !equal(bind,"127.0.0.1") || !file_exists("addons/amxmodx/data/classic_fixture.test")) return;
    enabled=true;
    new msg=get_user_msgid("MPToCL");
    if (msg) register_message(msg,"Observe");
    get_mapname(map,charsmax(map));
    Report("map %s message=%d",map,msg);
    set_task(0.2,"ReadVitals",0,"",0,"b");
}

Report(const format[],any:...)
{
    new line[196];
    vformat(line,charsmax(line),format,2);
    log_to_file("scene_classic.log","%.3f %s",get_gametime(),line);
}

public client_putinserver(id)
{
    if (!enabled || id!=1) return;
    new ip[40];
    get_user_ip(id,ip,charsmax(ip),1);
    actor=equal(ip,"127.0.",6) && get_cvar_num("sv_lan")==1 && !is_user_bot(id) && !is_user_hltv(id);
    lastMoney=-1;
    lastAlive=-1;
    Report("local actor=%d",actor);
}

public client_disconnected(id,bool:drop,message[],maxlen)
{
    if (enabled && id==1)
    {
        actor=false;
        Report("disconnect");
    }
}

public Observe(msg,dest,id)
{
    if (get_msg_args()<2 || get_msg_arg_int(1)!=27) return PLUGIN_CONTINUE;
    if (id==1 && get_msg_arg_int(2)==1 && get_msg_args()==6)
        Report("levels hp=%d atk=%d max=%d percent=%d cash=%d current=%.2f",
            get_msg_arg_int(5),get_msg_arg_int(6),get_msg_arg_int(3),get_msg_arg_int(4),
            get_member(1,m_iAccount),Float:get_entvar(1,var_health));
    if (get_msg_arg_int(2)==3 && get_msg_args()==5 && stage!=get_msg_arg_int(3))
    {
        stage=get_msg_arg_int(3);
        Report("stage %d total=%d",stage,get_msg_arg_int(4));
    }
    return PLUGIN_CONTINUE;
}

public ReadVitals()
{
    if (!actor || get_playersnum(1)!=1 || !is_user_connected(1)) return;
    new alive=is_user_alive(1);
    if (alive && file_exists("addons/amxmodx/data/classic_fixture.wound") && delete_file("addons/amxmodx/data/classic_fixture.wound"))
    {
        set_entvar(1,var_health,47.25);
        Report("fixture wound");
    }
    if (alive && file_exists("addons/amxmodx/data/classic_fixture.cash") && delete_file("addons/amxmodx/data/classic_fixture.cash"))
    {
        rg_add_account(1,30000,AS_SET,false);
        Report("fixture cash");
    }
    new cash=get_member(1,m_iAccount);
    new Float:hp=get_entvar(1,var_health),Float:cap=get_entvar(1,var_max_health);
    if (cash==lastMoney && hp==lastHP && cap==lastMax && alive==lastAlive) return;
    lastMoney=cash;
    lastHP=hp;
    lastMax=cap;
    lastAlive=alive;
    Report("state alive=%d cash=%d hp=%.2f max=%.2f",alive,cash,hp,cap);
}
