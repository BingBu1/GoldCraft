// SPDX-License-Identifier: GPL-3.0-or-later
// Both isolated HUD consumers link the real session and road supply modules.
// Observe the other session owners without creating a renderer or a map.
#include "../../native/csol/client/runtime.hpp"

namespace fixture
{
unsigned sessionBegins{}, sessionEnds{};
}
namespace csol::client
{
ref_params_t view{};
void ResetGuestCof() { ++fixture::sessionBegins; }
void ResetWeapons(bool) {}
void ResetHudStyle() {}
void ResetCamera() {}
void ResetProjectiles() {}
void ResetCharacters() {}
void ResetWallStatus() {}
void ResetZeCounterHud() {}
void ResetMountWeapon() {}
void ResetBuyMenu() {}
void ResetScenarioMapVote() {}
void ResetSpray() {}
void ResetScenarioKill() {}
void ResetScenarioEffects() {}
void ResetCharacterSkillEffects() {}
void ResetScenarioSmoke() {}
void ResetEliteVisuals() {}
void ResetScenarioUpgrades() {}
void ResetScenarioAbilities() {}
void ResetHumanKick() {}
void ResetChallengePhase() {}
void ResetChallengeEnvironment() {}
void ResetBodyStains() noexcept {}
void ResetMonsterStains() noexcept {}
void ResetCofMovementInput() {}
void ResetStandaloneMovementInput() {}
void ResetStaminaAudio() {}
void ResetStaminaHud() {}
void ResetSirenWave() {}
void ResetBossHealth() {}
void ResetScenarioRoundHud() {}
void ResetScenarioRespawnUi() {}
void ResetPlayerClips() {}
void ResetRenderSettings() { ++fixture::sessionEnds; }
}
