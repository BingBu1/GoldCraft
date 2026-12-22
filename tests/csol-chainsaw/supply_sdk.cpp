// SPDX-License-Identifier: GPL-3.0-or-later
#include "../csol-rebuy/direct_inventory.hpp"
#include "../../native/csol/server/weapons/wpn_chainsaw.h"
#include "../../native/csol/server/weapons/wpn_balrog1.h"

namespace {
using namespace direct_test;

void PrepareResources(std::map<std::string, std::string>& files)
{
    files["resource/item.csv"] += "518,chainsaw,chainsaw,Equipment,8,193\r\n517,balrog1,balrog1,Equipment,1,191\r\n";
    PrepareShop(files);
}

void Run()
{
    WorldFixture world(PrepareResources);
    auto& player = world.Player();
    std::array<int, MAX_AMMO_SLOTS> ammoBefore{};
    std::copy_n(player.m_rgAmmo, MAX_AMMO_SLOTS, ammoBefore.begin());
    Exercise(world, 193, 191, 5750, 1500);
    auto* saw = Slot(player, PRIMARY_WEAPON_SLOT);
    auto* pistol = Slot(player, PISTOL_SLOT);
    Require(saw && pistol, "both actual guns are still carried");
    Expect(CSOL_IsChainsaw(*saw) && player.m_pActiveItem == saw &&
        CSOL_ChainsawDeploymentComplete(*saw), "actual chainsaw deployed in the primary slot");
    Expect(CSOL_IsBalrog1(*pistol) && pistol->m_iId == 191, "actual Balrog-1 in the pistol slot");
    Require(saw->m_iPrimaryAmmoType > 0 && saw->m_iPrimaryAmmoType < MAX_AMMO_SLOTS, "valid fuel index");
    Expect(saw->m_iClip == 200 && player.m_rgAmmo[saw->m_iPrimaryAmmoType] == ammoBefore[saw->m_iPrimaryAmmoType],
        "standard purchase loads the tank and preserves reserve fuel");
    Require(pistol->m_iPrimaryAmmoType > 0 && pistol->m_iPrimaryAmmoType < MAX_AMMO_SLOTS, "valid pistol ammo index");
    Expect(pistol->m_iClip == pistol->iMaxClip() &&
        player.m_rgAmmo[pistol->m_iPrimaryAmmoType] == ammoBefore[pistol->m_iPrimaryAmmoType],
        "direct sidearm purchase loads the magazine and preserves the reserve");
}
}
int main()
{
    using namespace direct_test;
    try { Run(); }
    catch (const std::exception& ex) { ++purchaseFailures; std::cerr << ex.what() << '\n'; }
    purchaseFailures += sdk_test::failures;
    std::cout << "{\"checks\":" << purchaseChecks << ",\"failures\":" << purchaseFailures << "}\n";
    return purchaseFailures ? 1 : 0;
}
