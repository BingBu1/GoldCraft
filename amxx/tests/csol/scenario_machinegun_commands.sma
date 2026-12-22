// SPDX-License-Identifier: GPL-3.0-or-later
// Dedicated loopback SDK observer. Only the local server console can arm a trace.
#include <amxmodx>
#include <fakemeta>
#include <reapi>

#define CAPACITY 6144
#define WIDTH 16
new const dumpName[]="addons/amxmodx/logs/gc_machinegun_commands.bin";
new records[WIDTH * CAPACITY], rows, pending, sampleItem, sourceSerial, clientId, overflow, invalid;
new bool:recording;

public plugin_init()
{
    register_plugin("Scenario machine gun command observer","1","GoldCraft");
    new addr[32],map[32];
    get_cvar_string("ip",addr,charsmax(addr));
    get_mapname(map,charsmax(map));
    if (!is_dedicated_server() || !equal(addr,"127.0.0.1") || !equal(map,"zs_deadend")) return;
    register_srvcmd("gc_mg_trace","Control");
    register_forward(FM_CmdStart,"BeginCommand");
    register_forward(FM_CmdEnd,"EndCommand");
}

public Control()
{
    new op[16], written;
    read_argv(1,op,charsmax(op));
    if (equal(op,"start") && !recording && is_user_alive(1) && !is_user_bot(1) && !is_user_hltv(1))
    {
        new addr[32];
        get_user_ip(1,addr,charsmax(addr),true);
        if (equal(addr,"127.0.0.1") && get_cvar_num("csol_game_mode")==2 && !file_exists(dumpName))
        {
            clientId=get_user_userid(1);
            pending=rows=overflow=invalid=0;
            recording=true;
        }
    }
    if (equal(op,"stop") && recording)
    {
        recording=false;
        if (pending || !is_user_alive(1) || get_user_userid(1)!=clientId || get_cvar_num("csol_game_mode")!=2)
            ++invalid;
        pending=0;
        if (rows && !overflow && !invalid && !file_exists(dumpName))
        {
            new file=fopen(dumpName,"wb");
            if (file)
            {
                written=fwrite_blocks(file,records,rows*WIDTH,BLOCK_INT);
                fclose(file);
            }
        }
    }
    server_print("TRACE active=%d rows=%d overflow=%d written=%d invalid=%d",recording,rows,overflow,written,invalid);
    return PLUGIN_HANDLED;
}

public BeginCommand(id,cmd,seed)
{
    if (!recording || id!=1) return FMRES_IGNORED;
    if (pending) ++invalid;
    pending=0;
    if (!is_user_alive(id) || get_user_userid(id)!=clientId) {++invalid;return FMRES_IGNORED;}
    new ent=get_member(id,m_pActiveItem);
    if (ent<=MaxClients || pev_valid(ent)!=2) return FMRES_IGNORED;
    new gun=get_member(ent,m_iId);
    if (gun!=45 && gun!=59 && gun!=76 && gun!=77) return FMRES_IGNORED;
    if (rows>=CAPACITY) {++overflow;return FMRES_IGNORED;}
    sampleItem=ent;
    sourceSerial=pev_serial(ent);
    new i=rows*WIDTH;
    records[i]=rows;
    records[i+1]=seed;
    records[i+2]=gun;
    records[i+3]=get_uc(cmd,UC_Msec);
    records[i+4]=get_uc(cmd,UC_Buttons);
    records[i+5]=get_member(ent,m_Weapon_iClip);
    records[i+6]=pev(id,pev_weaponanim);
    records[i+7]=get_member(ent,m_Weapon_flNextPrimaryAttack);
    records[i+8]=get_member(id,m_flNextAttack);
    pending=1;
    return FMRES_IGNORED;
}

public EndCommand(id)
{
    if (!recording || id!=1 || !pending) return FMRES_IGNORED;
    pending=0;
    if (!is_user_alive(id) || get_user_userid(id)!=clientId) {++invalid;return FMRES_IGNORED;}
    // A successful weapon switch can retire the old item inside this command.
    // Only a still-active item with a changed identity invalidates the sample.
    if (get_member(id,m_pActiveItem)!=sampleItem) return FMRES_IGNORED;
    if (pev_valid(sampleItem)!=2 || pev_serial(sampleItem)!=sourceSerial ||
        get_member(sampleItem,m_iId)!=records[rows*WIDTH+2]) {++invalid;return FMRES_IGNORED;}
    new i=rows*WIDTH;
    records[i+9]=get_member(sampleItem,m_Weapon_iClip);
    records[i+10]=pev(id,pev_weaponanim);
    records[i+11]=get_member(sampleItem,m_Weapon_flNextPrimaryAttack);
    records[i+12]=get_member(id,m_flNextAttack);
    records[i+13]=_:get_gametime();
    records[i+14]=get_member(sampleItem,m_Weapon_fInReload);
    records[i+15]=sampleItem;
    ++rows;
    return FMRES_IGNORED;
}
