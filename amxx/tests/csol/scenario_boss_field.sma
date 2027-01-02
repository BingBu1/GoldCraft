// SPDX-License-Identifier: GPL-3.0-or-later
// Temporary, loopback-only map acceptance fixture. Never grants server privileges.
// A single owned fake CT or the sole local test client may be observed.
// Actor placement, increased actor HP and controlled FireBullets3 shots are
// explicit test actions. No rule clock, goal, monster, wave or outcome writes.
#include <amxmodx>
#include <reapi>
#include <fakemeta>
#include <hamsandwich>
#include <csol_scenario_admin>

new actor, userid, serial, stage, total, births, kills, seen, lastHp, hitCount, received;
new hpInit, hpUpdate, voteCount, totalWaves, lastSequence, lastEntity, observedKind, stateStamp;
new Float:nextMove, Float:nextSample, Float:nextShot, Float:appeared, Float:delayFire;
new bool:botActor, bool:survival, bool:armed, bool:pendingHealth, bool:closing, bool:hooked;
new shots, shotPower, lastKind, stopAtHp, lastHint;
new const models[][] = {
    "", "models/monster/zbs_bossS_jun00.mdl", "models/monster/zbs_bossS_jun01.mdl",
    "models/monster/zbs_bossL_big00.mdl", "models/monster/zbs_bossL_big01.mdl",
    "models/monster/zbs_bossL_big02.mdl", "models/monster/bearboss.mdl",
    "models/monster/lightzombieboss.mdl", "models/monster/zbs_bossL_big06.mdl",
    "models/monster/zbs_bossL_big03.mdl", "models/monster/zbs_bossL_big05.mdl",
    "models/monster/trapgate/bonus_mon02.mdl"
};
public plugin_init()
{
    register_plugin("Scenario map field checks", "19", "GoldCraft contributors");
    new ip[32], level[32];
    get_cvar_string("ip", ip, charsmax(ip)); get_mapname(level, charsmax(level));
    if (!is_dedicated_server() || !equal(ip,"127.0.0.1") ||
        (!equal(level,"zs_chaos") && !equal(level,"zs_nightmare") &&
         !equal(level,"zs_nightmare_event") && !equal(level,"zs_nightmare_lightzombie") &&
         !equal(level,"zs_lostcity") && !equal(level,"zs_2gate") && !equal(level,"zs_trap") &&
         !equal(level,"zs_trace") && !equal(level,"zs_decoy") && !equal(level,"zs_trapgate") &&
         !equal(level,"zs_lastclue") && !equal(level,"zs_deadend") && !equal(level,"zs_angra"))) return;
    register_srvcmd("gc_field_begin","Begin");
    register_srvcmd("gc_field_status","Status");
    register_srvcmd("gc_evt_watch","EventCensus");
    if(equal(level,"zs_2gate"))register_srvcmd("gc_evt_probe","EventShot");
    if(equal(level,"zs_trapgate"))register_srvcmd("gc_evt_tracker","TrackerSample");
    register_srvcmd("gc_field_peer","Peer");
    register_srvcmd("gc_field_motion","Motion");
    register_srvcmd("gc_field_base","BaseControl");
    register_srvcmd("gc_field_stock","Stock");
    register_srvcmd("gc_field_brush","Brush");
    register_srvcmd("gc_field_ray","Ray");
    register_srvcmd("gc_field_cover","Cover");
    register_srvcmd("gc_field_near","Near");
    register_srvcmd("gc_field_observe","Observe");
    RegisterHookChain(RG_CBasePlayer_PostThink,"PostMove",true);
    register_srvcmd("gc_field_place","Place");
    register_srvcmd("gc_field_fire","Fire");
    register_srvcmd("gc_field_end","End");
    register_srvcmd("gc_field_drop","Drop");
    RegisterHookChain(RG_CBasePlayer_Spawn,"Spawned",true);
    register_forward(FM_StartFrame,"Frame",false);
    if(equal(level,"zs_angra"))
    {
        register_forward(FM_SetModel,"AngraModel",true);
        register_srvcmd("gc_field_switch","AngraSwitch");
    }
    if(equal(level,"zs_nightmare_lightzombie"))
    {
        register_forward(FM_SetModel,"BombModel",true);
        register_forward(FM_Touch,"ContactPre",false);
        register_forward(FM_Touch,"ContactPost",true);
    }
    RegisterHam(Ham_TakeDamage,"player","PlayerDamage",true);
    new msg=get_user_msgid("MPToCL");if(msg)register_message(msg,"Message");
    msg=get_user_msgid("CSOMapVote");if(msg)register_message(msg,"Ballot");
    msg=get_user_msgid("CsoEnergy");if(msg)register_message(msg,"Energy");
    msg=get_user_msgid("CsoKick");if(msg)register_message(msg,"Kick");
    msg=get_user_msgid("TextMsg");if(msg)register_message(msg,"Text");
}
Emit(const format[],any:...)
{
    new line[384];vformat(line,charsmax(line),format,2);
    log_to_file("gc_boss_field.log","%0.3f %s",get_gametime(),line);
}
bool:Owned()
{
    return actor>0 && actor<=MaxClients && userid>0 && is_user_connected(actor) &&
        get_user_userid(actor)==userid && pev_valid(actor)==2 && pev_serial(actor)==serial;
}
bool:Single()
{
    if(get_cvar_num("csol_game_mode")!=2)return false;
    for(new i=1;i<=MaxClients;i++)if(i!=actor && is_user_connected(i))return false;
    return true;
}
// A second player can join only a no-assistance trial with one loopback
// human client. Never grant this player health, equipment, or controlled fire.
new peer, peerUser, peerSerial, peerBirths;
bool:PeerOwned()
{
    return peer>1 && peer<=MaxClients && peerUser>0 && is_user_connected(peer) &&
        get_user_userid(peer)==peerUser && is_user_bot(peer) &&
        pev_valid(peer)==2 && pev_serial(peer)==peerSerial;
}
RemovePeer()
{
    if(PeerOwned())rh_drop_client(peer,"Local group check finished");
    peer=peerUser=peerSerial=0;
}
JoinAsCT(id)
{
    set_entvar(id,var_flags,get_entvar(id,var_flags)|FL_FAKECLIENT|FL_CLIENT);
    set_member(id,m_iMenu,Menu_ChooseTeam);set_member(id,m_iJoiningState,PICKINGTEAM);
    engclient_cmd(id,"jointeam","2");
    engclient_cmd(id,"specmode","3");
    engclient_cmd(id,"joinclass","1");
}
public Peer()
{
    new mode[12];read_argv(1,mode,charsmax(mode));
    if(equal(mode,"drop")){
        RemovePeer();server_print("GC_PEER_DROPPED %d",get_playersnum(1));
        return PLUGIN_HANDLED;
    }
    if(closing || actor!=1 || !Owned() || survival || botActor || armed || get_cvar_num("sypb_quota") ||
        get_cvar_num("csol_game_mode")!=2)return PLUGIN_HANDLED;
    if(equal(mode,"join")){
        if(peer || peerBirths || !Single() || get_playersnum(1)!=1 || !is_user_alive(actor) ||
            get_member_game(m_bFreezePeriod) || get_member_game(m_bRoundTerminating))return PLUGIN_HANDLED;
        peer=engfunc(EngFunc_CreateFakeClient,"Local_Map_Peer");
        if(peer<=1 || peer>MaxClients || !is_user_connected(peer) || !is_user_bot(peer)){
            peer=0;return PLUGIN_HANDLED;
        }
        peerUser=get_user_userid(peer);
        if(pev_valid(peer)==2)engfunc(EngFunc_FreeEntPrivateData,peer);
        peerSerial=pev_serial(peer);
        set_pev(peer,pev_flags,pev(peer,pev_flags)|FL_FAKECLIENT|FL_CLIENT);
        dllfunc(DLLFunc_ClientPutInServer,peer);
        if(!PeerOwned())return PLUGIN_HANDLED;
        Emit("peer joined slot=%d serial=%d stage=%d",peer,peerSerial,stage);
        JoinAsCT(peer);
    }
    if(!PeerOwned() || !Owned() || get_playersnum(1)!=2)return PLUGIN_HANDLED;
    new pos[3],hp;
    if(is_user_alive(peer)){
        get_user_origin(peer,pos);
        hp=get_user_health(peer);
    }
    server_print("GC_PEER %d %d %d %d %d %d %d %d %d %d %d",peer,peerSerial,peerBirths,
        get_member(peer,m_iTeam),hp,pos[0],pos[1],pos[2],get_member(actor,m_iTeam),get_user_health(actor),stage);
    return PLUGIN_HANDLED;
}
public Begin()
{
    if(actor || closing || get_cvar_num("csol_game_mode")!=2 || get_cvar_num("sypb_quota"))return PLUGIN_HANDLED;
    new mode[12];read_argv(1,mode,charsmax(mode));
    survival=read_argv_int(2)==1;
    botActor=equal(mode,"bot")!=0;
    if(botActor)
    {
        if(!Single())return PLUGIN_HANDLED;
        actor=engfunc(EngFunc_CreateFakeClient,"GC_Map_Field");
        if(actor<1 || actor>MaxClients || !is_user_connected(actor) || !is_user_bot(actor))
        {actor=0;server_print("GC_ALLOCATION_FAILED");return PLUGIN_HANDLED;}
        userid=get_user_userid(actor);
        if(pev_valid(actor)==2)engfunc(EngFunc_FreeEntPrivateData,actor);
        serial=pev_serial(actor);
        set_pev(actor,pev_flags,pev(actor,pev_flags)|FL_FAKECLIENT|FL_CLIENT);
        dllfunc(DLLFunc_ClientPutInServer,actor);
        if(!Owned()){server_print("GC_ACTOR_LOST");return PLUGIN_HANDLED;}
        JoinAsCT(actor);
    }
    else
    {
        if(!equal(mode,"local") || get_playersnum(1)!=1 || !is_user_connected(1) || is_user_bot(1) ||
            is_user_hltv(1) || !is_user_alive(1))return PLUGIN_HANDLED;
        new ip[32];get_user_ip(1,ip,charsmax(ip),1);if(!equal(ip,"127.0.0.1"))return PLUGIN_HANDLED;
        actor=1;userid=get_user_userid(1);serial=pev_serial(1);
    }
    pendingHealth=survival;
    Emit("begin slot=%d user=%d bot=%d survival=%d",actor,userid,botActor,survival);
    return Status();
}
public Spawned(id)
{
    if(!IsReapiHookOriginalWasCalled(RG_CBasePlayer_Spawn))return HC_CONTINUE;
    if(id==peer && PeerOwned()){
        set_entvar(id,var_flags,get_entvar(id,var_flags)|FL_FAKECLIENT|FL_CLIENT);
        Emit("peer spawn count=%d stage=%d",++peerBirths,stage);
        return HC_CONTINUE;
    }
    if(id!=actor || !Owned())return HC_CONTINUE;
    if(botActor)set_entvar(id,var_flags,get_entvar(id,var_flags)|FL_FAKECLIENT|FL_CLIENT);
    ++births;pendingHealth=survival;
    Emit("spawn count=%d round=%d",births,stage);return HC_CONTINUE;
}
public Message(msg,dest,recipient)
{
    if(get_msg_args()<2 || get_msg_argtype(1)!=ARG_BYTE || get_msg_argtype(2)!=ARG_BYTE)
        return PLUGIN_CONTINUE;
    if(get_msg_arg_int(1)==25 && get_msg_args()==2 && (get_msg_arg_int(2)==8 || get_msg_arg_int(2)==9))
        Emit("outcome stage=%d success=%d",stage,get_msg_arg_int(2)==8);
    if(get_msg_arg_int(1)!=27)return PLUGIN_CONTINUE;
    new t=get_msg_arg_int(2);
    if(t==7 && get_msg_args()==3 && get_msg_argtype(3)==ARG_SHORT)
    {
        lastHint=get_msg_arg_int(3);
        Emit("skill hint=%d stage=%d",lastHint,stage);
    }
    if(t==3 && get_msg_args()==5)
    {
        new s=get_msg_arg_int(3);total=get_msg_arg_int(4);
        if(stage!=s){stage=s;Emit("stage=%d total=%d",stage,total);++totalWaves;}
    }
    if(t==13 && get_msg_args()==5)
    {
        ++hpInit;Emit("hud start appearance=%d hp=%d entity=%d", get_msg_arg_int(3),get_msg_arg_int(4),get_msg_arg_int(5));
    }
    if(t==27 && get_msg_args()==5)++hpUpdate;
    return PLUGIN_CONTINUE;
}
public Text(msg,dest,recipient)
{
    if(get_msg_args()>=2 && get_msg_argtype(2)==ARG_STRING){
        new text[80];get_msg_arg_string(2,text,charsmax(text));
        if(contain(text,"成功通关")!=-1)Emit("all rounds clear stage=%d",stage);
        if(containi(text,"clear")!=-1 || containi(text,"win")!=-1)Emit("text=%s",text);
    }
    return PLUGIN_CONTINUE;
}
public Ballot(msg,dest,recipient)
{
    if(get_msg_args()>=18 && get_msg_arg_int(1)==1){
        voteCount=get_msg_arg_int(18);
        Emit("vote choices=%d",voteCount);
    }
    return PLUGIN_CONTINUE;
}
// The post-hook only observes actual entity creation, independent of the
// sample interval. Distinguish each airborne projectile from its visual sprite.
public AngraModel(id,const model[])
{
    if(!actor || id<=MaxClients || pev_valid(id)!=2 || !Owned() || !Single())return FMRES_IGNORED;
    if(!equal(model,"models/ef_quake.mdl") && !equal(model,"models/ef_poison03.mdl") &&
        !equal(model,"models/shell_svdex.mdl"))return FMRES_IGNORED;
    new cls[32];get_entvar(id,var_classname,cls,charsmax(cls));
    if(equal(cls,"sen_airstrike_rocket") || equal(cls,"poisonbreath") || equal(cls,"quakeeffect"))
        Emit("effect=%s entity=%d owner=%d stage=%d",cls,id,get_entvar(id,var_owner),stage);
    return FMRES_IGNORED;
}
// The bomb sets both HP fields before SET_MODEL. Watch that specific call so
// a short-lived projectile cannot disappear in between sampling intervals.
public BombModel(id,const model[])
{
    if(!actor || !equal(model,"models/monster/lightzombieboss_bomb.mdl") ||
        id<=MaxClients || pev_valid(id)!=2 || !Owned() || !Single())return FMRES_IGNORED;
    new cls[32],active,pending,maximum,mapId;
    get_entvar(id,var_classname,cls,charsmax(cls));
    if(equal(cls,"lightzb_bomb") && csol_scenario_difficulty_info(active,pending,maximum,mapId))
        Emit("bomb entity=%d stage=%d map=%d row=%d hp=%.0f max=%.0f owner=%d",id,stage,mapId,active,
            Float:get_entvar(id,var_health),Float:get_entvar(id,var_max_health),get_entvar(id,var_owner));
    return FMRES_IGNORED;
}
// Read the already published messages and the actual native player movement.
// The 22-byte CsoEnergy and 10-byte CsoKick owners both emit WRITE_BYTEs.
new Float:energy, Float:capacity, powerFlags, powerLife, powerRevision, kickFlags;
new Float:recordUntil, Float:nextMoveSample;
WireWord(i)
{
    return get_msg_arg_int(i) | (get_msg_arg_int(i+1)<<8) |
        (get_msg_arg_int(i+2)<<16) | (get_msg_arg_int(i+3)<<24);
}
public Energy(msg,dest,recipient)
{
    if(get_msg_args()!=22 || get_msg_arg_int(1)!=1 || (actor ? recipient!=actor : recipient!=1))
        return PLUGIN_CONTINUE;
    new Float:previous=energy;
    powerLife=WireWord(3);powerRevision=WireWord(11);powerFlags=get_msg_arg_int(2);
    energy=Float:WireWord(15);capacity=Float:WireWord(19);
    if(actor && (powerFlags>>3) && Owned())
        Emit("reward life=%d rev=%d tip=%d previous=%.3f energy=%.3f maximum=%.3f",powerLife,powerRevision,powerFlags>>3,previous,energy,capacity);
    return PLUGIN_CONTINUE;
}
public Kick(msg,dest,recipient)
{
    if(get_msg_args()!=10 || get_msg_arg_int(1)!=1 || (actor ? recipient!=actor : recipient!=1))
        return PLUGIN_CONTINUE;
    kickFlags=get_msg_arg_int(2);
    if(actor && Owned())Emit("kick flags=%d remaining=%.3f energy=%.3f",kickFlags,Float:WireWord(7),energy);
    return PLUGIN_CONTINUE;
}
// Explicit high-base control for testing the 400-unit sprint boundary. Only
// an equipped, locally owned stock weapon with GetMaxSpeed -> m_fMaxSpeed
// participates. Never touch movevars, stamina, user commands or actor velocity.
new speedItem, speedSerial;
new Float:originalBase;
RestoreBase()
{
    new item=speedItem;
    speedItem=0;
    if(item<=MaxClients || !Owned() || pev_valid(item)!=2 || pev_serial(item)!=speedSerial ||
        get_entvar(item,var_owner)!=actor || Float:get_member(item,m_Weapon_fMaxSpeed)!=300.0)return;
    set_member(item,m_Weapon_fMaxSpeed,originalBase);
    if(is_user_alive(actor) && get_member(actor,m_pActiveItem)==item)rg_reset_maxspeed(actor);
    Emit("base restored item=%d value=%.2f",item,originalBase);
}
// Temporarily add an ordinary SDK weapon to the test actor on zs_chaos.
// Do not replace a slot, remove the selected loadout or alter game settings.
public Stock()
{
    if(!Owned() || !Single() || botActor || !survival || !is_user_alive(actor) ||
        get_member_game(m_bRoundTerminating) || get_member_game(m_bFreezePeriod) || speedItem)
        return PLUGIN_HANDLED;
    new map[32];get_mapname(map,charsmax(map));
    if(!equal(map,"zs_chaos"))return PLUGIN_HANDLED;
    new n=read_argv_int(1);
    if(n!=1 && n!=2)return PLUGIN_HANDLED;
    new item=n==1 ? rg_give_item(actor,"weapon_usp",GT_APPEND) : rg_give_item(actor,"weapon_knife",GT_APPEND);
    new changed;
    if(item>MaxClients && Owned() && pev_valid(item)==2 && get_entvar(item,var_owner)==actor){
        if(get_member(actor,m_pActiveItem)!=item)rg_switch_weapon(actor,item);
        changed=Owned() && is_user_alive(actor) && get_member(actor,m_pActiveItem)==item;
    }
    Emit("stock type=%d ent=%d active=%d",n,item,changed);
    server_print("GC_STOCK %d %d %d",n,item,changed);
    return PLUGIN_HANDLED;
}
public BaseControl()
{
    if(!Owned() || !Single() || botActor || !is_user_alive(actor))return PLUGIN_HANDLED;
    if(read_argc()==2 && read_argv_int(1)==0)RestoreBase();
    new item=get_member(actor,m_pActiveItem),cls[48];
    if(item<=MaxClients || pev_valid(item)!=2 || get_entvar(item,var_owner)!=actor)return PLUGIN_HANDLED;
    get_entvar(item,var_classname,cls,charsmax(cls));
    new Float:base=Float:get_member(item,m_Weapon_fMaxSpeed);
    if(read_argc()==2 && read_argv_int(1)==300 && survival && !speedItem && base>0.0 && base<300.0 &&
        (equal(cls,"weapon_knife") || equal(cls,"weapon_usp") || equal(cls,"weapon_glock18"))){
        speedItem=item;speedSerial=pev_serial(item);originalBase=base;
        set_member(item,m_Weapon_fMaxSpeed,300.0);
        rg_reset_maxspeed(actor);
        Emit("base control item=%d previous=%.2f",item,originalBase);
    }
    if(Owned() && pev_valid(item)==2 && get_member(actor,m_pActiveItem)==item)
        server_print("GC_BASE %d %s %.2f %.2f %d",item,cls,Float:get_member(item,m_Weapon_fMaxSpeed),
            Float:get_entvar(actor,var_maxspeed),speedItem);
    return PLUGIN_HANDLED;
}
// Observe one living target for physical mouse/keyboard attack checks.
// Observe native gun hits and the subsequent damage result on the same
// monster. This path cannot change the trace, health, clip or hit group.
new bool:watchingShots;
public ObserveHit(id,attacker,Float:damage,Float:direction[3],trace,bits)
{
    if(attacker!=actor || !actor || !trace || !Owned() || !Single() ||
        recordUntil<=get_gametime() || !Monster(id) || get_tr2(trace,TR_pHit)!=id)return HAM_IGNORED;
    new item=get_member(actor,m_pActiveItem),cls[48];
    if(item<=MaxClients || pev_valid(item)!=2 || get_entvar(item,var_owner)!=actor)return HAM_IGNORED;
    get_entvar(item,var_classname,cls,charsmax(cls));
    Emit("weapon trace entity=%d group=%d bits=%d dmg=%.1f hp=%.1f weapon=%s clip=%d",
        id,get_tr2(trace,TR_iHitgroup),bits,damage,Float:get_entvar(id,var_health),cls,get_member(item,m_Weapon_iClip));
    return HAM_IGNORED;
}
public ObserveDamage(id,inflictor,attacker,Float:damage,bits)
{
    if(!actor || attacker!=actor || !Owned() || !Single() || recordUntil<=get_gametime() || pev_valid(id)!=2)
        return HAM_IGNORED;
    Emit("weapon result entity=%d source=%d hp=%.1f dead=%d",id,inflictor,
        Float:get_entvar(id,var_health),get_entvar(id,var_deadflag));
    return HAM_IGNORED;
}
public Near()
{
    if(!Owned() || !Single() || !is_user_alive(actor))return PLUGIN_HANDLED;
    new nearest,Float:dist=8192.0,Float:from[3],Float:p[3];
    get_entvar(actor,var_origin,from);
    for(new i=0;(i=engfunc(EngFunc_FindEntityByString,i,"classname","monster_entity"))>0;){
        if(!Monster(i))continue;
        get_entvar(i,var_origin,p);
        new Float:d=get_distance_f(from,p);
        if(d<dist){nearest=i;dist=d;}
    }
    if(!nearest){server_print("GC_TARGET 0");return PLUGIN_HANDLED;}
    // Post hooks are read-only, including trials without a health reserve.
    if(!watchingShots && recordUntil>get_gametime() && !botActor){
        RegisterHamFromEntity(Ham_TraceAttack,nearest,"ObserveHit",true);
        RegisterHamFromEntity(Ham_TakeDamage,nearest,"ObserveDamage",true);
        watchingShots=true;
    }
    new Float:lo[3],Float:hi[3],Float:eye[3];
    get_entvar(nearest,var_origin,p);get_entvar(nearest,var_mins,lo);get_entvar(nearest,var_maxs,hi);
    get_entvar(actor,var_view_ofs,eye);
    server_print("GC_TARGET %d %.2f %.2f %.2f %.2f %.2f %.2f %.2f %.2f %.2f %.2f",nearest,dist,
        from[0]+eye[0],from[1]+eye[1],from[2]+eye[2],p[0],p[1],p[2],
        p[2]+lo[2],p[2]+hi[2],Float:get_entvar(nearest,var_health));
    return PLUGIN_HANDLED;
}
// Read a single BSP brush by its inline model. No Use/Touch shortcuts.
public Brush()
{
    if(!Owned() || !Single() || read_argc()!=2)return PLUGIN_HANDLED;
    new n=read_argv_int(1),model[12],cls[40];
    if(n<1 || n>999)return PLUGIN_HANDLED;
    formatex(model,charsmax(model),"*%d",n);
    new ent=engfunc(EngFunc_FindEntityByString,0,"model",model);
    if(ent<=MaxClients || !pev_valid(ent)){server_print("GC_BRUSH %d 0",n);return PLUGIN_HANDLED;}
    new Float:lo[3],Float:hi[3],Float:v[3];
    get_entvar(ent,var_absmin,lo);get_entvar(ent,var_absmax,hi);get_entvar(ent,var_velocity,v);
    get_entvar(ent,var_classname,cls,charsmax(cls));
    server_print("GC_BRUSH %d %d %s %d %.1f %.1f %.1f %.1f %.1f %.1f %.1f %.1f %.1f %.1f",n,ent,cls,
        get_entvar(ent,var_solid),Float:get_entvar(ent,var_health),lo[0],lo[1],lo[2],hi[0],hi[1],hi[2],v[0],v[1],v[2]);
    return PLUGIN_HANDLED;
}
// Optional single shot along the player's current view. Does not bypass BSP,
// buttons, door collision, target health or damage rules.
public Ray()
{
    if(!Owned() || !Single() || botActor || !survival || !is_user_alive(actor) ||
        get_member_game(m_bFreezePeriod) || get_member_game(m_bRoundTerminating))return PLUGIN_HANDLED;
    new Float:from[3],Float:view[3],Float:angles[3],Float:dir[3];
    get_entvar(actor,var_origin,from);get_entvar(actor,var_view_ofs,view);
    get_entvar(actor,var_v_angle,angles);angle_vector(angles,ANGLEVECTOR_FORWARD,dir);
    for(new i=0;i<3;i++)from[i]+=view[i];
    ++shots;
    Emit("view ray from=%.1f,%.1f,%.1f angles=%.2f,%.2f",from[0],from[1],from[2],angles[1],angles[0]);
    rg_fire_bullets3(actor,actor,from,dir,0.0,8192.0,1,BULLET_PLAYER_338MAG,50000,1.0,false,shots);
    if(Owned() && is_user_alive(actor) && Float:get_entvar(actor,var_health)<100000.0)
        set_entvar(actor,var_health,200000.0);
    server_print("GC_RAY %d",shots);
    return PLUGIN_HANDLED;
}
public Observe()
{
    if(!Owned() || !Single())return PLUGIN_HANDLED;
    recordUntil=get_gametime()+float(clamp(read_argv_int(1),0,180));
    nextMoveSample=0.0;
    Emit("observe end=%.3f",recordUntil);
    return Motion();
}
public Motion()
{
    if(!Owned() || !Single() || !is_user_alive(actor))return PLUGIN_HANDLED;
    new Float:pt[3],Float:v[3],Float:a[3];
    get_entvar(actor,var_origin,pt);get_entvar(actor,var_velocity,v);get_entvar(actor,var_v_angle,a);
    server_print("GC_MOTION %.3f %.2f %.2f %.2f %.2f %.2f %.2f %.3f %.3f %.2f %d %d %.3f %.3f %d %d %d %d",
        get_gametime(),pt[0],pt[1],pt[2],v[0],v[1],v[2],a[1],a[0],Float:get_entvar(actor,var_maxspeed),
        get_entvar(actor,var_button),get_entvar(actor,var_flags),energy,capacity,powerFlags,kickFlags,powerLife,powerRevision);
    return PLUGIN_HANDLED;
}
public PostMove(id)
{
    if(id!=actor || !actor || recordUntil<=0.0)return;
    new Float:now=get_gametime();
    if(now>recordUntil){recordUntil=0.0;return;}
    if(now<nextMoveSample || !Owned() || !Single() || !is_user_alive(id))return;
    nextMoveSample=now+0.05;
    new Float:pt[3],Float:v[3],Float:a[3];
    get_entvar(id,var_origin,pt);get_entvar(id,var_velocity,v);get_entvar(id,var_v_angle,a);
    Emit("move %.2f %.2f %.2f %.2f %.2f %.2f %.2f %.2f %.2f %d %d %.3f %.3f %d %d %d %d",
        pt[0],pt[1],pt[2],v[0],v[1],v[2],a[1],a[0],Float:get_entvar(id,var_maxspeed),
        get_entvar(id,var_button),get_entvar(id,var_flags),energy,capacity,powerFlags,kickFlags,powerLife,powerRevision);
}
public PlayerDamage(id,inflictor,attacker,Float:dmg,bits)
{
    if(id!=actor || !Owned())return HAM_IGNORED;
    new accepted;GetOrigHamReturnInteger(accepted);
    if(dmg>0.0 && accepted && GetHamReturnStatus()<HAM_SUPERCEDE)
    {
        ++received;
        if(attacker==lastEntity || (Monster(attacker) && Kind(attacker)==11) || received<=4 || !(received%50) || !is_user_alive(id))
            Emit("hurt src=%d boss=%d dmg=%.1f hp=%.1f hits=%d",attacker,lastEntity,dmg,Float:get_entvar(id,var_health),received);
    }
    return HAM_IGNORED;
}
public BossDamage(id,inflictor,attacker,Float:dmg,bits)
{
    if(id!=lastEntity || attacker!=actor || !Owned())return HAM_IGNORED;
    ++hitCount;
    if(hitCount<=3 || !(hitCount%10) || get_entvar(id,var_deadflag)!=DEAD_NO)
        Emit("hit entity=%d damage=%.0f hp=%.0f armor=%.0f flags=%d",id,dmg,Float:get_entvar(id,var_health),Float:get_entvar(id,var_armorvalue),get_entvar(id,var_deadflag));
    return HAM_IGNORED;
}
bool:Monster(id)
{
    if(id<=MaxClients || pev_valid(id)!=2 || get_entvar(id,var_deadflag)!=DEAD_NO ||
        get_entvar(id,var_solid)==SOLID_NOT || Float:get_entvar(id,var_health)<=0.0)return false;
    new cls[32];get_entvar(id,var_classname,cls,charsmax(cls));
    return equal(cls,"monster_entity")!=0;
}
Kind(id)
{
    new model[88];get_entvar(id,var_model,model,charsmax(model));
    for(new i=1;i<sizeof models;i++)if(equali(model,models[i]))return i;
    return 0;
}
// Record real contacts with living monsters or a solid bomb. A groundentity may
// reflect an earlier collision while FL_ONGROUND is clear.
new touched, stamp, savedSerial;
new Float:nextContact;
public ContactPre(self,other)
{
    if(!actor || self!=lastEntity || lastKind!=7 || other<=MaxClients || get_gametime()<nextContact ||
        pev_valid(self)!=2 || get_entvar(self,var_sequence)!=19 || !Owned())return FMRES_IGNORED;
    if(!Monster(other)){
        if(pev_valid(other)!=2 || get_entvar(other,var_solid)==SOLID_NOT)return FMRES_IGNORED;
        new cls[32];get_entvar(other,var_classname,cls,charsmax(cls));
        if(!equal(cls,"lightzb_bomb"))return FMRES_IGNORED;
    }
    new model[100],Float:lo[3],Float:hi[3],Float:feet[3],Float:vel[3];
    get_entvar(self,var_velocity,vel);
    get_entvar(self,var_absmin,feet);get_entvar(other,var_absmin,lo);get_entvar(other,var_absmax,hi);
    get_entvar(other,var_model,model,charsmax(model));
    touched=other;savedSerial=pev_serial(other);nextContact=get_gametime()+0.45;++stamp;
    Emit("contact n=%d boss=%d other=%d floor=%.1f bottom=%.1f top=%.1f model=%s hp=%.1f serial=%d vz=%.1f flags=%d",
        stamp,self,other,feet[2],lo[2],hi[2],model,Float:get_entvar(other,var_health),
        savedSerial,vel[2],get_entvar(self,var_flags));
    return FMRES_IGNORED;
}
public ContactPost(self,other)
{
    if(!touched || self!=lastEntity || touched!=other)return FMRES_IGNORED;
    touched=0;
    if(pev_valid(other)==2 && savedSerial==pev_serial(other))
        Emit("postcontact n=%d other=%d solid=%d dead=%d hp=%.1f",stamp,other,
            get_entvar(other,var_solid),get_entvar(other,var_deadflag),Float:get_entvar(other,var_health));
    else Emit("postcontact n=%d removed=%d",stamp,other);
    return FMRES_IGNORED;
}
// Optional training fire while the local actor walks. Only consider nearby
// live monsters. A trace must hit a non-boss before a single bullet is fired.
// This does not open doors, remove walls or change player input.
new Float:coverUntil, coverCount;
public Cover()
{
    if(!Owned() || !Single() || !survival || botActor || read_argc()!=2)return PLUGIN_HANDLED;
    new seconds=clamp(read_argv_int(1),0,180);
    coverUntil=seconds ? get_gametime()+float(seconds) : 0.0;
    Emit("cover seconds=%d count=%d",seconds,coverCount);
    server_print("GC_COVER %d %d",seconds,coverCount);
    return PLUGIN_HANDLED;
}
CoverShot(const Float:from[3],const Float:target[3])
{
    new tr=create_tr2();
    engfunc(EngFunc_TraceLine,from,target,DONT_IGNORE_MONSTERS,actor,tr);
    new hit=get_tr2(tr,TR_pHit);
    free_tr2(tr);
    if(!Monster(hit) || Kind(hit))return;
    new Float:dir[3],Float:start[3];
    for(new i=0;i<3;i++){start[i]=from[i];dir[i]=target[i]-from[i];}
    new Float:d=vector_length(dir);if(d<0.1)return;
    for(new i=0;i<3;i++)dir[i]/=d;
    ++coverCount;
    if(coverCount<=3 || !(coverCount%50))Emit("cover shot=%d entity=%d distance=%.1f",coverCount,hit,d);
    rg_fire_bullets3(actor,actor,start,dir,0.0,d+8.0,1,BULLET_PLAYER_338MAG,50000,1.0,false,coverCount);
    if(Owned() && is_user_alive(actor) && Float:get_entvar(actor,var_health)<100000.0)
        set_entvar(actor,var_health,200000.0);
}
Sample()
{
    new n,found,kind,closeId,Float:from[3],Float:target[3],Float:best=240.0;
    new bool:protect=coverUntil>get_gametime() && survival && !botActor &&
        is_user_alive(actor) && !get_member_game(m_bFreezePeriod) && !get_member_game(m_bRoundTerminating);
    if(protect){
        new Float:view[3];get_entvar(actor,var_origin,from);get_entvar(actor,var_view_ofs,view);
        for(new j=0;j<3;j++)from[j]+=view[j];
    }
    for(new i=0;(i=engfunc(EngFunc_FindEntityByString,i,"classname","monster_entity"))>0;)
    {
        if(!Monster(i))continue;
        ++n;new k=Kind(i);
        if(k){found=i;kind=k;}
        else if(protect){
            new Float:pos[3];get_entvar(i,var_origin,pos);
            new Float:d=get_distance_f(from,pos);
            if(d<best){
                best=d;closeId=i;
                for(new j=0;j<3;j++)target[j]=pos[j];
            }
        }
    }
    if(closeId)CoverShot(from,target);
    seen=n;observedKind=kind;
    if(lastEntity && (!found || found!=lastEntity || kind!=lastKind)){
        Emit("removed entity=%d kind=%d hp_before=%d observed_hits=%d",lastEntity,lastKind,lastHp,hitCount);
        ++kills;lastEntity=lastKind=0;lastHp=0;
    }
    if(!found)return;
    new seq=get_entvar(found,var_sequence),Float:pt[3];get_entvar(found,var_origin,pt);
    if(!lastEntity){
        lastEntity=found;lastKind=kind;lastSequence=-1;hitCount=0;appeared=get_gametime();
        if(!hooked){RegisterHamFromEntity(Ham_TakeDamage,found,"BossDamage",true);hooked=true;}
        Emit("boss entity=%d kind=%d stage=%d hp=%.0f armor=%.0f pos=%.0f,%.0f,%.0f",found,kind,stage,Float:get_entvar(found,var_health),Float:get_entvar(found,var_armorvalue),pt[0],pt[1],pt[2]);
    }
    lastHp=floatround(Float:get_entvar(found,var_health));
    if(seq!=lastSequence || !(++stateStamp%25)){
        Emit("action kind=%d seq=%d hp=%d pos=%.0f,%.0f,%.0f",kind,seq,lastHp,pt[0],pt[1],pt[2]);
        if(kind==7){
            new Float:vel[3],Float:mins[3],ground=get_entvar(found,var_groundentity),base[32];
            get_entvar(found,var_velocity,vel);get_entvar(found,var_mins,mins);
            if(ground>0 && pev_valid(ground))get_entvar(ground,var_classname,base,charsmax(base));
            if(ground>MaxClients && pev_valid(ground)){
                new name[100];get_entvar(ground,var_model,name,charsmax(name));
                Emit("support entity=%d model=%s hp=%.1f",ground,name,Float:get_entvar(ground,var_health));
            }
            Emit("flight entity=%d seq=%d flags=%d ground=%d on=%s feet=%.1f velocity=%.1f,%.1f,%.1f",
                found,seq,get_entvar(found,var_flags),ground,base,pt[2]+mins[2],vel[0],vel[1],vel[2]);
        }
        lastSequence=seq;
    }
}
FireAt(id)
{
    if(!Monster(id) || Kind(id)!=lastKind || !Owned() || !is_user_alive(actor))return;
    new Float:from[3],Float:dir[3],Float:view[3],Float:lo[3],Float:hi[3];
    get_entvar(actor,var_origin,from);get_entvar(actor,var_view_ofs,view);
    get_entvar(id,var_origin,dir);get_entvar(id,var_mins,lo);get_entvar(id,var_maxs,hi);
    dir[2]+=lo[2]+(hi[2]-lo[2])*(0.3+float(shots%5)*0.13);
    for(new i=0;i<3;i++){from[i]+=view[i];dir[i]-=from[i];}
    new Float:length=vector_length(dir);if(length<0.1)return;
    for(new i=0;i<3;i++)dir[i]/=length;
    ++shots;
    rg_fire_bullets3(actor,actor,from,dir,0.0,8192.0,2,BULLET_PLAYER_338MAG,shotPower,1.0,false,shots);
    // A shot can earn upgrades and recalculate player HP before the next
    // frame. Reapply the test reserve only if the same actor is still alive.
    if(survival && Owned() && is_user_alive(actor) && Float:get_entvar(actor,var_health)<100000.0)
        set_entvar(actor,var_health,200000.0);
}
// Only exercise the two original BSP buttons in this loopback fixture.
// DispatchUse -> ButtonUse -> TriggerAndWait -> SUB_UseTargets. Do not
// invoke the detector or write the indicator, attack phase or boss HP.
public AngraSwitch()
{
    if(!survival || !botActor || !Owned() || !Single() || !is_user_alive(actor) ||
        stage!=2 || lastKind!=8 || !lastEntity || !Monster(lastEntity) ||
        get_member_game(m_bRoundTerminating) || get_member_game(m_bFreezePeriod))
        return PLUGIN_HANDLED;
    new press=read_argv_int(1),lights,buttons[2];
    if(press<0 || press>2)return PLUGIN_HANDLED;
    for(new i=0;i<2;i++){
        new name[32],classname[32],target[32];
        formatex(name,charsmax(name),"boss_button%d",i+1);
        new button=engfunc(EngFunc_FindEntityByString,0,"targetname",name);
        if(button<=MaxClients || pev_valid(button)!=2)return PLUGIN_HANDLED;
        get_entvar(button,var_classname,classname,charsmax(classname));
        get_entvar(button,var_target,target,charsmax(target));
        if(!equal(classname,"func_button") || !equal(target,"boss_detect"))return PLUGIN_HANDLED;
        buttons[i]=button;
        formatex(name,charsmax(name),"boss_use%d",i+1);
        new indicator=engfunc(EngFunc_FindEntityByString,0,"targetname",name);
        if(indicator<=MaxClients || !pev_valid(indicator))return PLUGIN_HANDLED;
        if(Float:get_entvar(indicator,var_renderamt)>0.0)lights|=1<<i;
    }
    if(press){
        if(!(lights & (1<<(press-1))))return PLUGIN_HANDLED;
        Emit("switch request=%d entity=%d lights=%d",press,buttons[press-1],lights);
        dllfunc(DLLFunc_Use,buttons[press-1],actor);
    }
    server_print("GC_ANGRA %d %d %d %d",lights,lastHint,buttons[0],buttons[1]);
    return PLUGIN_HANDLED;
}
public Fire()
{
    if(!survival || !Owned() || !Single())return PLUGIN_HANDLED;
    shotPower=clamp(read_argv_int(1),0,50000);delayFire=float(clamp(read_argv_int(2),0,180));
    stopAtHp=read_argc()==4?max(0,read_argv_int(3)):0;
    armed=shotPower!=0;Emit("controlled shots shotPower=%d delay=%.1f threshold=%d",shotPower,delayFire,stopAtHp);
    return Status();
}
public Place()
{
    if(!survival || !Owned() || !Single() || !is_user_alive(actor) || read_argc()!=4)return PLUGIN_HANDLED;
    new Float:pt[3],Float:zero[3];
    for(new i=0;i<3;i++){pt[i]=read_argv_float(1+i);if(!(floatabs(pt[i])<8192.0))return PLUGIN_HANDLED;}
    set_entvar(actor,var_velocity,zero);
    engfunc(EngFunc_SetOrigin,actor,pt);
    Emit("actor placement at %.0f,%.0f,%.0f",pt[0],pt[1],pt[2]);
    return Status();
}
public Frame()
{
    if(!actor || closing || !Owned())return FMRES_IGNORED;
    new Float:now=get_gametime();
    if(peer){
        if(!survival && !botActor && get_playersnum(1)==2 && now>=nextMove && PeerOwned()){
            nextMove=now+0.01;new Float:angles[3];get_entvar(peer,var_v_angle,angles);
            engfunc(EngFunc_RunPlayerMove,peer,angles,0.0,0.0,0.0,0,0,10);
        }
        return FMRES_IGNORED;
    }
    if(!Single())return FMRES_IGNORED;
    // A stationary actor can be repeatedly crushed by Boss feet (99999).
    // Keep a one-hit reserve only in the explicit survival experiment.
    if(survival && is_user_alive(actor) && (pendingHealth || Float:get_entvar(actor,var_health)<100000.0)){
        set_entvar(actor,var_health,200000.0);pendingHealth=false;Emit("test actor hp=200000");
    }
    if(botActor && now>=nextMove){
        nextMove=now+0.01;new Float:angles[3];get_entvar(actor,var_v_angle,angles);
        engfunc(EngFunc_RunPlayerMove,actor,angles,0.0,0.0,0.0,0,0,10);
    }
    if(now>=nextSample){nextSample=now+0.2;Sample();}
    if(armed && lastEntity && now>=appeared+delayFire && now>=nextShot){
        nextShot=now+0.125;
        if(stopAtHp && Monster(lastEntity) && Float:get_entvar(lastEntity,var_health)<=float(stopAtHp))
            armed=false;
        else FireAt(lastEntity);
    }
    return FMRES_IGNORED;
}
// One controlled shot per explicit request in the gate experiment. Leave
// spawning, wave timing, monster HP and slot release to normal game code.
public EventShot()
{
    if(read_argc()!=1 || !Single() || !Owned() || !botActor || !survival || !is_user_alive(actor) ||
        get_member_game(m_bFreezePeriod) || get_member_game(m_bRoundTerminating))return PLUGIN_HANDLED;
    new Float:from[3], Float:view[3], Float:pos[3], before=coverCount;
    get_entvar(actor,var_origin,from);
    get_entvar(actor,var_view_ofs,view);
    for(new j=0;j<3;j++)from[j]+=view[j];
    for(new i=0;coverCount==before &&
        (i=engfunc(EngFunc_FindEntityByString,i,"classname","monster_entity"))>0;)
    {
        if(!Monster(i) || Kind(i))continue;
        get_entvar(i,var_origin,pos);
        CoverShot(from,pos);
    }
    server_print("GC_EVT_SHOT %d %d",coverCount-before,coverCount);
    return PLUGIN_HANDLED;
}
// Exercise the actual TakeDamage handler on one living tracker. Only the
// explicitly started loopback bot trial may do this. No hit tracing is tested.
public TrackerSample()
{
    if(read_argc()!=1 || !Single() || !Owned() || !botActor || !survival || !is_user_alive(actor) ||
        get_member_game(m_bFreezePeriod) || get_member_game(m_bRoundTerminating))return PLUGIN_HANDLED;
    for(new i=0;(i=engfunc(EngFunc_FindEntityByString,i,"classname","monster_entity"))>0;)
    {
        if(!Monster(i) || Float:get_entvar(i,var_health)<5000.0)continue;
        new model[88],Float:rgb[3];
        get_entvar(i,var_model,model,charsmax(model));
        if(!equali(model,"models/player/speed_zombi_origin/speed_zombi_origin.mdl"))continue;
        get_entvar(i,var_rendercolor,rgb);
        new uid=pev_serial(i), Float:before=Float:get_entvar(i,var_health);
        new handled=ExecuteHamB(Ham_TakeDamage,i,actor,actor,100.0,DMG_BULLET);
        if(Monster(i) && pev_serial(i)==uid)
            Emit("tracker ent=%d serial=%d rgb=%.0f,%.0f,%.0f before=%.1f after=%.1f handled=%d",
                i,uid,rgb[0],rgb[1],rgb[2],before,Float:get_entvar(i,var_health),handled);
        break;
    }
    server_print("GC_TRACKER");
    return PLUGIN_HANDLED;
}
// Explicit, read-only census on the single local test actor. Sample the active
// monster models and the actual body group after spawn initialization. This
// command does not alter the selected row, the clock or the pool.
public EventCensus()
{
    if(!Single() || !Owned() || !botActor || !is_user_alive(actor))return PLUGIN_HANDLED;
    new count, bodyCount;
    for(new i=0;(i=engfunc(EngFunc_FindEntityByString,i,"classname","monster_entity"))>0;)
    {
        if(!Monster(i))continue;
        new model[96],Float:pos[3],Float:rgb[3],body=get_entvar(i,var_body);
        get_entvar(i,var_model,model,charsmax(model));
        get_entvar(i,var_origin,pos);
        get_entvar(i,var_rendercolor,rgb);
        if(body==1)++bodyCount;
        ++count;
        Emit("census stage=%d ent=%d model=%s body=%d skin=%d maxhp=%.0f xyz=%.0f,%.0f,%.0f rgb=%.0f,%.0f,%.0f",
            stage,i,model,body,get_entvar(i,var_skin),Float:get_entvar(i,var_max_health),
            pos[0],pos[1],pos[2],rgb[0],rgb[1],rgb[2]);
        new Float:velocity[3];
        get_entvar(i,var_velocity,velocity);
        Emit("motion stage=%d ent=%d seq=%d mode=%d amount=%.0f cap=%.1f vel=%.1f,%.1f,%.1f hp=%.1f",
            stage,i,get_entvar(i,var_sequence),get_entvar(i,var_rendermode),Float:get_entvar(i,var_renderamt),
            Float:get_entvar(i,var_maxspeed),velocity[0],velocity[1],velocity[2],Float:get_entvar(i,var_health));
    }
    new level[32];get_mapname(level,charsmax(level));
    if(equal(level,"zs_decoy"))
    {
        new const targets[][]={"bossroom_trigger","mm_bossroom","bossroom_door","boss_block_wall1"};
        for(new j=0;j<sizeof targets;j++)
        {
            for(new i=0;(i=engfunc(EngFunc_FindEntityByString,i,"targetname",targets[j]))>0;)
            {
                if(!pev_valid(i))continue;
                new Float:pos[3];get_entvar(i,var_origin,pos);
                Emit("target stage=%d ent=%d name=%s solid=%d next=%.3f xyz=%.0f,%.0f,%.0f",
                    stage,i,targets[j],get_entvar(i,var_solid),Float:get_entvar(i,var_nextthink),
                    pos[0],pos[1],pos[2]);
            }
        }
    }
    Emit("census-end stage=%d live=%d body1=%d",stage,count,bodyCount);
    server_print("GC_CENSUS %d %d %d",stage,count,bodyCount);
    return PLUGIN_HANDLED;
}
public Status()
{
    new xyz[3],hp,freeze=get_member_game(m_bFreezePeriod),ending=get_member_game(m_bRoundTerminating);
    new active,pending,maximum,mapId;
    csol_scenario_difficulty_info(active,pending,maximum,mapId);
    if(Owned() && is_user_alive(actor)){get_user_origin(actor,xyz);hp=floatround(Float:get_entvar(actor,var_health));}
    server_print("GC_FIELD %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d",
        floatround(get_gametime()),mapId,active,actor,hp,stage,total,births,freeze,ending,
        xyz[0],xyz[1],xyz[2],seen,observedKind,lastEntity,lastHp,lastSequence,kills,shots,hitCount,received,hpInit,hpUpdate,voteCount);
    return PLUGIN_HANDLED;
}
public Drop()
{
    if(Owned() && Single() && botActor && is_user_alive(actor))user_kill(actor);
    return PLUGIN_HANDLED;
}
public client_disconnected(id)
{
    if(id==peer){Emit("peer left slot=%d spawns=%d",peer,peerBirths);peer=peerUser=peerSerial=0;}
    if(id==actor){coverUntil=0.0;RestoreBase();actor=0;}
}
public End()
{
    closing=true;armed=false;coverUntil=0.0;RestoreBase();
    RemovePeer();
    if(Owned() && botActor)rh_drop_client(actor,"Field check finished");
    actor=0;closing=false;return PLUGIN_HANDLED;
}
public plugin_end() { End(); }
