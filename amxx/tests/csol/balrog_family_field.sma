// SPDX-License-Identifier: GPL-3.0-or-later
// Temporary loopback-only field observer. Test delivery is separate from shop acceptance.
#include <amxmodx>
#include <fakemeta>
#include <fun>
#include <reapi>
#include <hamsandwich>

new hits, kills, sounds, animations, particles;
new Float:damageTotal, Float:beforeHealth;
new const names[][]={"weapon_balrog1","weapon_balrog1b","weapon_balrog3","weapon_balrog3b",
    "weapon_balrog5","weapon_balrog5b","weapon_balrog7","weapon_balrog7b","weapon_balrog9","weapon_balrog9b"};
new bool:enabled;
new inputOwner,inputTarget,inputTargetSerial,protectedUser;new Float:inputLook[3],Float:inputUntil;

public plugin_init()
{
    register_plugin("Balrog local field witness","1.1","GoldCraft");
    new ip[32];get_cvar_string("ip",ip,charsmax(ip));
    if(!is_dedicated_server() || !equal(ip,"127.0.0.1"))return;
    enabled=true;
    register_srvcmd("balrog_field","control");
    register_forward(FM_CmdStart,"aimCommand");
    register_forward(FM_PlayerPreThink,"shieldHealth");
    RegisterHam(Ham_TakeDamage,"monster_entity","beforeDamage");
    RegisterHam(Ham_TakeDamage,"monster_entity","afterDamage",true);
    RegisterHookChain(RH_SV_StartSound,"heard",true);
    new msg=get_user_msgid("WeaponAnim");if(msg)register_message(msg,"animation");
    msg=get_user_msgid("MPToCL");if(msg)register_message(msg,"effect");
}
public animation(message,dest,id){if(id==1)animations++;return PLUGIN_CONTINUE;}
public effect(message,dest,id){if(id==1 || id==0)particles++;return PLUGIN_CONTINUE;}
public heard(recipients,ent,ch,const sample[],vol,Float:att,flags,pitch)
{
    if(contain(sample,"weapons/balrog")==0){sounds++;server_print("bf_sound sample=%s channel=%d",sample,ch);}
    return HC_CONTINUE;
}
public beforeDamage(ent,inf,att,Float:amount,bits)
{
    if(att==1 && is_user_connected(1))beforeHealth=Float:get_entvar(ent,var_health);
    return HAM_IGNORED;
}
public afterDamage(ent,inf,att,Float:amount,bits)
{
    if(att==1 && is_user_connected(1)){
        new Float:after=Float:get_entvar(ent,var_health);
        new Float:actual=floatmax(0.0,beforeHealth-floatmax(0.0,after));
        if(actual>0.0){hits++;damageTotal+=actual;if(after<=0.0)kills++;}
        server_print("bf_hit target=%d inf=%d requested=%.3f actual=%.3f hp=%.3f hits=%d kills=%d",ent,inf,amount,actual,after,hits,kills);
    }
    return HAM_IGNORED;
}
public shieldHealth(id)
{
    if(id==1 && protectedUser==get_user_userid(id) && is_user_alive(id))set_entvar(id,var_health,30000.0);
    return FMRES_IGNORED;
}
public aimCommand(id,command,seed)
{
    if(id==1 && inputOwner==get_user_userid(id) && is_user_alive(id) && get_gametime()<inputUntil)
    {
        if(inputTarget>MaxClients && pev_valid(inputTarget) && pev_serial(inputTarget)==inputTargetSerial &&
            get_entvar(inputTarget,var_deadflag)==DEAD_NO && Float:get_entvar(inputTarget,var_health)>0.0){
            new Float:p[3],Float:t[3],Float:eye[3],Float:direction[3];
            get_entvar(id,var_origin,p);get_entvar(id,var_view_ofs,eye);get_entvar(inputTarget,var_origin,t);
            for(new i=0;i<3;i++)direction[i]=t[i]-p[i]-eye[i];
            vector_to_angle(direction,inputLook);if(inputLook[0]>180.0)inputLook[0]-=360.0;inputLook[0]=-inputLook[0];
        }
        set_uc(command,UC_ViewAngles,inputLook);
    }
    return FMRES_IGNORED;
}
public control()
{
    new op[20],arg[48];read_argv(1,op,charsmax(op));read_argv(2,arg,charsmax(arg));
    if(!enabled || !is_user_connected(1)){server_print("bf alive=0 connected=0");return PLUGIN_HANDLED;}
    if(equal(op,"aimtarget") && is_user_alive(1)){
        new target=str_to_num(arg);
        if(target>MaxClients && pev_valid(target) && FClassnameIs(target,"monster_entity")){
            inputOwner=get_user_userid(1);inputTarget=target;inputTargetSerial=pev_serial(target);inputUntil=get_gametime()+6.0;
        }
    }
    if(equal(op,"aim") && is_user_alive(1) && read_argc()==4){
        inputLook[0]=floatclamp(str_to_float(arg),-85.0,85.0);
        read_argv(3,arg,charsmax(arg));inputLook[1]=str_to_float(arg);inputLook[2]=0.0;
        inputOwner=get_user_userid(1);inputTarget=0;inputUntil=get_gametime()+6.0;
    }
    if(equal(op,"join")){engclient_cmd(1,"csol_character_select","1");client_cmd(1,"csol_characters");}
    if(equal(op,"quit"))client_cmd(1,"quit");
    if(equal(op,"closeui"))client_cmd(1,"csol_characters");
    if(equal(op,"protect") && is_user_alive(1)){protectedUser=get_user_userid(1);set_user_godmode(1,1);set_entvar(1,var_takedamage,DAMAGE_NO);set_entvar(1,var_health,30000.0);}
    if(equal(op,"equip") && is_user_alive(1)){
        new ok=-1;for(new i=0;i<sizeof names;i++)if(equal(arg,names[i]))ok=i;
        if(ok>=0){
            new e=rg_give_item(1,names[ok],GT_REPLACE);
            new sw=e>0?rg_switch_weapon(1,e):0;
            server_print("bf_delivery name=%s entity=%d switched=%d",names[ok],e,sw);
        }
    }
    if(equal(op,"cash"))rg_add_account(1,60000,AS_SET);
    if(equal(op,"held") && is_user_alive(1)){
        for(new slot=1;slot<=3;slot++){
            new ent=get_member(1,m_rgpPlayerItems,slot),classname[48];
            if(ent<=0 || !pev_valid(ent))continue;
            get_entvar(ent,var_classname,classname,charsmax(classname));
            if(equal(arg,classname))rg_switch_weapon(1,ent);
        }
    }
    if(equal(op,"cashbox"))rg_add_account(1,60000,AS_SET);
    if(equal(op,"shopbox") || equal(op,"box")){
        new quote[12];
        num_to_str(get_cvar_num("csol_custom_blind_box_price_3"),quote,charsmax(quote));
        if(equal(op,"shopbox"))client_cmd(1,"csol_blindbox csol %s",quote);
        else engclient_cmd(1,"csol_blindbox","csol",quote);
    }
    if(equal(op,"ammo"))engclient_cmd(1,"csol_ammo_refill","2000");
    if(equal(op,"select") && is_user_alive(1)){
        new e=get_member(1,m_pActiveItem);
        if(equal(arg,"knife"))engclient_cmd(1,"weapon_knife");
        else if(e>0)rg_switch_weapon(1,e);
    }
    if((equal(op,"durable") || equal(op,"approach")) && is_user_alive(1)){
        new e=str_to_num(arg);
        if(e>MaxClients && pev_valid(e) && FClassnameIs(e,"monster_entity") &&
            get_entvar(e,var_deadflag)==DEAD_NO && Float:get_entvar(e,var_health)>0.0){
            if(equal(op,"durable")){set_entvar(e,var_health,10000.0);server_print("bf_durable entity=%d hp=10000",e);}
            else {
                new text[16];read_argv(3,text,charsmax(text));new Float:range=floatclamp(str_to_float(text),48.0,200.0);
                new Float:p[3],Float:t[3],Float:d[3];get_entvar(1,var_origin,p);get_entvar(e,var_origin,t);
                d[0]=p[0]-t[0];d[1]=p[1]-t[1];new Float:len=floatsqroot(d[0]*d[0]+d[1]*d[1]);
                if(len<1.0){d[0]=1.0;d[1]=0.0;len=1.0;}
                p[0]=t[0]+range*d[0]/len;p[1]=t[1]+range*d[1]/len;p[2]=t[2];
                new tr=create_tr2();engfunc(EngFunc_TraceHull,p,p,DONT_IGNORE_MONSTERS,HULL_HUMAN,1,tr);
                if(!get_tr2(tr,TR_StartSolid) && !get_tr2(tr,TR_AllSolid)){
                    engfunc(EngFunc_SetOrigin,1,p);engfunc(EngFunc_DropToFloor,1);
                    server_print("bf_approach entity=%d distance=%.1f pos=%.2f,%.2f,%.2f",e,range,p[0],p[1],p[2]);
                }else server_print("bf_approach blocked entity=%d",e);
                free_tr2(tr);
            }
        }
    }
    if(equal(op,"trace") && is_user_alive(1)){
        new Float:o[3],Float:a[3],Float:fwd[3],Float:end[3];get_entvar(1,var_origin,o);get_entvar(1,var_view_ofs,end);
        for(new i=0;i<3;i++)o[i]+=end[i];get_entvar(1,var_v_angle,a);angle_vector(a,ANGLEVECTOR_FORWARD,fwd);
        new tr=create_tr2();
        for(new scale=128;scale<=1024;scale*=2){
            for(new i=0;i<3;i++)end[i]=o[i]+fwd[i]*float(scale);
            rg_trace_line(o,end,DONT_IGNORE_MONSTERS,1,tr);
            new hit=get_tr2(tr,TR_pHit),cls[48];if(hit>0&&pev_valid(hit))get_entvar(hit,var_classname,cls,charsmax(cls));
            server_print("bf_trace dist=%d start=%.2f,%.2f,%.2f end=%.2f,%.2f,%.2f hit=%d class=%s fraction=%.3f",scale,o[0],o[1],o[2],end[0],end[1],end[2],hit,cls,get_tr2(tr,TR_flFraction));
        }
        free_tr2(tr);
    }
    if(equal(op,"targets")){
        new e=-1,n;
        while((e=engfunc(EngFunc_FindEntityByString,e,"classname","monster_entity"))>0 && n<8){
            if(get_entvar(e,var_deadflag)!=DEAD_NO || Float:get_entvar(e,var_health)<=0.0)continue;
            new Float:p[3];get_entvar(e,var_origin,p);
            server_print("bf_target entity=%d hp=%.2f pos=%.2f,%.2f,%.2f",e,Float:get_entvar(e,var_health),p[0],p[1],p[2]);n++;
        }
    }
    if(equal(op,"reset")){hits=kills=sounds=animations=particles=0;damageTotal=0.0;}
    if(equal(op,"inventory") || equal(op,"box")){
        for(new slot=1;slot<=3;slot++){
            new ent=get_member(1,m_rgpPlayerItems,slot),classname[48];
            if(ent<=0 || !pev_valid(ent))continue;
            get_entvar(ent,var_classname,classname,charsmax(classname));
            new at=get_member(ent,m_Weapon_iPrimaryAmmoType);
            server_print("bf_inventory slot=%d id=%d name=%s clip=%d reserve=%d",slot,get_member(ent,m_iId),classname,
              get_member(ent,m_Weapon_iClip),at>=0 && at<32?get_member(1,m_rgAmmo,at):-1);
        }
    }
    new w=get_member(1,m_pActiveItem),clip=-1,ammo=-1,id,cls[48],model[128],Float:p[3],Float:v[3];
    if(w>0 && pev_valid(w)){
        get_entvar(w,var_classname,cls,charsmax(cls));clip=get_member(w,m_Weapon_iClip);id=get_member(w,m_iId);
        new idx=get_member(w,m_Weapon_iPrimaryAmmoType);if(idx>=0 && idx<32)ammo=get_member(1,m_rgAmmo,idx);
    }
    get_entvar(1,var_origin,p);get_entvar(1,var_v_angle,v);get_entvar(1,var_viewmodel,model,charsmax(model));
    server_print("bf alive=%d user=%d weapon=%s id=%d clip=%d ammo=%d money=%d hp=%.2f pos=%.2f,%.2f,%.2f angle=%.2f,%.2f model=%s hits=%d kills=%d damage=%.3f sounds=%d anim=%d effects=%d",
      is_user_alive(1),get_user_userid(1),cls,id,clip,ammo,get_member(1,m_iAccount),Float:get_entvar(1,var_health),
      p[0],p[1],p[2],v[0],v[1],model,hits,kills,damageTotal,sounds,animations,particles);
    return PLUGIN_HANDLED;
}
