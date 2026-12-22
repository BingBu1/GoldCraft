// SPDX-License-Identifier: GPL-3.0-or-later
#include "../csol-rebuy/direct_inventory.hpp"
#include "../../native/csol/server/weapons/wpn_sfsniper.h"
#include "../../native/csol/server/weapons/wpn_balrog1.h"

namespace {
using namespace direct_test;
int observedRailClip{}, observedRailReserve{}, observedReserveBefore{};

void PrepareResources(std::map<std::string, std::string>& files)
{
    files["resource/item.csv"] += "495,sfsniper,sfsniper,Equipment,4,181\r\n517,balrog1,balrog1,Equipment,1,191\r\n";
    PrepareShop(files);
}

void Run()
{
    WorldFixture world(PrepareResources);
    auto& player = world.Player();
    std::array<int, MAX_AMMO_SLOTS> ammoBefore{};
    std::copy_n(player.m_rgAmmo, MAX_AMMO_SLOTS, ammoBefore.begin());
    Exercise(world, 181, 191, 6500, 1500);
    auto* saw = Slot(player, PRIMARY_WEAPON_SLOT);
    auto* pistol = Slot(player, PISTOL_SLOT);
    Require(saw && pistol, "both actual guns are still carried");
    Expect(CSOL_IsSfsniper(*saw) && player.m_pActiveItem == saw &&
        CSOL_SfsniperDeploymentComplete(*saw), "actual sfsniper deployed in the primary slot");
    Expect(CSOL_IsBalrog1(*pistol) && pistol->m_iId == 191, "actual Balrog-1 in the pistol slot");
    Require(saw&&saw->m_iPrimaryAmmoType>0&&saw->m_iPrimaryAmmoType<MAX_AMMO_SLOTS,"actual railbeam ammo index");
    observedRailClip=saw->m_iClip;observedRailReserve=player.m_rgAmmo[saw->m_iPrimaryAmmoType];
    observedReserveBefore=ammoBefore[saw->m_iPrimaryAmmoType];
    Expect(observedRailClip==20&&observedRailReserve==observedReserveBefore,
        "direct purchase loads 20 rounds and leaves the reserve unchanged");
    Require(pistol->m_iPrimaryAmmoType > 0 && pistol->m_iPrimaryAmmoType < MAX_AMMO_SLOTS, "valid pistol ammo index");
    Expect(pistol->m_iClip == pistol->iMaxClip() &&
        player.m_rgAmmo[pistol->m_iPrimaryAmmoType] == ammoBefore[pistol->m_iPrimaryAmmoType],
        "direct sidearm purchase loads the magazine and preserves the reserve");
    const auto* entry=csol::buy::Find(181);
    Expect(entry&&entry->source==csol::buy::WeaponSource::Csol&&entry->category==4,
        "actual catalog retains the Scenario sniper category");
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
}
}
int main()
{
    using namespace direct_test;
    try { Run(); }
    catch (const std::exception& ex) { ++purchaseFailures; std::cerr << ex.what() << '\n'; }
    purchaseFailures += sdk_test::failures;
    std::cout << "{\"checks\":" << purchaseChecks << ",\"failures\":" << purchaseFailures << ",\"railClip\":" << observedRailClip << ",\"railReserve\":" << observedRailReserve << ",\"reserveBefore\":" << observedReserveBefore << "}\n";
    return purchaseFailures ? 1 : 0;
}
