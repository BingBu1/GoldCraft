// SPDX-License-Identifier: GPL-3.0-or-later
// Actual SDK purchases: chamber ammunition must never become hidden reserve.
#include "../csol-human-kick-damage/world_fixture.hpp"
#include "../../native/csol/buy_menu.hpp"
#include "../../native/csol/server/buy_menu.h"
#include "../../native/csol/server/custom/gameplay_settings.h"
#include "../../native/csol/server/weapons/weapons.h"
#include "../../native/csol/server/weapons/weapon_service.h"
#include "../../native/csol/server/weapons/wpn_cannon.h"
#include "../../native/csol/server/weapons/wpn_sfsniper.cpp"
#include "../../native/csol/server/weapons/wpn_janus1.cpp"
#include "client.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace {
using namespace kick_world_test;
int purchaseChecks{}, purchaseFailures{}, debits{};
std::vector<std::string> arguments;

void Expect(bool condition, const char* name)
{
    ++purchaseChecks;
    if (!condition) { ++purchaseFailures; std::cerr << "FAIL " << name << '\n'; }
}

void Account(IReGameHook_CBasePlayer_AddAccount* chain, CBasePlayer* player,
    int amount, RewardType reason, bool track)
{
    if (amount < 0) ++debits;
    chain->callNext(player, amount, reason, track);
}

void Resources(std::map<std::string, std::string>& files)
{
    files["resource/item.csv"] += "495,sfsniper,sfsniper,Equipment,4,181\r\n598,janus1,janus1,Equipment,1,228\r\n";
    const char* file = std::getenv("CSOL_TEST_BUY_MENU");
    Require(file && *file, "set CSOL_TEST_BUY_MENU to the current menu JSON");
    std::ifstream input(file, std::ios::binary);
    Require(bool(input), "open actual menu JSON");
    const std::string menu{std::istreambuf_iterator<char>(input), {}};
    for (const auto& resource : csol::buy::Resources(csol::buy::ParsePresentation(menu)))
        files[resource] = "controlled menu media";
    files[csol::buy::PresentationResource] = menu;
    const auto serverRoot = std::filesystem::path(file).parent_path().parent_path().parent_path();
    std::ifstream cannon(serverRoot / "csol/weapons/cannon_damage.json", std::ios::binary);
    Require(bool(cannon), "open current cannon damage configuration for compatibility regression");
    files["csol/weapons/cannon_damage.json"] = {std::istreambuf_iterator<char>(cannon), {}};
}

void Command(CBasePlayer& player, std::initializer_list<std::string> command)
{
    arguments.assign(command);
    Require(CSOL_BuyMenuCommand(player.edict(), arguments.front().c_str()),
        "actual scenario menu command consumed");
}

void ChamberPurchases(CBasePlayer& player, CBasePlayerWeapon& weapon, int price)
{
    const int maximum = weapon.iMaxClip(), ammo = weapon.m_iPrimaryAmmoType;
    Require(ammo > 0 && ammo < MAX_AMMO_SLOTS && CSOL_ClipAmmo(&weapon),
        "real direct-chamber weapon and ammo index");
    for (const int clip : {0, maximum - 1, maximum})
    for (const int reserve : {0, maximum})
    for (const int money : {0, price - 1, price, 2 * price})
    {
        weapon.m_iClip = clip;
        player.m_rgAmmo[ammo] = reserve;
        player.m_iAccount = money;
        const int before = debits;
        const bool expected = clip < maximum && money >= price;
        const bool bought = BuyGunAmmo(&player, &weapon, false);
        if (bought != expected || weapon.m_iClip != clip + int(expected))
            std::cerr << "chamber purchase: id=" << weapon.m_iId << " clip=" << clip
                << " max=" << maximum << " carry=" << weapon.iMaxAmmo1() << " reserve=" << reserve
                << " money=" << money << " bought=" << bought << " now=" << weapon.m_iClip
                << " account=" << player.m_iAccount << '\n';
        Expect(bought == expected, "real BuyGunAmmo result for empty/partial/full and exact/insufficient funds");
        Expect(weapon.m_iClip == clip + int(expected), "one purchased round enters the chamber");
        Expect(player.m_rgAmmo[ammo] == reserve, "purchase never creates or consumes invisible reserve");
        Expect(player.m_iAccount == money - (expected ? price : 0) && debits == before + int(expected),
            "one successful purchase charges once; rejection charges nothing");
    }
}

void MenuPurchases(CBasePlayer& player, CBasePlayerWeapon& weapon,
    CBasePlayerWeapon& other, int item, int price, int& request)
{
    const int ammo = weapon.m_iPrimaryAmmoType, maximum = weapon.iMaxClip();
    Require(player.SwitchWeapon(&other), "buy ammunition for the inactive inventory slot");
    other.m_iClip = other.iMaxClip();
    const int otherClip = other.m_iClip;
    for (const int missing : {maximum, 1, 0})
    {
        weapon.m_iClip = maximum - missing;
        player.m_rgAmmo[ammo] = maximum; // Reproduce reserve poisoned by the old purchase path.
        player.m_iAccount = 16000;
        const int before = debits;
        const auto token = std::to_string(++request);
        Command(player, {"csol_buy_menu", token});
        Command(player, {"csol_buy", token, std::to_string(item)});
        if (weapon.m_iClip != maximum)
            std::cerr << "menu purchase: id=" << weapon.m_iId << " missing=" << missing
                << " clip=" << weapon.m_iClip << " account=" << player.m_iAccount << '\n';
        Expect(weapon.m_iClip == maximum && player.m_rgAmmo[ammo] == maximum,
            "actual B menu fills only the selected chamber despite legacy full reserve");
        Expect(player.m_iAccount == 16000 - missing * price && debits == before + missing,
            "actual B menu charges exactly the delivered rounds and stops at full");
        Expect(other.m_iClip == otherClip && player.m_pActiveItem == &other,
            "buying inactive-slot ammunition preserves the equipped weapon");
    }
    weapon.m_iClip = maximum - 1;
    player.m_iAccount = price - 1;
    const int before = debits;
    const auto token = std::to_string(++request);
    Command(player, {"csol_buy_menu", token});
    Command(player, {"csol_buy", token, std::to_string(item)});
    Expect(weapon.m_iClip == maximum - 1 && player.m_iAccount == price - 1 && debits == before,
        "actual B menu insufficient balance cannot grant ammunition or debit");
}

void Run()
{
    WorldFixture world(Resources);
    auto& player = world.Player();
    player.pev->flags = FL_CLIENT | FL_ONGROUND;
    player.m_iAutoWepSwitch = 1;
    g_engfuncs.pfnInfoKeyValue = [](char*, const char* key) -> char* {
        return const_cast<char*>(!std::strcmp(key, "csol_protocol") ||
            !std::strcmp(key, "csol_ammo_protocol") ? "1" : "");
    };
    g_engfuncs.pfnCanSkipPlayer = [](const edict_t*) { return 0; };
    g_engfuncs.pfnGetModelPtr = [](edict_t*) -> void* { return nullptr; };
    g_engfuncs.pfnMakeVectors = [](const float* angles) {
        AngleVectors(angles, gpGlobals->v_forward, gpGlobals->v_right, gpGlobals->v_up);
    };
    g_engfuncs.pfnCmd_Argc = [] { return int(arguments.size()); };
    g_engfuncs.pfnCmd_Argv = [](int index) -> const char* {
        return index >= 0 && index < int(arguments.size()) ? arguments[index].c_str() : "";
    };
    CSOL_InitWeapons();
    world.e.Set("csol_weapons", "1");
    CSOL_ResetWeaponRegistry();
    CSOL_PrecacheWeapons();
    Require(CSOL_SfsniperReady() && CSOL_Janus1Ready() && CSOL_CannonReady() && CSOL_PrecacheBuyMenu(),
        "actual weapon factories and shop precached");
    Require(CSOL_DeliverScenarioWeapon(&player, 181) && CSOL_DeliverScenarioWeapon(&player, 228),
        "deliver real primary and secondary weapons");
    auto* rail = dynamic_cast<CBasePlayerWeapon*>(player.m_rgpPlayerItems[PRIMARY_WEAPON_SLOT]);
    auto* janus = dynamic_cast<CBasePlayerWeapon*>(player.m_rgpPlayerItems[PISTOL_SLOT]);
    Require(rail && janus && CSOL_IsSfsniper(*rail) && CSOL_IsJanus1(*janus),
        "real typed inventory owns both weapons");
    player.m_signals.Signal(SIGNAL_BUY);
    player.m_signals.Update();
    Require(player.CanPlayerBuy(false), "native scenario buy gate accepts the actor");
    g_ReGameHookchains.m_CBasePlayer_AddAccount.registerHook(Account, 192);
    ChamberPurchases(player, *rail, 180);
    ChamberPurchases(player, *janus, 400);
    int request = 0;
    MenuPurchases(player, *rail, *janus, 2001, 180, request);
    MenuPurchases(player, *janus, *rail, 2002, 400, request);

    rail->m_iClip = 19; janus->m_iClip = 4; player.m_iAccount = 2000;
    player.m_signals.Update();
    Require(!player.CanPlayerBuy(false), "leave the native buy zone");
    Expect(!BuyAmmo(&player, PRIMARY_WEAPON_SLOT, false) && rail->m_iClip == 19 && player.m_iAccount == 2000,
        "normal buy-ammo keeps the existing buy-zone restriction");
    Command(player, {"csol_ammo_refill", "2000"});
    Expect(rail->m_iClip == 20 && janus->m_iClip == 5 && player.m_iAccount == 0,
        "existing portable all-ammo service still fills both chambers outside buy zones");
    player.m_signals.Signal(SIGNAL_BUY); player.m_signals.Update();

    Require(CSOL_DeliverScenarioWeapon(&player, 144), "deliver existing cannon through its actual factory");
    auto* cannon = dynamic_cast<CBasePlayerWeapon*>(player.m_rgpPlayerItems[PRIMARY_WEAPON_SLOT]);
    Require(cannon && cannon->m_iId == 144, "existing cannon owns the primary slot");
    ChamberPurchases(player, *cannon, 180);

    g_ReGameHookchains.m_CBasePlayer_AddAccount.unregisterHook(Account);
    Expect(!CSOL_RulesRejected(), "all chamber transactions keep scenario rules playable");
}

void OrdinaryResources(std::map<std::string, std::string>& files)
{
    Resources(files);
    std::string levels = "level,experience,unused,health,damage,speed,armor,ammo\r\n";
    for (int level = 0; level <= 100; ++level)
        levels += std::to_string(level) + ",100,0,1,1,1,1,1000\r\n";
    files["resource/ZBSVER2/ZBS_neededexp.cso"] = difficulty_test::Encrypt(levels);
}

void OrdinaryPurchases()
{
    WorldFixture world(OrdinaryResources);
    auto& player = world.Player();
    player.pev->flags = FL_CLIENT | FL_ONGROUND;
    g_engfuncs.pfnGetModelPtr = [](edict_t*) -> void* { return nullptr; };
    g_engfuncs.pfnCanSkipPlayer = [](const edict_t*) { return 0; };
    player.m_signals.Signal(SIGNAL_BUY); player.m_signals.Update();
    Require(player.CanPlayerBuy(false), "ordinary-weapon fixture has a valid purchase gate");
    UTIL_PrecacheOtherWeapon("weapon_m4a1");
    auto* stock = dynamic_cast<CBasePlayerWeapon*>(player.GiveNamedItemEx("weapon_m4a1"));
    Require(stock && stock->m_iId == WEAPON_M4A1, "ordinary firearm owns primary slot");
    const int ammo = stock->m_iPrimaryAmmoType;
    Require(ammo > 0 && ammo < MAX_AMMO_SLOTS, "ordinary firearm has registered ammunition");
    Require(stock->iMaxAmmo1() == 1000, "ordinary scenario fixture has explicit spare ammunition capacity");
    stock->m_iClip = 7; player.m_rgAmmo[ammo] = 0; player.m_iAccount = 1000;
    g_ReGameHookchains.m_CBasePlayer_AddAccount.registerHook(Account, 192);
    const int before = debits;
    const bool stockBought = BuyGunAmmo(&player, stock, false);
    if (!stockBought || player.m_rgAmmo[ammo] != 30 || player.m_iAccount != 940)
        std::cerr << "stock purchase: bought=" << stockBought << " ammo=" << ammo
            << " reserve=" << player.m_rgAmmo[ammo] << " account=" << player.m_iAccount
            << " canBuy=" << player.CanPlayerBuy(false) << " capacity=" << stock->iMaxAmmo1()
            << " canHave=" << g_pGameRules->CanHaveAmmo(&player, stock->pszAmmo1(), stock->iMaxAmmo1()) << '\n';
    Expect(stockBought && stock->m_iClip == 7 &&
        player.m_rgAmmo[ammo] == 30 && player.m_iAccount == 940 && debits == before + 1,
        "ordinary M4A1 still buys 30 reserve rounds for60 without reloading");
    player.m_rgAmmo[ammo] = stock->iMaxAmmo1();
    Expect(!BuyGunAmmo(&player, stock, false) && player.m_iAccount == 940,
        "ordinary full reserve rejects purchase without charging");
    g_ReGameHookchains.m_CBasePlayer_AddAccount.unregisterHook(Account);
    Expect(!CSOL_RulesRejected(), "ordinary transactions keep scenario rules playable");
}
}
int main()
{
    try { Run(); OrdinaryPurchases(); }
    catch (const std::exception& ex) { ++purchaseFailures; std::cerr << ex.what() << '\n'; }
    std::cout << "{\"checks\":" << purchaseChecks << ",\"failures\":" << purchaseFailures << "}\n";
    return purchaseFailures ? 1 : 0;
}
