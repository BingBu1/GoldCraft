// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Exercise the shop with real inventory, account and deploy callbacks.
#include "../csol-human-kick-damage/world_fixture.hpp"
#include "../csol-oberon-chain/resources.hpp"
#include "../../native/csol/buy_menu.hpp"
#include "../../native/csol/server/buy_menu.h"
#include "../../native/csol/server/weapons/weapons.h"
#include "../../native/csol/server/weapons/weapon_service.h"
#include "../../native/csol/server/weapons/weapon_slots.h"
#include "client.h"
#include <cstdlib>
#include <fstream>
#include <iterator>

namespace direct_test
{
using namespace kick_world_test;
inline int purchaseChecks{}, purchaseFailures{}, rejects{}, rejectedId{};
inline std::vector<int> charges;
inline std::array<std::string, 3> args;
inline int argc{}, token{};

inline void Account(IReGameHook_CBasePlayer_AddAccount* chain, CBasePlayer* player, int amount,
                    RewardType reason, bool track)
{
    if (amount < 0) charges.push_back(-amount);
    chain->callNext(player, amount, reason, track);
}

inline void Expect(bool condition, const char* name)
{
    ++purchaseChecks;
    if (!condition)
    {
        ++purchaseFailures;
        std::cerr << "FAIL " << name << '\n';
    }
}

inline BOOL Deploy(IReGameHook_CBasePlayerWeapon_DefaultDeploy* chain, CBasePlayerWeapon* weapon,
                   char* view, char* player, int anim, char* extension, int skip)
{
    if (weapon->m_iId == rejectedId)
    {
        ++rejects;
        return FALSE;
    }
    return chain->callNext(weapon, view, player, anim, extension, skip);
}

inline void PrepareShop(std::map<std::string, std::string>& files)
{
    const auto normal = oberon_chain::BaseResources();
    for (auto* path : {"maps/ZBS_Difficulty_Default.cso", "maps/ZBS.json"})
        files[path] = normal.at(path);
    Engine::self->Set("csol_scenario_difficulty", "2");
    const char* file = std::getenv("CSOL_TEST_BUY_MENU");
    Require(file && *file, "provide the base buy-menu JSON");
    std::ifstream input(file, std::ios::binary);
    Require(bool(input), "open base buy-menu resource");
    const std::string menu{std::istreambuf_iterator<char>(input), {}};
    for (const auto& resource : csol::buy::Resources(csol::buy::ParsePresentation(menu)))
        files[resource] = "controlled menu media";
    files[csol::buy::PresentationResource] = menu;
}

inline CBasePlayerWeapon* Slot(CBasePlayer& player, int slot)
{
    return dynamic_cast<CBasePlayerWeapon*>(player.m_rgpPlayerItems[slot]);
}

inline void Buy(CBasePlayer& player, int id)
{
    args = {"csol_buy_menu", std::to_string(++token), ""};
    argc = 2;
    Require(CSOL_BuyMenuCommand(player.edict(), args[0].c_str()), "catalog request");
    args[0] = "csol_buy";
    args[2] = std::to_string(id);
    argc = 3;
    Require(CSOL_BuyMenuCommand(player.edict(), args[0].c_str()), "direct purchase request");
}

inline void Exercise(WorldFixture& world, int primary, int secondary, int primaryCost, int secondaryCost)
{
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
    g_engfuncs.pfnCmd_Argc = [] { return argc; };
    g_engfuncs.pfnCmd_Argv = [](int index) -> const char* {
        return index >= 0 && index < argc ? args[index].c_str() : "";
    };
    WeaponInfoReset();
    CSOL_InitWeapons();
    world.e.Set("csol_weapons", "1");
    CSOL_ResetWeaponRegistry();
    CSOL_PrecacheWeapons();
    Require(world.session->Difficulty().SelectedRow() == csol::buy::NormalDifficulty &&
        CSOL_PrecacheBuyMenu() && CSOL_ScenarioCanBuy(), "shop is ready on the normal difficulty row");
    Require(CSOL_CanDeliverScenarioWeapon(&player, primary) && CSOL_CanDeliverScenarioWeapon(&player, secondary),
        "both requested weapons have real factories and satisfy delivery requirements");
    Require(!player.CanPlayerBuy(false), "buyer begins outside the stock buy zone");
    const auto oldPrimary = Slot(player, PRIMARY_WEAPON_SLOT), oldSidearm = Slot(player, PISTOL_SLOT);
    player.m_iAccount = 16000;
    g_ReGameHookchains.m_CBasePlayer_AddAccount.registerHook(Account, 192);
    Buy(player, primary);
    Expect(player.m_iAccount == 16000 && charges.empty() && Slot(player, PRIMARY_WEAPON_SLOT) == oldPrimary,
        "a direct purchase outside the zone is refused");
    player.m_signals.Signal(SIGNAL_BUY);
    player.m_signals.Update();
    Require(player.CanPlayerBuy(false), "real buy signal admits the test player");
    player.m_iAccount = primaryCost - 1;
    Buy(player, primary);
    Expect(player.m_iAccount == primaryCost - 1 && charges.empty() &&
        Slot(player, PRIMARY_WEAPON_SLOT) == oldPrimary && Slot(player, PISTOL_SLOT) == oldSidearm,
        "insufficient funds preserve both slots");
    player.m_iAccount = 16000;
    Buy(player, secondary);
    auto* pistol = Slot(player, PISTOL_SLOT);
    const int paidBalance = 16000 - secondaryCost;
    Require(pistol && pistol->m_iId == secondary && charges == std::vector<int>{secondaryCost} &&
        player.m_iAccount == paidBalance, "separate pistol purchase debits only the pistol price");
    const auto previousActive = player.m_pActiveItem;
    const int pistolClip = pistol->m_iClip;
    rejectedId = primary;
    g_ReGameHookchains.m_CBasePlayerWeapon_DefaultDeploy.registerHook(Deploy, 192);
    Buy(player, primary);
    g_ReGameHookchains.m_CBasePlayerWeapon_DefaultDeploy.unregisterHook(Deploy);
    rejectedId = 0;
    Expect(rejects > 0 && charges == std::vector<int>{secondaryCost, primaryCost},
        "primary debit reaches the rejected real deployment");
    Expect(player.m_iAccount == paidBalance && Slot(player, PRIMARY_WEAPON_SLOT) == oldPrimary &&
        Slot(player, PISTOL_SLOT) == pistol && player.m_pActiveItem == previousActive && pistol->m_iClip == pistolClip,
        "deployment failure refunds the primary and preserves the purchased sidearm");
    Buy(player, primary);
    auto* main = Slot(player, PRIMARY_WEAPON_SLOT);
    Require(main && main->m_iId == primary && main->m_pPlayer == &player && main->pev->owner == player.edict() &&
        !main->m_pNext && main == player.m_pActiveItem, "actual primary deployed after retry");
    const auto balance = paidBalance - primaryCost;
    Expect(player.m_iAccount == balance && charges == std::vector<int>{secondaryCost, primaryCost, primaryCost},
        "one net charge per independently purchased weapon");
    Expect(Slot(player, PISTOL_SLOT) == pistol && !pistol->m_pNext && pistol->m_pPlayer == &player &&
        pistol->pev->owner == player.edict() && pistol->m_iClip == pistolClip,
        "primary delivery preserves the same owned sidearm");
    Buy(player, primary);
    Buy(player, secondary);
    Expect(player.m_iAccount == balance && charges.size() == 3 && Slot(player, PRIMARY_WEAPON_SLOT) == main &&
        Slot(player, PISTOL_SLOT) == pistol, "neither owned weapon can be charged or replaced again");
    g_ReGameHookchains.m_CBasePlayer_AddAccount.unregisterHook(Account);
    Expect(!CSOL_RulesRejected(), "map remains playable after the transactions");
}
}
