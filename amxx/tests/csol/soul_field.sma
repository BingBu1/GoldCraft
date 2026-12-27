// SPDX-License-Identifier: GPL-3.0-or-later
// Loopback-only measurement. Extra HP on the sole test player, no shots,
// weapon state, monster attributes, map progress or input injected.
#include <amxmodx>
#include <reapi>
#include <fakemeta>
#include <hamsandwich>

new bool:hooked, bool:authorized, stage, watched, Float:baseline, Float:plate;
public plugin_init()
{
    register_plugin("Soul field checks","1","GoldCraft contributors");
    new bind[32],level[32];
    get_cvar_string("ip",bind,charsmax(bind));
    get_mapname(level,charsmax(level));
    if (!is_dedicated_server() || !equal(bind,"127.0.0.1") ||
        !file_exists("addons/amxmodx/data/soul_field.test"))return;
    new msg=get_user_msgid("CSOSoul");
    if(msg)register_message(msg,"Effect");
    msg=get_user_msgid("CSOWpnCur");
    if(msg)register_message(msg,"Current");
    msg=get_user_msgid("MPToCL");
    if(msg)register_message(msg,"Round");
    RegisterHookChain(RG_CBasePlayer_Spawn,"Spawned",true);
    RegisterHookChain(RG_CBasePlayer_TakeDamage,"Reserve",false);
    set_task(0.2,"Measure",0,"",0,"b");
    Report("level %s",level);
}
Report(const format[],any:...)
{
    new line[240];
    vformat(line,charsmax(line),format,2);
    log_to_file("soul_field.log","%.4f %s",get_gametime(),line);
}
public client_putinserver(id)
{
    if(id!=1)return;
    new ip[40];get_user_ip(id,ip,charsmax(ip),1);
    // RoomHost allocates a distinct 127.0.x.y relay for each member.
    authorized=equal(ip,"127.0.",6) && get_cvar_num("sv_lan")==1 && !is_user_bot(id) && !is_user_hltv(id);
    Report("actor authorized=%d",authorized);
}
public client_disconnected(id,bool:drop,message[],maxlen)
{
    if(id==1)authorized=false;
}
// Level-up can replace the test reserve with the ordinary level cap in
// the middle of a frame. Refresh only the local actor, never the attacker.
public Reserve(id,inflictor,attacker,Float:damage,bits)
{
    if(authorized && id==1 && get_playersnum(1)==1 && is_user_alive(1) &&
        Float:get_entvar(1,var_health)<100000.0)
        set_entvar(1,var_health,200000.0);
    return HC_CONTINUE;
}
public Spawned(id)
{
    if(IsReapiHookOriginalWasCalled(RG_CBasePlayer_Spawn) && id==1)Report("spawn stage=%d",stage);
    return HC_CONTINUE;
}
public Current(msg,dest,id)
{
    if(id==1 && get_msg_args()==10 && get_msg_arg_int(2)+256*get_msg_arg_int(3)==692)
        Report("stage=%d clip=%d energy=%d",stage,get_msg_arg_int(5),get_msg_arg_int(9));
    return PLUGIN_CONTINUE;
}
public Round(msg,dest,id)
{
    if(get_msg_args()==5 && get_msg_arg_int(1)==27 && get_msg_arg_int(2)==3 &&
       stage!=get_msg_arg_int(3)){
        stage=get_msg_arg_int(3);
        Report("stage %d total=%d",stage,get_msg_arg_int(4));
    }
    return PLUGIN_CONTINUE;
}
public Effect(msg,dest,id)
{
    if(get_msg_args()==10 && get_msg_arg_int(1)==1)
        Report("event %d jade=%d flag=%d %.2f %.2f %.2f to %.2f %.2f %.2f",
            get_msg_arg_int(2),get_msg_arg_int(3),get_msg_arg_int(4),
            get_msg_arg_int(5)*0.25,get_msg_arg_int(6)*0.25,get_msg_arg_int(7)*0.25,
            get_msg_arg_int(8)*0.25,get_msg_arg_int(9)*0.25,get_msg_arg_int(10)*0.25);
    return PLUGIN_CONTINUE;
}

public Measure()
{
    if(!authorized || get_playersnum(1)!=1 || !is_user_alive(1))return;
    if(Float:get_entvar(1,var_health)<100000.0)
    {
        set_entvar(1,var_health,200000.0);
        Report("test actor health reserve");
    }
    new cls[72],Float:eye[3],Float:view[3],Float:pos[3],Float:lo[3],Float:hi[3],Float:dir[3],Float:a[3];
    for(new i=0;(i=engfunc(EngFunc_FindEntityByString,i,"classname","monster_entity"))>0;)
    {
        if(pev_valid(i)!=2 || get_entvar(i,var_deadflag)!=DEAD_NO || Float:get_entvar(i,var_health)<=0.0 ||
            get_entvar(i,var_solid)==SOLID_NOT)continue;
        get_entvar(i,var_model,cls,charsmax(cls));
        if(containi(cls,"boss")<0)continue;
        if(!hooked)
        {
            RegisterHamFromEntity(Ham_TakeDamage,i,"Before",false);
            RegisterHamFromEntity(Ham_TakeDamage,i,"After",true);
            hooked=true;
        }
        get_entvar(1,var_origin,eye);get_entvar(1,var_view_ofs,view);
        get_entvar(i,var_origin,pos);get_entvar(i,var_mins,lo);get_entvar(i,var_maxs,hi);
        for(new j=0;j<3;j++)dir[j]=pos[j]+(lo[j]+hi[j])*0.5-eye[j]-view[j];
        vector_to_angle(dir,a);
        if(a[1]>180.0)a[1]-=360.0;
        if(a[0]>180.0)a[0]-=360.0;
        Report("boss %d %s hp=%.1f armor=%.1f dist=%.0f view=%.0f %.0f",i,cls,
            Float:get_entvar(i,var_health),Float:get_entvar(i,var_armorvalue),vector_length(dir),a[1],-a[0]);
    }
}
public Before(id,source,attacker,Float:amount,bits)
{
    watched=0;
    if(attacker!=1 || !authorized || source<=MaxClients || pev_valid(source)!=2)return HAM_IGNORED;
    new name[40];get_entvar(source,var_classname,name,charsmax(name));
    if(!equal(name,"weapon_soulreaperex"))return HAM_IGNORED;
    watched=id;baseline=get_entvar(id,var_health);plate=get_entvar(id,var_armorvalue);
    return HAM_IGNORED;
}
public After(id,source,attacker,Float:amount,bits)
{
    if(watched!=id || pev_valid(id)!=2)return HAM_IGNORED;
    new name[72];get_entvar(id,var_model,name,charsmax(name));
    if(containi(name,"boss")>=0)
        Report("hit %d %s base=%.1f hp=%.1f->%.1f armor=%.1f->%.1f",id,name,amount,baseline,
            Float:get_entvar(id,var_health),plate,Float:get_entvar(id,var_armorvalue));
    watched=0;
    return HAM_IGNORED;
}
