// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "wire_sample.hpp"
#include <memory>
#include <iterator>
namespace {
using namespace sfsniper_wire;
Sample current;
void ClientData(const edict_t*,int,clientdata_t* out){*out=current.client;}
int WeaponData(edict_t*,weapon_data_t* out){std::copy(current.weapons.begin(),current.weapons.end(),out);return 1;}
void Load(std::string schema,char* type,delta_t*& desc){Require(DELTA_ParseDescription(type,&desc,schema.data())&&desc&&desc->fieldCount,"installed delta description");
#if defined(REHLDS_JIT) && (defined(REHLDS_OPT_PEDANTIC) || defined(REHLDS_FIXES))
    g_DeltaJitRegistry.CreateAndRegisterDeltaJIT(desc);
#endif
}
void Run(const char* schemaPath,const char* inputPath,const char* outputPath)
{
    std::ifstream schemaFile(schemaPath,std::ios::binary);std::string schema{std::istreambuf_iterator<char>(schemaFile),{}};
    Require(!schema.empty(),"delta schema");char name[]="rail-wire";char* args[]{name};COM_InitArgv(1,args);
    auto arena=std::make_unique<byte[]>(16<<20);Memory_Init(arena.get(),16<<20);DELTA_Init();
    char cd[]="clientdata_t",wd[]="weapon_data_t";Load(schema,cd,g_pclientdelta);Load(schema,wd,g_pweapondelta);
    auto client=std::make_unique<client_t>();auto frames=std::make_unique<client_frame_t[]>(2);edict_t ed{};
    client->edict=&ed;client->frames=frames.get();client->lw=1;g_psvs.clients=host_client=client.get();SV_UPDATE_MASK=1;g_eGameType=GT_CStrike;
    CGameClient game(0,client.get());CGameClient* clients[]{&game};g_GameClients=clients;
    gEntityInterface.pfnUpdateClientData=ClientData;gEntityInterface.pfnGetWeaponData=WeaponData;
    std::ofstream out(outputPath,std::ios::binary);unsigned packets{},omitted{},first{};
    for(int clock:{0,1}){
        sv_rehlds_local_gametime.value=float(clock);g_psv.time=137.75;game.SetupLocalGameTime();
        std::ifstream input(inputPath,std::ios::binary);Require(bool(input),"server stream");
        Sample previous{};int sequence{};
        while(Read(input,current)){
            bool fresh=current.phase==0;int base=fresh?-1:sequence-1;client->netchan.outgoing_sequence=sequence;client->delta_sequence=base;
            std::array<byte,8192> bytes{};sizebuf_t msg{"rail-wire",0,bytes.data(),int(bytes.size()),0};SV_WriteClientdataToMessage(client.get(),&msg);
            Require(msg.cursize>1&&bytes[0]==svc_clientdata,"actual svc_clientdata");net_message=msg;MSG_BeginReading();Require(MSG_ReadByte()==svc_clientdata,"message type");
            MSG_StartBitReading(&net_message);bool delta=MSG_ReadBits(1)!=0;Require(delta==!fresh,"reset and delta baselines");
            if(delta)Require(MSG_ReadBits(8)==(base&255),"baseline sequence");else ++first;
            Sample zero{},baseline=delta?previous:zero,result=baseline;result.phase=current.phase;result.serial=current.serial;
            DELTA_ParseDelta(reinterpret_cast<byte*>(&baseline.client),reinterpret_cast<byte*>(&result.client),g_pclientdelta);
            bool sent{};while(MSG_ReadBits(1)){auto slot=MSG_ReadBits(6);Require(slot<64,"weapon slot");sent|=slot==0;
                DELTA_ParseDelta(reinterpret_cast<byte*>(&baseline.weapons[slot]),reinterpret_cast<byte*>(&result.weapons[slot]),g_pweapondelta);}
            MSG_EndBitReading(&net_message);Require(!msg_badread&&msg_readcount==msg.cursize,"entire message parsed");
            if(current.phase==1){Require(!sent,"unchanged weapon omitted");++omitted;}
            auto& w=result.weapons[0];auto& expected=current.weapons[0];
            Require(result.client.m_iId==181&&result.client.health==current.client.health&&result.client.deadflag==current.client.deadflag&&
                result.client.fov==current.client.fov&&result.client.iuser3==current.client.iuser3&&result.client.vuser4[1]==current.client.vuser4[1],"player controls survive engine delta");
            Require(w.m_iId==181&&w.iuser1==181&&w.m_iClip==expected.m_iClip&&w.m_fInZoom==expected.m_fInZoom&&w.m_iWeaponState==expected.m_iWeaponState,"railgun clip and resume fields survive engine delta");
            Write(out,result);previous=result;++sequence;++packets;
        }
    }
    Require(packets==144&&omitted==36&&first==36,"two time modes and18 authoritative cases");
    std::printf("{\"packets\":%u,\"unchanged\":%u,\"first\":%u}\n",packets,omitted,first);
}
}
int main(int argc,char** argv){if(argc!=4)return 2;try{Run(argv[1],argv[2],argv[3]);return 0;}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}}
