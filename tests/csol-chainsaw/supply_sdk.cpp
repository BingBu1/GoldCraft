// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the normal portable shop command and both native inventory slots.
#include "../csol-human-kick-damage/world_fixture.hpp"
#include "../../native/csol/buy_menu.hpp"
#include "../../native/csol/server/buy_menu.h"
#include "../../native/csol/server/custom/gameplay_settings.h"
#include "../../native/csol/server/weapons/weapons.h"
#include "../../native/csol/server/weapons/weapon_service.h"
#include "../../native/csol/server/weapons/wpn_balrog1.h"
#include "../../native/csol/server/weapons/wpn_chainsaw.h"
#include <cstdlib>
#include <fstream>
#include <iterator>

namespace {
using namespace kick_world_test;
int purchaseChecks{}, purchaseFailures{}, rejects{};
bool rejectSaw{};
int charges{};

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
    if (rejectSaw && CSOL_IsChainsaw(*weapon)) {
        ++rejects;
        return FALSE;
    }
    return chain->callNext(weapon, view, player, anim, extension, skip);
}

void PrepareResources(std::map<std::string, std::string>& files)
{
    files["resource/item.csv"] += "518,chainsaw,chainsaw,Equipment,8,193\r\n517,balrog1,balrog1,Equipment,1,191\r\n";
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
    Require(CSOL_ChainsawReady() && CSOL_Balrog1Ready(), "both native weapon factories precached");
    Require(CSOL_PrecacheBuyMenu() && CSOL_ScenarioCanBuy(), "actual portable shop ready");
    const auto prices = CSOL_ReadBlindBoxPrices();
    Require(prices && (*prices)[2] == 16000, "read current box price from gameplay settings");

    namespace custom = csol::scenario::custom;
    auto snapshot = CSOL_CustomSettings();
    Require(bool(snapshot), "store published the shop settings");
    custom::Draft pool(*snapshot);
    custom::Error error;
    const std::array<custom::BlindBoxEntry, 2> rewards{{{"chainsaw", 1}, {"balrog1", 1}}};
    Require(pool.SetPool(custom::BlindBox::Csol, rewards, error) && pool.Finish(snapshot, error),
        "configure the deterministic two-slot supply pool");
    CSOL_PrepareBlindBoxPools(*snapshot);
    Require(CSOL_CanDeliverScenarioWeapon(&player, 193) && CSOL_CanDeliverScenarioWeapon(&player, 191),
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
    Expect(rejects > 0, "chainsaw reaches actual Deploy after the pistol");
    Expect(player.m_iAccount == 32000 && slot(PRIMARY_WEAPON_SLOT) == oldPrimary &&
        slot(PISTOL_SLOT) == oldPistol && player.m_pActiveItem == oldActive,
        "failed primary deploy refunds the charge and rolls back the secondary");

    open();
    auto* saw = slot(PRIMARY_WEAPON_SLOT);
    auto* pistol = slot(PISTOL_SLOT);
    Expect(charges == 2 && player.m_iAccount == 16000, "charge the quoted 16000 once");
    Expect(owned(saw) && CSOL_IsChainsaw(*saw) && player.m_pActiveItem == saw &&
        CSOL_ChainsawDeploymentComplete(*saw), "actual chainsaw deployed in the primary slot");
    Expect(owned(pistol) && CSOL_IsBalrog1(*pistol) && pistol->m_iId == 191, "actual Balrog-1 in the pistol slot");
    Expect(full(saw) && saw->m_iClip == 200, "fuel and reserve filled to the chainsaw's limits");
    Expect(full(pistol), "pistol magazine and reserve filled");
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
    std::cout << "{\"checks\":" << purchaseChecks << ",\"failures\":" << purchaseFailures << "}\n";
    return purchaseFailures ? 1 : 0;
}
