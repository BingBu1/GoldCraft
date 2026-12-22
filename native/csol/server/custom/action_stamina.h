// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../scenario/custom/stamina.hpp"
#include "../../scenario/custom/standalone_input.hpp"
#include <memory>
#include <string_view>

class CBasePlayer;
class CCSOLScenarioRuntime;
class CSOLScenarioEntityAccess;
namespace csol::scenario { struct ConfigError; }
enum class CSOLKickStaminaDebit { Applied, Duplicate, Declined, Retired };
bool CSOL_StandaloneSprinting(int slot);
// Bind the lethal action to its native life before a deferred death can run.
std::uint64_t CSOL_StaminaKillOwner(CBasePlayer& player);
void CSOL_RewardStaminaKill(CBasePlayer& player, std::uint64_t owner);
bool CSOL_PrecacheActionStamina(const std::shared_ptr<const CSOLScenarioEntityAccess>& access,
    csol::scenario::ConfigError& error);

// Actual PostThink admits/updates one owner. No weapon/sprint/Jump event is
// synthesized here. now is the authoritative engine float clock.
bool CSOL_TickActionStamina(const std::shared_ptr<CCSOLScenarioRuntime>& runtime,
    CBasePlayer& player, float now, csol::scenario::ConfigError& error, bool forceHud=false);
// Called only from the rules frame, before the gameplay manager. PostThink
// and accepted kick queries must not consume another displacement/recovery.
bool CSOL_TickStandaloneMovementFrame(const std::shared_ptr<CCSOLScenarioRuntime>& runtime,
    csol::scenario::ConfigError& error);
bool CSOL_ActionStaminaRunCommand(const std::shared_ptr<CCSOLScenarioRuntime>& runtime,
    CBasePlayer& player, bool requested, std::string_view life);
// Host transport proof only: no original mode or movement state is inferred
// from the broad weapon protocol or a client-controlled persisted userinfo key.
bool CSOL_ActionStaminaInputReady(const std::shared_ptr<CCSOLScenarioRuntime>& runtime,
    CBasePlayer& player, std::string_view life, std::string_view revision);
std::optional<float> CSOL_ActionStaminaRunSpeed(const std::shared_ptr<CCSOLScenarioRuntime>& runtime,
    CBasePlayer& player, float weaponSpeed);
bool CSOL_ActionStaminaCanKick(const std::shared_ptr<CCSOLScenarioRuntime>& runtime,
    CBasePlayer& player);
std::optional<csol::scenario::custom::StaminaView> CSOL_ActionStaminaView(
    const std::shared_ptr<CCSOLScenarioRuntime>& runtime, CBasePlayer& player);
// Called exactly after the real action is accepted. Tokens are strictly
// increasing within a player life; repeating the last token never debits twice.
CSOLKickStaminaDebit CSOL_TryDebitKickStamina(const std::shared_ptr<CCSOLScenarioRuntime>& runtime,
    CBasePlayer& player, std::uint64_t actionToken);
// Noon exposes available capacity to the original positive-amount gate while
// preserving the stored native balance. This is a read, never a refill.
bool CSOL_ReadGuestCofPushbackStamina(const std::shared_ptr<CCSOLScenarioRuntime>& runtime,
    CBasePlayer& player, float& amount, bool& infinite);
void CSOL_RetireActionStamina(CBasePlayer& player);
void CSOL_ResetActionStamina();
// Only an actual authoritative phase owner may call available=true. Raw JSON
// never manufactures elapsed time or capability. Missing/disabled time policy
// uses normal finite Night profile. A foreign/retired owner cannot publish.
bool CSOL_SetChallengeStaminaPhase(const std::shared_ptr<CCSOLScenarioRuntime>& runtime,
    csol::scenario::custom::Phase phase, bool available);
