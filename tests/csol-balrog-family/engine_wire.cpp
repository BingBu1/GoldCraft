// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "../csol-balrog-family/wire_sample.hpp"
#include "../../native/csol/weapons/balrog_prediction.hpp"
#include "../../native/csol/weapons/balrog1_clock.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <iterator>
#include <memory>
#include <string>

namespace {
using namespace balrog_wire_test;
Sample current;
void ClientData(const edict_t*, int, clientdata_t* out)
{
    out->m_iId = current.id;
    out->health = current.health;
    out->iuser3 = current.shootFlags; out->viewmodel = current.viewmodel;
    out->flags = current.playerFlags; out->deadflag = current.deadflag;
    out->fov = current.fov; out->vuser4[1] = current.reserve;
    out->m_flNextAttack = current.nextAttack;
}
int WeaponData(edict_t*, weapon_data_t* out)
{
    std::fill_n(out, 64, weapon_data_t{});
    out[0] = current.weapon;
    out[csol::balrog::gun1::clock::Slot] = current.commandClock;
    return 1;
}
void Require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}
void Load(const std::string& schema, char* type, delta_t*& desc)
{
    std::string copy(schema);
    Require(DELTA_ParseDescription(type, &desc, copy.data()) && desc && desc->fieldCount, "parse installed delta.lst");
#if defined(REHLDS_JIT) && (defined(REHLDS_OPT_PEDANTIC) || defined(REHLDS_FIXES))
    g_DeltaJitRegistry.CreateAndRegisterDeltaJIT(desc);
#endif
}
struct Decoded { clientdata_t client{}; std::array<weapon_data_t, 64> weapons{}; };
void Test(const char* schemaPath, const char* samplesPath, const char* outputPath)
{
    std::ifstream schemaFile(schemaPath, std::ios::binary);
    const std::string schema{std::istreambuf_iterator<char>(schemaFile), {}};
    Require(!schema.empty(), "missing schema");
    std::array<char, 5> name{"wire"};
    char* args[]{name.data()};
    COM_InitArgv(1,args);
    auto arena = std::make_unique<byte[]>(16 << 20);
    Memory_Init(arena.get(), 16 << 20);
    DELTA_Init();
    char clientType[] = "clientdata_t", weaponType[] = "weapon_data_t";
    Load(schema,clientType,g_pclientdelta);
    Load(schema,weaponType,g_pweapondelta);
    auto client = std::make_unique<client_t>();
    auto frames = std::make_unique<client_frame_t[]>(2);
    edict_t ed{};
    client->edict = &ed;
    client->frames = frames.get();
    client->lw = 1;
    g_psvs.clients = host_client = client.get();
    SV_UPDATE_MASK = 1;
    g_eGameType = GT_CStrike;
    CGameClient gameClient(0,client.get());
    CGameClient* clients[]{&gameClient};
    g_GameClients = clients;
    gEntityInterface.pfnUpdateClientData = ClientData;
    gEntityInterface.pfnGetWeaponData = WeaponData;
    std::ofstream output(outputPath, std::ios::binary);
    unsigned packets{}, omitted{}, fresh{};
    for (int clock = 0; clock < 2; ++clock) {
        sv_rehlds_local_gametime.value = float(clock);
        g_psv.time = 137.75;
        gameClient.SetupLocalGameTime();
        std::ifstream input(samplesPath,std::ios::binary);
        Require(bool(input), "missing GameDLL snapshots");
        int sequence{};
        Decoded previous{};
        while (Read(input,current)) {
            const bool reset = current.phase == equip || current.phase == reconnect || current.phase == mapChange;
            const int base = reset ? -1 : sequence-1;
            client->netchan.outgoing_sequence = sequence;
            client->delta_sequence = base;
            std::array<byte,8192> bytes{};
            sizebuf_t message{"wire",0,bytes.data(),int(bytes.size()),0};
            SV_WriteClientdataToMessage(client.get(),&message);
            Require(message.cursize > 1 && bytes[0] == svc_clientdata,"svc_clientdata header");
            net_message = message;
            MSG_BeginReading();
            Require(MSG_ReadByte() == svc_clientdata,"receive message type");
            MSG_StartBitReading(&net_message);
            const bool delta = MSG_ReadBits(1) != 0;
            Require(delta == !reset,"baseline flag");
            if (delta) Require(MSG_ReadBits(8) == (base & 255),"baseline sequence");
            else ++fresh;
            Decoded baseline = delta ? previous : Decoded{};
            Decoded result = baseline;
            DELTA_ParseDelta(reinterpret_cast<byte*>(&baseline.client),reinterpret_cast<byte*>(&result.client),g_pclientdelta);
            bool sent{}, sentClock{};
            while (MSG_ReadBits(1)) {
                const auto index = MSG_ReadBits(6);
                Require(index < result.weapons.size(),"slot range");
                if (index == 0) sent = true;
                if (index == csol::balrog::gun1::clock::Slot) sentClock = true;
                DELTA_ParseDelta(reinterpret_cast<byte*>(&baseline.weapons[index]),
                    reinterpret_cast<byte*>(&result.weapons[index]),g_pweapondelta);
            }
            MSG_EndBitReading(&net_message);
            Require(!msg_badread && msg_readcount == message.cursize,"complete delta message");
            Require(result.client.m_iId == current.id && result.client.health == current.health,"clientdata identity/health");
            const auto& w = result.weapons[0];
            Require(w.m_iId == current.id && w.m_iClip == current.clip,"decoded weapon ID/clip");
            if (current.phase == unchanged) { Require(!sent && !sentClock,"unchanged snapshot must use both baselines"); ++omitted; }
            if (current.id) {
                Require(csol::balrog::UnpackCount({w.fuser2,w.fuser3}) == current.shots,"decoded consecutive shots");
                Require(csol::balrog::UnpackAccuracy({w.m_flPumpTime,w.m_fNextAimBonus}) == current.accuracy,"decoded accuracy bits");
                Require(w.iuser1 == csol::balrog::PackConditions({false,true}),"decoded mode 15 conditions");
                // B3 inherits the stock shot-count mirror in this unsigned 8-bit
                // field. Its predictor takes the full count from fuser2/3.
                const bool b3 = current.id == 195 || current.id == 245 || current.id == 191 || current.id == 244;
                const int zoom = b3 ? std::clamp(current.shots,0,255) : current.weapon.m_fInZoom;
                Require(w.m_iWeaponState == current.weapon.m_iWeaponState && w.m_fInZoom == zoom,"variant state");
                // Unsigned legacy time saturates outside 22-bit range; the B1
                // predictor uses its own lossless pair for late joiners.
                if (current.id != 191 && current.id != 244)
                    Require(w.m_fAimedDamage == current.weapon.m_fAimedDamage - (clock ? 137.75f : 0.f),"actual local time conversion");
            }
            const auto& anchor = result.weapons[csol::balrog::gun1::clock::Slot];
            const auto timestamp = csol::balrog::gun1::clock::Read(anchor,current.id);
            if (current.expectedCommandEnd >= 0.) {
                Require(timestamp && *timestamp == current.expectedCommandEnd,"command clock bit-exact after engine delta");
                Require(csol::balrog::UnpackAccuracy({w.fuser1,w.m_flNextReload}) == current.lastFire,
                    "last shot remains in authoritative time basis");
            } else {
                const weapon_data_t zero{};
                Require(!timestamp && !std::memcmp(&anchor,&zero,sizeof(zero)),"cleared auxiliary slot");
            }
            Require(w.m_fReloadTime == current.mastery,"mastery survives transport independently of command time");
            Sample delivered = current;
            delivered.commandClock = anchor;
            delivered.weapon = w;
            delivered.id = result.client.m_iId;
            delivered.health = result.client.health;
            delivered.shootFlags=result.client.iuser3; delivered.viewmodel=result.client.viewmodel;
            delivered.playerFlags=result.client.flags; delivered.deadflag=result.client.deadflag;
            delivered.fov=result.client.fov; delivered.reserve=result.client.vuser4[1];
            delivered.nextAttack=result.client.m_flNextAttack;
            Require(delivered.shootFlags==current.shootFlags && delivered.viewmodel==current.viewmodel &&
                delivered.playerFlags==current.playerFlags && delivered.deadflag==current.deadflag &&
                delivered.fov==current.fov && delivered.reserve==current.reserve && delivered.nextAttack==current.nextAttack,
                "player prediction controls survived delta");
            Write(output,delivered);
            previous = result;
            ++sequence;
            ++packets;
        }
    }
    Require(packets && omitted && fresh,"both first and delta samples required");
    std::printf("{\"packets\":%u,\"unchanged\":%u,\"first\":%u,\"clocks\":2}\n",packets,omitted,fresh);
}
}
// The GameDLL SDK loads this engine fixture as swds.dll. The exported
// control supplies test inputs to a real CGameClient. The versioned factory,
// GetHostClient and GetSvTimeBase remain the production implementations.
extern "C" __declspec(dllexport) void WireSetRecipient(edict_t* ed, double end, int eligible)
{
    static client_t backing{};
    static CGameClient client(0,&backing);
    static CGameClient* clients[]{&client};
    g_psvs.clients = &backing;
    g_psvs.maxclients = g_psvs.maxclientslimit = 1;
    g_GameClients = clients;
    host_client = ed ? &backing : nullptr;
    backing.edict = ed;
    client.SetConnected(eligible != 0);
    client.SetActive(true);
    client.SetSpawned(true);
    client.SetSvTimeBase(end);
}
extern "C" __declspec(dllexport) int WireDecode(const char* schema,const char* input,const char* output)
{
    try { Test(schema,input,output); return 0; }
    catch (const std::exception& ex) { std::fprintf(stderr,"%s\n",ex.what()); return 1; }
}
int main(int argc,char** argv)
{
    if (argc != 4) return 2;
    try { Test(argv[1],argv[2],argv[3]); return 0; }
    catch (const std::exception& ex) { std::fprintf(stderr,"%s\n",ex.what()); return 1; }
}
