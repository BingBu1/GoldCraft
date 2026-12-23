// SPDX-License-Identifier: GPL-3.0-or-later
// Legacy survival at normal round time. The default build observes one local
// graphical client. CLOCK_TEST_ACTOR builds a separate headless-only fixture.
// The only gameplay write is the single test actor's optional HP reserve.
#include <amxmodx>
#include <fakemeta>
#include <reapi>

new actor, serial, userid, stage, total, live, bonus, hits, reused, attackers;
new seen[2049], counted[2049], attacked[2049], previousSequence[2049], previousSerial[2049];
new Float:nextSample, Float:health, Float:armor, Float:beginTime;
new bool:reserve, bool:watch, bool:allowTwenty, bool:allowFifty, bool:trackBonus;
new watchedTotal, thawedStage;
#if defined CLOCK_TEST_ACTOR
new Float:nextMove, Float:joinDeadline;
new bool:assigned;
#endif

public plugin_init()
{
    register_plugin("Survival full-clock field checks","3","GoldCraft contributors");
    new ip[32],map[32];get_cvar_string("ip",ip,charsmax(ip));get_mapname(map,charsmax(map));
    if(!is_dedicated_server() || !equal(ip,"127.0.0.1"))return;
    allowTwenty=equal(map,"zs_lostcity") || equal(map,"zs_2gate");
    trackBonus=bool:equal(map,"zs_trap");
    allowFifty=equal(map,"zs_lostcity") || trackBonus;
    if(!allowTwenty && !allowFifty)return;
#if defined CLOCK_TEST_ACTOR
    register_srvcmd("gc_trap_bot","JoinActor");
#endif
    register_srvcmd("gc_trap_watch","Watch");
    register_srvcmd("gc_trap_status","Report");
    register_srvcmd("gc_trap_end","Stop");
    RegisterHookChain(RG_CBasePlayer_TakeDamage,"BeforeDamage",false);
    RegisterHookChain(RG_CBasePlayer_TakeDamage,"AfterDamage",true);
    register_forward(FM_StartFrame,"Frame",false);
    new msg=get_user_msgid("MPToCL");
    if(msg)register_message(msg,"Message");
    msg=get_user_msgid("TextMsg");
    if(msg)register_message(msg,"Text");
}
Emit(const format[],any:...)
{
    new line[320];vformat(line,charsmax(line),format,2);
    log_to_file("gc_trap_clock.log","%.3f %s",get_gametime(),line);
}
#if defined CLOCK_TEST_ACTOR
bool:AssignedBot()
{
    return actor==1 && userid>0 && is_user_connected(actor) && is_user_bot(actor) &&
        get_user_userid(actor)==userid && pev_valid(actor)==2 && pev_serial(actor)==serial;
}
public JoinActor()
{
    if(assigned || watch || get_playersnum(1)!=0 || get_member_game(m_bGameStarted) ||
        get_cvar_num("sypb_quota") || get_cvar_num("csol_game_mode")!=2)return PLUGIN_HANDLED;
    assigned=true;
    new slot=engfunc(EngFunc_CreateFakeClient,"GC_Clock_Player");
    if(slot!=1 || !is_user_connected(slot) || !is_user_bot(slot))return PLUGIN_HANDLED;
    actor=slot;userid=get_user_userid(actor);
    if(pev_valid(actor)==2)engfunc(EngFunc_FreeEntPrivateData,actor);
    serial=pev_serial(actor);
    set_pev(actor,pev_flags,pev(actor,pev_flags)|FL_FAKECLIENT|FL_CLIENT);
    dllfunc(DLLFunc_ClientPutInServer,actor);
    if(!AssignedBot())return PLUGIN_HANDLED;
    joinDeadline=get_gametime()+90.0;
    set_entvar(actor,var_flags,get_entvar(actor,var_flags)|FL_FAKECLIENT|FL_CLIENT);
    set_member(actor,m_iMenu,Menu_ChooseTeam);
    set_member(actor,m_iJoiningState,PICKINGTEAM);
    engclient_cmd(actor,"jointeam","2");
    engclient_cmd(actor,"specmode","3");
    engclient_cmd(actor,"joinclass","1");
    if(AssignedBot())Emit("local test bot joined slot=%d serial=%d",actor,serial);
    return Report();
}
#endif
bool:Owned()
{
#if defined CLOCK_TEST_ACTOR
    return watch && AssignedBot() && get_playersnum(1)==1 &&
        get_cvar_num("csol_game_mode")==2 && !get_cvar_num("sypb_quota");
#else
    return watch && actor==1 && get_playersnum(1)==1 && is_user_connected(actor) &&
        !is_user_bot(actor) && get_user_userid(actor)==userid && pev_valid(actor)==2 &&
        pev_serial(actor)==serial && get_cvar_num("csol_game_mode")==2 && !get_cvar_num("sypb_quota");
#endif
}
public Watch()
{
#if defined CLOCK_TEST_ACTOR
    if(watch || !AssignedBot() || get_playersnum(1)!=1 ||
        !is_user_alive(actor) || stage!=1 || !get_member_game(m_bFreezePeriod) ||
        !((total==20 && allowTwenty) || (total==50 && allowFifty)))return PLUGIN_HANDLED;
    watch=true;
#else
    if(watch || get_playersnum(1)!=1 || !is_user_connected(1) || is_user_bot(1) ||
        !is_user_alive(1) || is_user_hltv(1) || stage!=1 ||
        !((total==20 && allowTwenty) || (total==50 && allowFifty)))return PLUGIN_HANDLED;
    new ip[32];get_user_ip(1,ip,charsmax(ip),1);
    if(!equal(ip,"127.0.0.1"))return PLUGIN_HANDLED;
    actor=1;serial=pev_serial(1);userid=get_user_userid(1);watch=true;
#endif
    if(!Owned()){watch=false;return PLUGIN_HANDLED;}
    reserve=read_argv_int(1)==1;
    beginTime=get_gametime();watchedTotal=total;thawedStage=0;
    Emit("watch stage=1 total=%d reserve=%d",total,reserve);
    return Report();
}
public Report()
{
    server_print("GC_TRAP %d %d %d %d %d %d %d %d %d %d %d %d %d %d",floatround(get_gametime()),
        Owned(),stage,total,get_member_game(m_bFreezePeriod),get_member_game(m_bRoundTerminating),
        get_member_game(m_iRoundTimeSecs),live,bonus,hits,reused,attackers,
        Owned() && is_user_alive(actor) ? get_user_health(actor) : 0,
        Owned() && is_user_alive(actor) ? get_user_armor(actor) : 0);
    return PLUGIN_HANDLED;
}
public Stop()
{
#if defined CLOCK_TEST_ACTOR
    if(AssignedBot()){
        new id=actor;
        actor=0;watch=false;
        Emit("local test bot ended slot=%d serial=%d",id,serial);
        rh_drop_client(id,"Completed local clock test");
    }
#endif
    watch=false;actor=0;return PLUGIN_HANDLED;
}
public client_disconnected(id)
{
#if defined CLOCK_TEST_ACTOR
    if(id==actor){actor=0;watch=false;}
#else
    if(id==actor)Stop();
#endif
}
#if defined CLOCK_TEST_ACTOR
public plugin_end(){Stop();}
#endif
public Message(msg,dest,to)
{
    if(get_msg_args()<2 || get_msg_argtype(1)!=ARG_BYTE || get_msg_argtype(2)!=ARG_BYTE)
        return PLUGIN_CONTINUE;
    new mode=get_msg_arg_int(1),code=get_msg_arg_int(2);
    if(mode==27 && code==3 && get_msg_args()==5){
        new current=get_msg_arg_int(3);
        total=get_msg_arg_int(4);
        if(stage!=current){
            stage=current;
            live=bonus=hits=reused=attackers=0;
            if(watch)Emit("start stage=%d total=%d",stage,total);
        }
    }
    if(watch && mode==25 && get_msg_args()==2 && (code==8 || code==9))
        Emit("outcome stage=%d success=%d bonus=%d hits=%d reused=%d attackers=%d",stage,code==8,bonus,hits,reused,attackers);
    return PLUGIN_CONTINUE;
}
public Text(msg,dest,to)
{
    if(watch && get_msg_args()>=2 && get_msg_argtype(2)==ARG_STRING){
        new text[80];get_msg_arg_string(2,text,charsmax(text));
        if(contain(text,"成功通关")!=-1)Emit("clear stage=%d",stage);
    }
    return PLUGIN_CONTINUE;
}
public BeforeDamage(id,inflictor,attacker,Float:damage,bits)
{
    if(id==actor && Owned()){
        health=get_entvar(id,var_health);
        armor=get_entvar(id,var_armorvalue);
    }
    return HC_CONTINUE;
}
public AfterDamage(id,inflictor,attacker,Float:damage,bits)
{
    if(id!=actor || !Owned() || !IsReapiHookOriginalWasCalled(RG_CBasePlayer_TakeDamage) ||
        attacker<=MaxClients || attacker>2048 || attacker!=inflictor || !(bits & DMG_BULLET) ||
        damage<=0.0 || pev_valid(attacker)!=2)return HC_CONTINUE;
    new cls[32];get_entvar(attacker,var_classname,cls,charsmax(cls));
    if(!equal(cls,"monster_entity"))return HC_CONTINUE;
    new Float:hp=get_entvar(id,var_health),Float:ap=get_entvar(id,var_armorvalue);
    if(health<=hp && armor<=ap)return HC_CONTINUE;
    if(++hits==1)Emit("first damage stage=%d entity=%d hp=%.1f>%.1f ap=%.1f>%.1f",stage,attacker,health,hp,armor,ap);
    if(stage>1 && seen[attacker]==stage-1){
        ++reused;
        if(attacked[attacker]!=stage){
            attacked[attacker]=stage;++attackers;
            new name[96];get_entvar(attacker,var_model,name,charsmax(name));
            Emit("reuse stage=%d entity=%d previous=%d model=%s sequence=%d hp=%.1f>%.1f ap=%.1f>%.1f serial=%d>%d",
                stage,attacker,previousSequence[attacker],name,get_entvar(attacker,var_sequence),health,hp,armor,ap,
                previousSerial[attacker],pev_serial(attacker));
        }
    }
    return HC_CONTINUE;
}
public Frame()
{
#if defined CLOCK_TEST_ACTOR
    if(!actor)return FMRES_IGNORED;
    new Float:clock=get_gametime();
    if(clock>=nextMove){
        if(!AssignedBot() || get_playersnum(1)!=1 || (!watch && clock>joinDeadline)){
            Stop();return FMRES_IGNORED;
        }
        nextMove=clock+0.01;
        new Float:angles[3];get_entvar(actor,var_v_angle,angles);
        engfunc(EngFunc_RunPlayerMove,actor,angles,0.0,0.0,0.0,0,0,10);
    }
#endif
    if(!watch)return FMRES_IGNORED;
    new Float:now=get_gametime();
    if(!Owned() || total!=watchedTotal || now-beginTime>24000.0){Stop();return FMRES_IGNORED;}
    if(!stage || !is_user_alive(actor))return FMRES_IGNORED;
    if(reserve && Float:get_entvar(actor,var_health)<5000.0)set_entvar(actor,var_health,10000.0);
    if(now<nextSample || get_member_game(m_bFreezePeriod) || get_member_game(m_bRoundTerminating))return FMRES_IGNORED;
    if(thawedStage!=stage){
        thawedStage=stage;
        Emit("active stage=%d seconds=%d",stage,get_member_game(m_iRoundTimeSecs));
    }
    nextSample=now+0.4;live=0;
    new i,model[96];
    while((i=rg_find_ent_by_class(i,"monster_entity"))){
        if(i>2048 || pev_valid(i)!=2 || get_entvar(i,var_solid)==SOLID_NOT ||
            Float:get_entvar(i,var_health)<=0.0 || get_entvar(i,var_deadflag)!=DEAD_NO)continue;
        ++live;
        if(!trackBonus)continue;
        if(counted[i]==stage && seen[i]!=stage)continue;
        if(seen[i]!=stage){
            counted[i]=stage;
            get_entvar(i,var_model,model,charsmax(model));
            if(containi(model,"bonus_mon02")<0)continue;
            // Track the edict separately from the monster life it hosts.
            previousSerial[i]=pev_serial(i);
            ++bonus;seen[i]=stage;
            if(bonus==1)Emit("bonus stage=%d first=%d model=%s",stage,i,model);
        }
        previousSequence[i]=get_entvar(i,var_sequence);
    }
    return FMRES_IGNORED;
}
