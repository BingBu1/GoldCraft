// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the normal portable shop command and both native inventory slots.
#include "../csol-human-kick-damage/world_fixture.hpp"
#include "../../native/csol/buy_menu.hpp"
#include "../../native/csol/server/buy_menu.h"
#include "../../native/csol/server/custom/gameplay_settings.h"
#include "../../native/csol/server/weapons/weapons.h"
#include "../../native/csol/server/weapons/weapon_service.h"
#include "../../native/csol/server/weapons/wpn_janus1.cpp"
#include "../../native/csol/server/weapons/wpn_sfsniper.cpp"
#include "../../native/csol/server/weapons/wpn_cannon.h"
#include "client.h"
#include <cstdlib>
#include <fstream>
#include <iterator>

namespace {
using namespace kick_world_test;
int purchaseChecks{}, purchaseFailures{}, rejects{};
bool rejectSaw{};
int charges{};
int observedRailClip{},observedRailReserve{},observedReserveBefore{};

void Account(IReGameHook_CBasePlayer_AddAccount* chain, CBasePlayer* player, int amount, RewardType reason, bool track)
{
    if (amount == -16000) ++charges;
    chain->callNext(player, amount, reason, track);
}

void Expect(bool condition, const char* name)
{
    ++purchaseChecks;
    if (!condition) {
        ++purchaseFailures;
        std::cerr << "FAIL " << name << '\n';
    }
}

BOOL Deploy(IReGameHook_CBasePlayerWeapon_DefaultDeploy* chain, CBasePlayerWeapon* weapon,
    char* view, char* player, int anim, char* extension, int skip)
{
    if (rejectSaw && CSOL_IsSfsniper(*weapon)) {
        ++rejects;
        return FALSE;
    }
    return chain->callNext(weapon, view, player, anim, extension, skip);
}

void PrepareResources(std::map<std::string, std::string>& files)
{
    files["resource/item.csv"] += "495,sfsniper,sfsniper,Equipment,4,181\r\n598,janus1,janus1,Equipment,1,228\r\n";
    const char* file = std::getenv("CSOL_TEST_BUY_MENU");
    Require(file && *file, "set CSOL_TEST_BUY_MENU to the base buy-menu JSON");
    std::ifstream input(file, std::ios::binary);
    Require(bool(input), "open base buy-menu resource");
    const std::string menu{std::istreambuf_iterator<char>(input), {}};
    for (const auto& resource : csol::buy::Resources(csol::buy::ParsePresentation(menu)))
        files[resource] = "controlled menu media";
    files[csol::buy::PresentationResource] = menu;
}

void Run()
{
    WorldFixture world(PrepareResources);
    auto& player = world.Player();
    player.pev->flags = FL_CLIENT | FL_ONGROUND;
    player.m_iAutoWepSwitch = 1;
    g_engfuncs.pfnInfoKeyValue = [](char*, const char* name) -> char* {
        return const_cast<char*>(std::strcmp(name, "csol_protocol") == 0 ? "1" : "");
    };
    g_engfuncs.pfnCanSkipPlayer = [](const edict_t*) { return 0; };
    g_engfuncs.pfnGetModelPtr = [](edict_t*) -> void* { return nullptr; };
    g_engfuncs.pfnMakeVectors = [](const float* angles) {
        AngleVectors(angles, gpGlobals->v_forward, gpGlobals->v_right, gpGlobals->v_up);
    };
    g_engfuncs.pfnCmd_Argc = [] { return 3; };
    g_engfuncs.pfnCmd_Argv = [](int index) -> const char* {
        constexpr const char* arguments[]{"csol_blindbox", "csol", "16000"};
        return index >= 0 && index < 3 ? arguments[index] : "";
    };
    CSOL_InitWeapons();
    world.e.Set("csol_weapons", "1");
    CSOL_ResetWeaponRegistry();
    CSOL_PrecacheWeapons();
    Require(CSOL_SfsniperReady() && CSOL_Janus1Ready(), "both native weapon factories precached");
    Require(CSOL_PrecacheBuyMenu() && CSOL_ScenarioCanBuy(), "actual portable shop ready");
    const auto prices = CSOL_ReadBlindBoxPrices();
    Require(prices && (*prices)[2] == 16000, "read current box price from gameplay settings");

    namespace custom = csol::scenario::custom;
    auto snapshot = CSOL_CustomSettings();
    Require(bool(snapshot), "store published the shop settings");
    custom::Draft pool(*snapshot);
    custom::Error error;
    const std::array<custom::BlindBoxEntry, 2> rewards{{{"sfsniper", 1}, {"janus1", 1}}};
    Require(pool.SetPool(custom::BlindBox::Csol, rewards, error) && pool.Finish(snapshot, error),
        "configure the deterministic two-slot supply pool");
    CSOL_PrepareBlindBoxPools(*snapshot);
    Require(CSOL_CanDeliverScenarioWeapon(&player, 181) && CSOL_CanDeliverScenarioWeapon(&player, 228),
        "both exact reward IDs are available on the current map");
    g_ReGameHookchains.m_CBasePlayer_AddAccount.registerHook(Account, 192);

    const auto open = [&] {
        Require(CSOL_BuyMenuCommand(player.edict(), "csol_blindbox"), "registered shop command");
    };
    const auto slot = [&](int number) {
        return dynamic_cast<CBasePlayerWeapon*>(player.m_rgpPlayerItems[number]);
    };
    const auto owned = [&](CBasePlayerWeapon* weapon) {
        return weapon && weapon->m_pPlayer == &player && weapon->pev->owner == player.edict() && !weapon->m_pNext;
    };
    const auto full = [&](CBasePlayerWeapon* weapon) {
        return weapon && weapon->m_iPrimaryAmmoType > 0 && weapon->m_iPrimaryAmmoType < MAX_AMMO_SLOTS &&
            weapon->m_iClip == weapon->iMaxClip() && player.m_rgAmmo[weapon->m_iPrimaryAmmoType] == weapon->iMaxAmmo1();
    };
    Require(!player.CanPlayerBuy(false), "buyer is outside the stock buy zone");
    const auto oldPrimary = slot(PRIMARY_WEAPON_SLOT), oldPistol = slot(PISTOL_SLOT);
    const auto oldActive = player.m_pActiveItem;
    player.m_iAccount = 15999;
    open();
    Expect(player.m_iAccount == 15999 && slot(PRIMARY_WEAPON_SLOT) == oldPrimary &&
        slot(PISTOL_SLOT) == oldPistol, "insufficient funds preserve both slots");

    player.m_iAccount = 32000;
    g_ReGameHookchains.m_CBasePlayerWeapon_DefaultDeploy.registerHook(Deploy, 192);
    rejectSaw = true;
    open();
    rejectSaw = false;
    g_ReGameHookchains.m_CBasePlayerWeapon_DefaultDeploy.unregisterHook(Deploy);
    Expect(charges == 1, "rejected deployment follows one actual debit");
    Expect(rejects > 0, "sfsniper reaches actual Deploy after the pistol");
    Expect(player.m_iAccount == 32000 && slot(PRIMARY_WEAPON_SLOT) == oldPrimary &&
        slot(PISTOL_SLOT) == oldPistol && player.m_pActiveItem == oldActive,
        "failed primary deploy refunds the charge and rolls back the secondary");

    std::array<int,MAX_AMMO_SLOTS> ammoBefore{};
    std::copy_n(player.m_rgAmmo,MAX_AMMO_SLOTS,ammoBefore.begin());
    open();
    auto* saw = slot(PRIMARY_WEAPON_SLOT);
    auto* pistol = slot(PISTOL_SLOT);
    Expect(charges == 2 && player.m_iAccount == 16000, "charge the quoted 16000 once");
    Expect(owned(saw) && CSOL_IsSfsniper(*saw) && player.m_pActiveItem == saw &&
        CSOL_SfsniperDeploymentComplete(*saw), "actual sfsniper deployed in the primary slot");
    Expect(owned(pistol) && CSOL_IsJanus1(*pistol) && pistol->m_iId == 228, "actual JANUS-1 in the pistol slot");
    Require(saw&&saw->m_iPrimaryAmmoType>0&&saw->m_iPrimaryAmmoType<MAX_AMMO_SLOTS,"actual railbeam ammo index");
    observedRailClip=saw->m_iClip;observedRailReserve=player.m_rgAmmo[saw->m_iPrimaryAmmoType];
    observedReserveBefore=ammoBefore[saw->m_iPrimaryAmmoType];
    Expect(observedRailClip==20&&observedRailReserve==observedReserveBefore,
        "original direct-chamber supply fills20 without inventing reserve ammunition");
    Expect(pistol&&pistol->m_iClip==5, "JANUS direct chamber is full");
    int janusPrice{},janusCount{};
    Expect(CSOL_AmmoPurchase(228,janusPrice,janusCount)&&janusPrice==400&&janusCount==1,"original JANUS ammo trade");
    pistol->m_iClip=1;Expect(CSOL_GiveClipAmmo(&player,pistol,5)&&pistol->m_iClip==5,"direct clip supply fills only to five");
    Expect(player.SwitchWeapon(pistol),"switch to newly delivered JANUS");
    auto janusState=static_cast<CJanus1*>(pistol)->Read();janusState.mode=j::Mode::Crazy;janusState.deadline=gpGlobals->time+8;janusState.special=255;static_cast<CJanus1*>(pistol)->Store(janusState);
    weapon_data_t janusWire[MAX_WEAPONS]{};
    Expect(GetWeaponData(player.edict(),janusWire)==1&&janusWire[0].m_iId==228&&janusWire[0].iuser1==228&&janusWire[0].m_iWeaponState==7&&janusWire[0].m_fInZoom==255&&janusWire[0].fuser1==8,"actual upstream JANUS state/deadline packing");
    Expect(player.SwitchWeapon(saw),"switch back to primary railbeam");
    const auto* entry=csol::buy::Find(181);
    Expect(entry&&entry->source==csol::buy::WeaponSource::Csol&&entry->category==4,
        "actual catalog retains CSOL-only direct-purchase exclusion");
    int ammoPrice{},ammoCount{};
    Expect(CSOL_AmmoPurchase(181,ammoPrice,ammoCount)&&ammoPrice==180&&ammoCount==1,
        "original railbeam purchase record reaches registry");
    player.m_bResumeZoom=true;player.m_iLastZoom=35;
    weapon_data_t wire[MAX_WEAPONS]{};
    Expect(GetWeaponData(player.edict(),wire)==1,"actual upstream GetWeaponData runs");
    const int predictionSlot=CSOL_PredictionSlot(181,true);
    Expect(predictionSlot>=0&&predictionSlot<MAX_WEAPONS&&wire[predictionSlot].m_iId==181&&
        wire[predictionSlot].m_iClip==20&&wire[predictionSlot].iuser1==181&&
        wire[predictionSlot].m_fInZoom==1&&wire[predictionSlot].m_iWeaponState==35,
        "actual upstream pack carries railbeam identity clip and zoom resume fields");
    player.m_iAccount = 32000;
    open();
    Expect(player.m_iAccount == 32000 && slot(PRIMARY_WEAPON_SLOT) == saw && slot(PISTOL_SLOT) == pistol,
        "already owned rewards cannot cost another 16000");
    g_ReGameHookchains.m_CBasePlayer_AddAccount.unregisterHook(Account);
    Expect(!CSOL_RulesRejected(), "map remains playable after both transactions");
}
}
int main()
{
    try { Run(); }
    catch (const std::exception& ex) { ++purchaseFailures; std::cerr << ex.what() << '\n'; }
    std::cout << "{\"checks\":" << purchaseChecks << ",\"failures\":" << purchaseFailures << ",\"railClip\":" << observedRailClip << ",\"railReserve\":" << observedRailReserve << ",\"reserveBefore\":" << observedReserveBefore << "}\n";
    return purchaseFailures ? 1 : 0;
}
