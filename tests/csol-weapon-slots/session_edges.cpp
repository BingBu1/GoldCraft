// SPDX-License-Identifier: GPL-3.0-or-later
// Non-weapon UI owners are outside the session/weapon persistence contract.
namespace csol::client
{
unsigned ammoEnchantResets{};
void ResetAmmoEnchant() noexcept { ++ammoEnchantResets; }
void ResetGuestCof(){}
void ResetDamageDisplay(){}
void ResetWallStatus(){}
void ResetBuyMenu(){}
void ResetScenarioKill(){}
void ResetScenarioMapVote(){}
void ResetSirenWave(){}
void ResetScenarioEffects(){}
void ResetScenarioSmoke(){}
void ResetScenarioUpgrades(){}
void ResetScenarioAbilities(){}
void ResetBossHealth(){}
void ResetScenarioRespawnUi(){}
void ResetPlayerClips(){}
void ResetBodyStains() noexcept {}
}
