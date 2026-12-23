// SPDX-License-Identifier: GPL-3.0-or-later
// Link with the ReHLDS game engine objects. Pass the server's delta.lst.
// Checks the weapon_data_t wire representation and the two local clock modes.
#include "precompiled.h"
#include "../../native/csol/weapons/machinegun_control.hpp"
#include "../../native/csol/weapons/machinegun_prediction.hpp"
#include <array>
#include <bit>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <stdexcept>

namespace
{
namespace mg = csol::machineguns;
weapon_data_t sample{};
float attackLock{}, reserve{};

void Require(bool ok, const char* label)
{
    if (!ok) throw std::runtime_error(label);
}

void Load(std::string schema, char* type, delta_t*& desc)
{
    Require(DELTA_ParseDescription(type, &desc, schema.data()) && desc && desc->fieldCount, "parse delta.lst");
#if defined(REHLDS_JIT) && (defined(REHLDS_OPT_PEDANTIC) || defined(REHLDS_FIXES))
    g_DeltaJitRegistry.CreateAndRegisterDeltaJIT(desc);
#endif
}

void Client(const edict_t*, int, clientdata_t* out)
{
    out->health = 100;
    out->m_iId = sample.m_iId;
    out->m_flNextAttack = attackLock;
    out->vuser4[1] = reserve;
}

int Weapons(edict_t*, weapon_data_t* out)
{
    std::fill_n(out, 64, weapon_data_t{});
    out[0] = sample;
    return 1;
}

struct Frame
{
    clientdata_t client{};
    weapon_data_t weapon{};
};

void Run(const char* schemaPath)
{
    std::ifstream stream(schemaPath, std::ios::binary);
    const std::string schema{std::istreambuf_iterator<char>(stream), {}};
    Require(!schema.empty(), "empty schema");
    char program[] = "machinegun-wire";
    char* args[]{program};
    COM_InitArgv(1, args);
    auto arena = std::make_unique<byte[]>(16 << 20);
    Memory_Init(arena.get(), 16 << 20);
    DELTA_Init();
    char players[] = "clientdata_t", weapons[] = "weapon_data_t";
    Load(schema, players, g_pclientdelta);
    Load(schema, weapons, g_pweapondelta);
    auto client = std::make_unique<client_t>();
    auto frames = std::make_unique<client_frame_t[]>(2);
    edict_t ed{};
    client->edict = &ed;
    client->frames = frames.get();
    client->lw = 1;
    g_psvs.clients = host_client = client.get();
    SV_UPDATE_MASK = 1;
    g_eGameType = GT_CStrike;
    CGameClient recipient(0, client.get());
    CGameClient* clients[]{&recipient};
    g_GameClients = clients;
    gEntityInterface.pfnUpdateClientData = Client;
    gEntityInterface.pfnGetWeaponData = Weapons;
    auto transmit = [&](Frame& previous, int& sequence, bool expectWeapon)
    {
        const int base = sequence - 1;
        client->netchan.outgoing_sequence = sequence++;
        // The server reads a byte. Only the missing baseline uses -1.
        client->delta_sequence = base < 0 ? -1 : (base & 255);
        std::array<byte, 8192> data{};
        sizebuf_t msg{"mg-wire", 0, data.data(), int(data.size()), 0};
        SV_WriteClientdataToMessage(client.get(), &msg);
        Require(msg.cursize > 1 && data[0] == svc_clientdata, "svc_clientdata");
        net_message = msg;
        MSG_BeginReading();
        Require(MSG_ReadByte() == svc_clientdata, "client header");
        MSG_StartBitReading(&net_message);
        const bool delta = MSG_ReadBits(1) != 0;
        Require(delta == (base >= 0), "baseline selector");
        if (delta) Require(MSG_ReadBits(8) == (base & 255), "baseline sequence");
        Frame result = previous;
        DELTA_ParseDelta(reinterpret_cast<byte*>(&previous.client), reinterpret_cast<byte*>(&result.client),
            g_pclientdelta);
        bool sent{};
        while (MSG_ReadBits(1))
        {
            Require(!sent && MSG_ReadBits(6) == 0, "exactly the extended slot");
            DELTA_ParseDelta(reinterpret_cast<byte*>(&previous.weapon), reinterpret_cast<byte*>(&result.weapon),
                g_pweapondelta);
            sent = true;
        }
        MSG_EndBitReading(&net_message);
        Require(!msg_badread && msg_readcount == msg.cursize, "complete packet");
        Require(sent == expectWeapon, "unchanged weapon omitted");
        return result;
    };
    int packets{}, omitted{}, fresh{}, changed{};
    for (int clock : {0, 1})
    {
        sv_rehlds_local_gametime.value = float(clock);
        g_psv.time = 137.75;
        recipient.SetupLocalGameTime();
        for (const auto& variant : mg::Variants)
        {
            const bool rotary = mg::Rotary(variant);
            Frame previous{};
            int sequence{};
            for (int n = -1; n <= 255; ++n)
            {
                sample = {};
                sample.m_iId = variant.id;
                sample.m_iClip = n < 0 ? 200 : 199;
                sample.iuser1 = rotary ? 4 : 0;
                sample.m_iWeaponState = rotary ? 0 : mg::WeaponStateMovingShot;
                sample.m_fInZoom = std::min(n + 1, 255);
                sample.fuser1 = n < 0 ? mg::InitialAccuracy(variant) : mg::AccuracyAfterTrigger(variant, n);
                sample.m_fReloadTime = 3.f;
                sample.m_flNextPrimaryAttack = -.001f;
                mg::PackTimers(sample, sample.m_flNextPrimaryAttack, 0.f, rotary);
                for (int phase : {0, 1, 2})
                {
                    if (phase == 2)
                    {
                        // A released trigger can return the counter to zero while
                        // leaving the previous accuracy in the baseline.
                        sample.m_fInZoom = 0;
                        sample.m_iWeaponState |= mg::WeaponStateDirection;
                    }
                    fresh += sequence == 0;
                    omitted += phase == 1;
                    auto result = transmit(previous, sequence, phase != 1);
                    const auto& w = result.weapon;
                    Require(result.client.m_iId == variant.id && result.client.health == 100, "client identity");
                    Require(w.m_iId == variant.id && w.m_iClip == sample.m_iClip && w.iuser1 == sample.iuser1 &&
                        w.m_iWeaponState == sample.m_iWeaponState && w.m_fInZoom == sample.m_fInZoom &&
                        w.m_fReloadTime == sample.m_fReloadTime, "weapon and mastery fields");
                    const auto wire = float(int(double(sample.fuser1) * 1000.) / 1000.);
                    Require(w.fuser1 == wire, "unexpected accuracy encoding");
                    changed += w.fuser1 != sample.fuser1;
                    std::printf("%d %d %d %d %d %d %d %d %u %u\n", clock, variant.id, n, phase, w.m_iClip,
                        w.iuser1, w.m_fInZoom, w.m_iWeaponState, std::bit_cast<unsigned>(sample.fuser1),
                        std::bit_cast<unsigned>(w.fuser1));
                    previous = result;
                    ++packets;
                }
            }
        }
        for (const auto& variant : mg::Variants)
        {
            const bool rotary = mg::Rotary(variant);
            float remaining = mg::ReloadTime(variant);
            for (int i = 0; i < (rotary ? 250 : 235); ++i) remaining -= mg::StepSeconds(20);
            Require(remaining > 0 && remaining < .001f, "positive lock rounds to zero");
            Frame previous{};
            int sequence{};
            // Keep the baseline in wire form. A replay must not mutate it.
            for (int step = 0; step < 7; ++step)
            {
                const bool loading = step >= 1 && step <= 4;
                const bool transferred = step >= 5;
                attackLock = step == 1 ? .02075f : step < 4 ? remaining : 0.f;
                reserve = transferred ? 0.f : 9.f;
                sample = {};
                sample.m_iId = variant.id;
                sample.m_fInReload = loading;
                sample.m_iClip = transferred ? 198 : 189;
                sample.iuser1 = rotary && loading ? 2 : 0;
                sample.m_flNextPrimaryAttack = rotary && loading ? attackLock : -.001f;
                sample.m_fReloadTime = 3;
                sample.m_iWeaponState = mg::WeaponStateDirection;
                mg::PackTimers(sample, sample.m_flNextPrimaryAttack, attackLock, rotary, attackLock);
                auto result = transmit(previous, sequence, step != 3 && step != 6);
                previous = result;
                auto& w = result.weapon;
                auto& lock = result.client.m_flNextAttack;
                Require(result.client.m_iId == variant.id && w.m_iId == variant.id &&
                    w.m_fInReload == loading && w.m_iClip == sample.m_iClip &&
                    result.client.vuser4[1] == reserve, "reload state and finite reserve");
                Require(lock == (step == 1 ? .020f : 0.f), "coarse player lock");
                const bool exact = loading && attackLock > 0;
                Require(bool(w.m_iWeaponState & mg::PreciseReload) == exact &&
                    bool(w.m_iWeaponState & mg::PrecisePrimary) == (rotary || !exact),
                    "reload marker lifetime");
                Require(mg::UnpackTimers(w, &lock) && lock == (exact ? attackLock : 0.f) &&
                    w.m_flNextPrimaryAttack == sample.m_flNextPrimaryAttack &&
                    w.m_fReloadTime == 3 && (w.m_iWeaponState & mg::WeaponStateDirection),
                    "recover only the active reload without changing unrelated fields");
            }
        }
        attackLock = reserve = 0.f;
    }
    Require(packets == 6168 && omitted == 2056 && fresh == 8 && changed == 96, "wire coverage");
}
}

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    try { Run(argv[1]); return 0; }
    catch (const std::exception& error) { std::fprintf(stderr, "%s\n", error.what()); return 1; }
}
