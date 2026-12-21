// SPDX-License-Identifier: GPL-3.0-or-later
// Local single-run test on an empty classic zs_trap server with SyPB off.
// trap_probe_start supplies a fake client. For a graphical check, arm
// trap_probe_watch before connecting the one loopback client, then issue
// trap_probe_join. Query trap_probe_status and finish with trap_probe_stop.
#include <amxmodx>
#include <fakemeta>
#include <reapi>

new bool:watching, bool:used;
new bot,userid,serial,roundId,total,live,bonus,hits,hits11,shared,damageTicks;
new bool:enabled, bool:seen[2049], bool:observed[2049];
new Float:nextMove,Float:nextCount,Float:preHealth,Float:preArmor,Float:started;
new source,seq,Float:amount;
new oldModel[64],newModel[64];

public plugin_init()
{
    register_plugin("Trap bonus lease test","1.0","GoldCraft contributors");
#if defined TRAP_POSE_DISPLAY
    register_srvcmd("trap_probe_pose","Pose");
#endif
    register_srvcmd("trap_probe_start","Begin");
    register_srvcmd("trap_probe_watch","Watch");
    register_srvcmd("trap_probe_join","Join");
    register_srvcmd("trap_probe_status","Show");
    register_srvcmd("trap_probe_stop","End");
    RegisterHookChain(RG_CBasePlayer_TakeDamage,"Before",false);
    RegisterHookChain(RG_CBasePlayer_TakeDamage,"After",true);
    register_forward(FM_StartFrame,"Frame",false);
    new msg=get_user_msgid("MPToCL");
    if (msg) register_message(msg,"Message");
}
bool:Owned()
{
    return bot>0 && is_user_connected(bot) && (is_user_bot(bot)!=0)!=watching && get_user_userid(bot)==userid &&
        pev_valid(bot)==2 && pev_serial(bot)==serial;
}
bool:Ready()
{
    new map[32];get_mapname(map,charsmax(map));
    if (used || !equal(map,"zs_trap") || get_cvar_num("csol_game_mode")!=2 ||
        get_cvar_num("sypb_quota") || get_member_game(m_bGameStarted)) return false;
    for(new id=1;id<=MaxClients;id++) if(is_user_connected(id))return false;
    used=true;
    return true;
}
public Watch()
{
    if(Ready())watching=true;
    return PLUGIN_HANDLED;
}
public Join()
{
    if(!watching || !is_user_connected(1) || is_user_bot(1) || pev_valid(1)!=2)return PLUGIN_HANDLED;
    new addr[32];get_user_ip(1,addr,charsmax(addr),1);
    if(!equal(addr,"127.0.0.1"))return PLUGIN_HANDLED;
    if(!enabled)
    {
        bot=1;userid=get_user_userid(bot);serial=pev_serial(bot);
        started=get_gametime();enabled=true;
    }
    if(Owned() && !is_user_alive(bot))engclient_cmd(bot,"csol_character_select","1");
    return Show();
}
public Begin()
{
    if(!Ready())return PLUGIN_HANDLED;
    bot=engfunc(EngFunc_CreateFakeClient,"TrapProbe");
    if (bot<1 || !is_user_connected(bot) || !is_user_bot(bot))return PLUGIN_HANDLED;
    userid=get_user_userid(bot);
    if(pev_valid(bot)==2)engfunc(EngFunc_FreeEntPrivateData,bot);
    serial=pev_serial(bot);
    set_pev(bot,pev_flags,pev(bot,pev_flags)|FL_FAKECLIENT|FL_CLIENT);
    dllfunc(DLLFunc_ClientPutInServer,bot);
    if(!Owned())return PLUGIN_HANDLED;
    enabled=true;started=get_gametime();
    set_entvar(bot,var_flags,get_entvar(bot,var_flags)|FL_FAKECLIENT|FL_CLIENT);
    set_member(bot,m_iMenu,Menu_ChooseTeam);set_member(bot,m_iJoiningState,PICKINGTEAM);
    engclient_cmd(bot,"jointeam","2");engclient_cmd(bot,"specmode","3");engclient_cmd(bot,"joinclass","1");
    return Show();
}
public End()
{
#if defined TRAP_POSE_DISPLAY
    RemoveDisplay();
#endif
    enabled=false;
    if(!watching && Owned())rh_drop_client(bot,"Completed trap probe");
    bot=0;watching=false;return PLUGIN_HANDLED;
}
public Show()
{
    server_print("TRAP enabled=%d owned=%d alive=%d round=%d total=%d freeze=%d live=%d bonus=%d hits11=%d hits=%d shared=%d damage=%d ent=%d seq=%d amount=%.1f old=%s new=%s t=%.1f",
       enabled,Owned(),bot>0 && is_user_alive(bot),roundId,total,get_member_game(m_bFreezePeriod),
       live,bonus,hits11,hits,shared,damageTicks,source,seq,amount,oldModel,newModel,get_gametime());
    return PLUGIN_HANDLED;
}
public Message(msg,destination,recipient)
{
    if((enabled || watching) && get_msg_args()==5 && get_msg_argtype(1)==ARG_BYTE && get_msg_argtype(2)==ARG_BYTE &&
       get_msg_arg_int(1)==27 && get_msg_arg_int(2)==3 && get_member_game(m_bGameStarted))
    {
        roundId=get_msg_arg_int(3);total=get_msg_arg_int(4);
    }
    return PLUGIN_CONTINUE;
}
public Before(id,inflictor,attacker,Float:damage,bits)
{
    if(!enabled || id!=bot || !Owned())return HC_CONTINUE;
    preHealth=get_entvar(id,var_health);preArmor=get_entvar(id,var_armorvalue);
    return HC_CONTINUE;
}
public After(id,inflictor,attacker,Float:damage,bits)
{
    if(!enabled || id!=bot || !Owned() || attacker<=MaxClients || attacker>2048 ||
       attacker!=inflictor || !(bits & DMG_BULLET) || damage<=0.0 || pev_valid(attacker)!=2)return HC_CONTINUE;
    new name[32];get_entvar(attacker,var_classname,name,charsmax(name));
    if(!equal(name,"monster_entity"))return HC_CONTINUE;
    if(roundId==11)hits11++;
    if(roundId==12)
    {
        hits++;
        if(seen[attacker])
        {
            if(!observed[attacker]){observed[attacker]=true;shared++;}
            if(preHealth>Float:get_entvar(id,var_health) || preArmor>Float:get_entvar(id,var_armorvalue))
            {
                damageTicks++;seq=get_entvar(attacker,var_sequence);source=attacker;amount=damage;
                get_entvar(attacker,var_model,newModel,charsmax(newModel));
            }
        }
    }
    return HC_CONTINUE;
}
public Frame()
{
    if(!enabled)return FMRES_IGNORED;
    new Float:now=get_gametime();
    if(!Owned() || (total && total!=50) || now-started>600.0){End();return FMRES_IGNORED;}
    if(now<nextMove)return FMRES_IGNORED;
    nextMove=now+0.01;
    for(new id=1;id<=MaxClients;id++) if(id!=bot && is_user_connected(id)){End();return FMRES_IGNORED;}
    new Float:angles[3];get_entvar(bot,var_v_angle,angles);
    engfunc(EngFunc_RunPlayerMove,bot,angles,0.0,0.0,0.0,0,0,10);
    if(!is_user_alive(bot) || get_member_game(m_bFreezePeriod) || !roundId || total!=50)return FMRES_IGNORED;
    if(Float:get_entvar(bot,var_health)<500.0)set_entvar(bot,var_health,1000.0);
    if(now<nextCount)return FMRES_IGNORED;
    nextCount=now+0.1;
    new ent;live=0;
    while((ent=rg_find_ent_by_class(ent,"monster_entity")))
    {
        if(pev_valid(ent)!=2 || get_entvar(ent,var_solid)==SOLID_NOT || Float:get_entvar(ent,var_health)<=0.0)continue;
        live++;
        if(roundId==11 && ent<=2048 && !seen[ent])
        {
            new model[64];get_entvar(ent,var_model,model,charsmax(model));
            if(containi(model,"bonus_mon02")>=0){seen[ent]=true;bonus++;copy(oldModel,charsmax(oldModel),model);}
        }
    }
    // Accelerate the survival deadline only. Keep the 20 s freeze, native
    // transitions, wave definitions and AI, including every melee decision.
    if(roundId<=10)set_member_game(m_iRoundTimeSecs,3);
    if(roundId==11)set_member_game(m_iRoundTimeSecs,55);
    return FMRES_IGNORED;
}

// Optional rendering test only. Compile with TRAP_POSE_DISPLAY=1 for a
// separate run. This prop never replaces a monster or participates in hits.
#if defined TRAP_POSE_DISPLAY
new const OrdinaryModel[]="models/player/zombi_host/zombi_host.mdl";
new const FastModel[]="models/player/speed_zombi_host/speed_zombi_host.mdl";
new displayEnt,displaySerial;
public plugin_precache()
{
    new map[32];get_mapname(map,charsmax(map));
    if(!equal(map,"zs_trap"))return;
    precache_model(OrdinaryModel);
    precache_model(FastModel);
}
bool:HasDisplay()
{
    return displayEnt>MaxClients && pev_valid(displayEnt)==2 && pev_serial(displayEnt)==displaySerial;
}
RemoveDisplay()
{
    if(HasDisplay())engfunc(EngFunc_RemoveEntity,displayEnt);
    displayEnt=0;
}
public Pose()
{
    if(!enabled || !watching || !Owned() || !is_user_alive(bot) || total!=50)return PLUGIN_HANDLED;
    new token[12];read_argv(1,token,charsmax(token));
    new index=str_to_num(token);
    if(!index){RemoveDisplay();return PLUGIN_HANDLED;}
    if(index<135 || index>150)return PLUGIN_HANDLED;
    if(!HasDisplay())
    {
        displayEnt=engfunc(EngFunc_CreateNamedEntity,engfunc(EngFunc_AllocString,"info_target"));
        if(displayEnt<=MaxClients || pev_valid(displayEnt)!=2)return PLUGIN_HANDLED;
        displaySerial=pev_serial(displayEnt);
        set_pev(displayEnt,pev_movetype,MOVETYPE_NONE);
        set_pev(displayEnt,pev_solid,SOLID_NOT);
    }
    new Float:pos[3],Float:angles[3];
    pev(bot,pev_origin,pos);pev(bot,pev_v_angle,angles);
    pos[0]+=108.0*floatcos(angles[1],degrees);
    pos[1]+=108.0*floatsin(angles[1],degrees);
    angles[0]=0.0;angles[1]+=180.0;angles[2]=0.0;
    if(index>=138)engfunc(EngFunc_SetModel,displayEnt,FastModel);
    else engfunc(EngFunc_SetModel,displayEnt,OrdinaryModel);
    set_pev(displayEnt,pev_angles,angles);
    set_pev(displayEnt,pev_sequence,index);
    set_pev(displayEnt,pev_frame,0.0);
    set_pev(displayEnt,pev_animtime,get_gametime());
    set_pev(displayEnt,pev_framerate,1.0);
    engfunc(EngFunc_SetOrigin,displayEnt,pos);
    server_print("POSE ent=%d serial=%d model=%d seq=%d money=%d",displayEnt,displaySerial,
        pev(displayEnt,pev_modelindex),pev(displayEnt,pev_sequence),get_member(bot,m_iAccount));
    return PLUGIN_HANDLED;
}
#endif
