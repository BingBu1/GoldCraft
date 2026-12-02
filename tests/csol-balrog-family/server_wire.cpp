// SPDX-License-Identifier: GPL-3.0-or-later
#include "../csol-human-kick-damage/world_fixture.hpp"
#include "../../native/csol/server/custom/weapon_mastery.h"
#include "../../native/csol/weapons/balrog1_clock.hpp"
#include "../../native/csol/weapons/balrog_prediction.hpp"
#include "../../native/include/goldcraft/inventory_restore.hpp"
#include "wire_sample.hpp"
#include <array>

namespace {
using sdk_test::Engine;
using sdk_test::Require;
using namespace balrog_wire_test;
struct Model { const char* classname; int id; };
constexpr Model families[]{
    {"weapon_balrog3",195},{"weapon_balrog3b",245},{"weapon_balrog5",177},
    {"weapon_balrog5b",243},{"weapon_balrog7",172},{"weapon_balrog7b",242}
};
void BeginMap(Engine& engine)
{
    engine.Prepare("2");
    g_pGameRules = InstallGameRules();
    Require(g_pGameRules && CSOL_UsesScenarioRules() && !CSOL_RulesRejected(),"install scenario rules");
    g_pGameRules->m_bFreezePeriod = FALSE;
    g_engfuncs.pfnGetPhysicsInfoString = [](const edict_t*) { return ""; };
    g_engfuncs.pfnInfoKeyValue = [](char*,const char* key) -> char* {
        return const_cast<char*>(std::strcmp(key,"csol_protocol") ? "" : "1");
    };
}
CBasePlayer& Player(Engine& engine)
{
    auto* ed = engine.Reserve(1,"player");
    auto* player = GetClassPtr<CCSPlayer>(reinterpret_cast<CBasePlayer*>(&ed->v));
    ed->v.flags = FL_CLIENT | FL_ONGROUND;
    ed->v.deadflag = DEAD_NO;
    ed->v.health = 100;
    ed->v.fov = 90;
    ed->v.viewmodel = Engine::String("models/wire-test.mdl");
    player->m_iTeam = CT;
    player->m_iJoiningState = JOINED;
    player->m_iNumSpawns = 1;
    player->m_bCanShoot = true;
    return *player;
}
CBasePlayerWeapon& Give(CBasePlayer& player,const Model& kind)
{
    auto* ed = Engine::Create(Engine::String(kind.classname));
    auto* item = dynamic_cast<CBasePlayerWeapon*>(CBaseEntity::Instance(ed));
    Require(item != nullptr,"actual weapon entity factory");
    item->CBasePlayerWeapon::Spawn();
    ItemInfo info{};
    Require(item->CSPlayerItem()->GetItemInfo(&info) && info.iId == kind.id,"spawned weapon API metadata");
    item->m_pPlayer = &player;
    item->pev->owner = player.edict();
    const auto slot = item->iItemSlot();
    item->m_pNext = player.m_rgpPlayerItems[slot];
    player.m_rgpPlayerItems[slot] = item;
    player.m_pActiveItem = item;
    item->m_iPrimaryAmmoType = 1;
    player.m_rgAmmo[1] = 50;
    return *item;
}
void Capture(Engine& engine,CBasePlayer& player,CBasePlayerWeapon& weapon,Phase phase,std::ostream& out, double expectedEnd=-1., float mastery=0.f)
{
    std::array<weapon_data_t,64> packed{};
    clientdata_t cd{};
    engine.api.pfnUpdateClientData(player.edict(),1,&cd);
    Require(engine.api.pfnGetWeaponData(player.edict(),packed.data()) == 1,"GetWeaponData");
    const auto& w = packed[0];
    if (w.m_iId != weapon.m_iId || cd.m_iId != w.m_iId || cd.health != player.pev->health) {
        std::cerr << "weapon=" << weapon.m_iId << " slot=" << w.m_iId << " client=" << cd.m_iId
                  << " clientHealth=" << cd.health << " playerHealth=" << player.pev->health << '\n';
        throw std::runtime_error("normal slot and player identity");
    }
    const bool charged = phase == fireReady || phase == unchanged || phase == death;
    const bool pistol = weapon.m_iId == 191 || weapon.m_iId == 244;
    const auto& clock = packed[csol::balrog::gun1::clock::Slot];
    const auto commandEnd = csol::balrog::gun1::clock::Read(clock,weapon.m_iId);
    Require(expectedEnd < 0. ? !commandEnd : commandEnd == expectedEnd,"actual recipient and time from GetWeaponData");
    Require(w.m_fReloadTime == mastery,"actual registered mastery tier");
    if (pistol) {
        Require(csol::balrog::UnpackAccuracy({w.fuser1,w.m_flNextReload}) == weapon.m_flLastFire,"real B1 last fire");
        Require(w.m_iWeaponState == (weapon.m_iWeaponState & 2),"B1 mode bit");
    } else if (weapon.m_iId == 195 || weapon.m_iId == 245)
        Require(w.m_iWeaponState == int(charged), "B3 BCS flag");
    else {
        const bool five = weapon.m_iId == 177 || weapon.m_iId == 243;
        const int expected = five ? (charged ? 2 : 0) : (charged ? 0xb3 : 0x70);
        Require(w.m_fInZoom == expected && w.m_iWeaponState == (charged ? 2 : 0),
            "B5 stack or B7 charge and threshold before encoding");
    }
    Require(w.m_iClip == weapon.m_iClip,"normal clip");
    Require(csol::balrog::UnpackCount({w.fuser2,w.fuser3}) == weapon.m_iShotsFired,"GetWeaponData dispatched count");
    Require(csol::balrog::UnpackAccuracy({w.m_flPumpTime,w.m_fNextAimBonus}) == weapon.m_flAccuracy,"GetWeaponData dispatched accuracy");
    Require(w.iuser1 == csol::balrog::PackConditions({false,true}),"scenario source conditions");
    Sample sample{};
    sample.phase=phase;sample.id=cd.m_iId;sample.health=cd.health;sample.shots=weapon.m_iShotsFired;
    sample.shootFlags=cd.iuser3;sample.viewmodel=cd.viewmodel;sample.playerFlags=cd.flags;
    sample.deadflag=cd.deadflag;sample.fov=cd.fov;sample.reserve=cd.vuser4.y;sample.nextAttack=cd.m_flNextAttack;
    sample.clip=weapon.m_iClip;sample.accuracy=weapon.m_flAccuracy;sample.weapon=w;
    sample.commandClock=clock; sample.expectedCommandEnd=expectedEnd;
    sample.lastFire=weapon.m_flLastFire; sample.mastery=mastery;
    Write(out,sample);
}
void SetVariantState(CBasePlayerWeapon& weapon, bool charged)
{
    if (weapon.m_iId == 195 || weapon.m_iId == 245) {
        weapon.m_iWeaponState = charged ? 0x100 : 0;
        return;
    }

    auto& restorable = dynamic_cast<goldcraft::inventory::RestorableWeapon&>(weapon);
    goldcraft::inventory::Snapshot snapshot{};
    Require(restorable.SaveInventorySnapshot(snapshot), "capture current variant state");
    if (weapon.m_iId == 177 || weapon.m_iId == 243) {
        // State, recoil direction, deployment, target, hits, stack level.
        std::array<std::uint64_t,6> state{charged ? 2u : 0u, 0, 1, charged ? 1u : 0u, 0, charged ? 2u : 0u};
        Require(snapshot.kind == 177 && snapshot.bytes == sizeof(state), "B5 inventory state");
        std::memcpy(snapshot.data.data(), state.data(), sizeof(state));
    } else {
        // State, recoil direction, deployment, charge count, threshold, armed.
        std::array<int,6> state{0, 0, 1, charged ? 3 : 0, charged ? 11 : 7, int(charged)};
        Require(snapshot.kind == 172 && snapshot.bytes == sizeof(state), "B7 inventory state");
        std::memcpy(snapshot.data.data(), state.data(), sizeof(state));
    }
    Require(restorable.RestoreInventorySnapshot(snapshot), "install controlled variant state");
}
void Ready(CBasePlayerWeapon& weapon, int shots)
{
    SetVariantState(weapon, false);
    weapon.m_iClip = 5;
    weapon.m_iShotsFired = shots;
    weapon.m_flAccuracy = .35123456f;
    weapon.m_flLastFire = 175.5f;
    weapon.m_flNextPrimaryAttack = weapon.m_flNextSecondaryAttack = -.001f;
    weapon.m_flTimeWeaponIdle = 1;
}
void Legacy(std::ostream& output)
{
    auto engine=std::make_unique<Engine>();
    BeginMap(*engine);
    auto* player=&Player(*engine);
    unsigned index{};
    for (const auto& kind: families) {
        auto& weapon=Give(*player,kind);
        Ready(weapon,0);
        Capture(*engine,*player,weapon,index++ ? switchSlot : equip,output);
        weapon.m_iShotsFired=65537;
        weapon.m_iClip=4;
        SetVariantState(weapon, true);
        Capture(*engine,*player,weapon,fireReady,output);
        Capture(*engine,*player,weapon,unchanged,output);
        player->pev->deadflag=DEAD_DEAD;
        player->pev->health=0;
        Capture(*engine,*player,weapon,death,output);
        player->pev->deadflag=DEAD_NO;
        player->pev->health=100;
        ++player->m_iNumSpawns;
        Ready(weapon,0);
        Capture(*engine,*player,weapon,Phase::respawn,output);
    }
    Engine::Remove(player->edict());
    player=&Player(*engine);
    auto& rejoined=Give(*player,families[1]);
    Ready(rejoined,0);
    Capture(*engine,*player,rejoined,reconnect,output);
    engine->Clear();
    BeginMap(*engine);
    auto& next=Player(*engine);
    auto& nextGun=Give(next,families[5]);
    Ready(nextGun,0);
    Capture(*engine,next,nextGun,mapChange,output);

}
}
namespace {
using SetRecipient = void(*)(edict_t*,double,int);
void Pistols(std::ostream& out, SetRecipient setRecipient, bool newMap)
{
    kick_world_test::WorldFixture world;
    auto& engine=world.engine;
    auto& player=world.Player();
    player.pev->flags |= FL_ONGROUND;
    player.pev->fov = 90;
    player.pev->viewmodel = Engine::String("models/wire-test.mdl");
    player.m_bCanShoot = true;
    g_pGameRules->m_bFreezePeriod = FALSE;
    g_engfuncs.pfnGetPhysicsInfoString = [](const edict_t*) { return ""; };
    g_engfuncs.pfnInfoKeyValue = [](char*,const char* key) -> char* {
        return const_cast<char*>(std::strcmp(key,"csol_protocol") ? "" : "1");
    };
    auto* mastery=world.session->Mastery();
    auto credit=CSOL_MasteryPlayerCredit(*world.runtime,player,191);
    Require(mastery && credit, "real registered mastery player");
    for (unsigned tier=1; tier<=3; ++tier)
        Require(mastery->AdvanceTier(credit.Owner())==tier,"advance shared tier");
    constexpr float tierField=259.f;
    for (Model model : {Model{"weapon_balrog1",191},Model{"weapon_balrog1b",244}}) {
        auto& gun=Give(player,model);
        gun.m_iClip=5; gun.m_iShotsFired=0; gun.m_flAccuracy=.82f;
        gun.m_flNextPrimaryAttack=gun.m_flNextSecondaryAttack=-.001f;
        gun.m_flTimeWeaponIdle=1.f; gun.m_iWeaponState=0;
        const double end=(newMap ? 1.0 : 7200.) + .123456789 + (model.id==244 ? .5 : 0.);
        gun.m_flLastFire=float(end-.16875);
        setRecipient(player.edict(),end,1);
        Capture(engine,player,gun,model.id==244 ? switchSlot : newMap ? mapChange : equip,out,end,tierField);
        Capture(engine,player,gun,unchanged,out,end,tierField);
        const double next=end+.056712345;
        setRecipient(player.edict(),next,1);
        Capture(engine,player,gun,corrected,out,next,tierField);
        gun.m_iWeaponState=2;
        Capture(engine,player,gun,fireReady,out,next,tierField);
        player.pev->health=0; player.pev->deadflag=DEAD_DEAD;
        Capture(engine,player,gun,death,out,-1.,tierField);
        player.pev->health=100; player.pev->deadflag=DEAD_NO; ++player.m_iNumSpawns;
        Capture(engine,player,gun,Phase::respawn,out,next,tierField);
        // Two failure paths at the engine interface, followed by a fresh
        // receiver baseline and therefore a different absolute command clock.
        setRecipient(&engine.edicts[2],next,1);
        Capture(engine,player,gun,wrongRecipient,out,-1.,tierField);
        setRecipient(player.edict(),next,0);
        Capture(engine,player,gun,wrongRecipient,out,-1.,tierField);
        setRecipient(player.edict(),next+1.,1);
        Capture(engine,player,gun,reconnect,out,next+1.,tierField);
        auto& rifle=Give(player,families[0]); Ready(rifle,0);
        Capture(engine,player,rifle,switchSlot,out,-1.,tierField);
    }
    setRecipient(nullptr,0.,0);
}
}
int main(int argc,char** argv)
{
    if (argc == 3 && !std::strcmp(argv[1],"--legacy")) {
        try {
            std::ofstream output(argv[2],std::ios::binary);
            Legacy(output);
            return output ? 0 : 1;
        } catch(const std::exception& ex) { std::cerr<<ex.what()<<'\n';return 1; }
    }
    if (argc != 5) return 2;
    try {
        std::ofstream output(argv[1],std::ios::binary | std::ios::app);
        Require(bool(output),"open wire samples");
        auto dll=LoadLibraryA(argv[4]);
        Require(dll!=nullptr,"load fixture ReHLDS");
        auto setRecipient=reinterpret_cast<SetRecipient>(GetProcAddress(dll,"WireSetRecipient"));
        auto decode=reinterpret_cast<int(*)(const char*,const char*,const char*)>(GetProcAddress(dll,"WireDecode"));
        Require(setRecipient && decode,"loaded engine test exports");
        Pistols(output,setRecipient,false);
        Pistols(output,setRecipient,true);
        output.close();
        Require(bool(output),"complete server snapshots");
        std::cout << "GameDLL emitted eight gun identities\n";
        return decode(argv[2],argv[1],argv[3]);
    }
    catch(const std::exception& ex) { std::cerr<<ex.what()<<'\n';return 1; }
}
