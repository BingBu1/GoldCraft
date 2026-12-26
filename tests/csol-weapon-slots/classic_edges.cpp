// SPDX-License-Identifier: GPL-3.0-or-later
// Test-only boundaries for the classic, unaccelerated weapon HUD. All weapon
// modules, the inventory, message consumers and prediction chain are linked.
#include "client/runtime.hpp"
#include "client/hud_style.hpp"
#include "client/character_skill_effects.hpp"
#include "client/scenario/core/human_kick.hpp"
#include "client/scenario/core/maneuver_gear.hpp"
#include "client/weapons/weapon_inventory.hpp"
#include "image_codec.hpp"

namespace csol::client
{
engine_studio_api_t studio{};
int* hostTextureCache{};
bool EnsureGraphics() { return false; }
std::vector<std::byte> ReadResource(const char* name) { throw std::runtime_error(std::string("unexpected graphics read: ")+name); }
GLuint UploadImage(const Image&) { throw std::runtime_error("unexpected texture upload"); }

void BeginHudStyle(int, int) {}
void ConstrainHudStyle(bool, bool, bool) {}
void DrawHudStyle() {}
bool HudStyleVitalsVisible() { return false; }
bool HudStyleWeaponVisible() { return false; }
bool HudStyleMoneyVisible() { return false; }
hud_style::Vitals HudStyleVitalsState() { return {}; }
bool HudProportionalValue(int, int&) { return false; }
bool CharacterSkillInfiniteAmmoFor(int) { return false; }
bool DrawCharacterSkillInfiniteAmmo(int,int,int,int,int,int) { return false; }
bool ScenarioItemHudActive() { return false; } // No consumable HUD in this isolated classic fixture.
bool TryScenarioHealingSlot(int) { return false; }
bool TryActivateScenarioAbility() { return false; }
bool HumanKickActive() noexcept { return false; }
bool HumanKickWeaponPresentationAllowed(int, int) { return true; }
void HumanKickPredictionFinished(int, int, bool) {}
void ReconcileWeaponAnimation(int id, int, int sequence, int body, bool)
{
    if (WeaponPresentationAllowed(id) && engine.pfnWeaponAnim) engine.pfnWeaponAnim(sequence,body);
}
namespace maneuver { void WriteSnapshot(std::ostream&) {} }
void ResetHudStyle() {}
void ResetZeCounterHud() {}
void ResetMountWeapon() {}
void ResetSpray() {}
void ResetCharacterSkillEffects() {}
void ResetEliteVisuals() {}
void ResetHumanKick() {}
void ResetChallengePhase() {}
void ResetChallengeEnvironment() {}
void ResetMonsterStains() noexcept {}
void ResetCofMovementInput() {}
void ResetStandaloneMovementInput() {}
void ResetStaminaAudio() {}
void ResetStaminaHud() {}
void ResetScenarioRoundHud() {}
void ResetRenderSettings() {}
}
