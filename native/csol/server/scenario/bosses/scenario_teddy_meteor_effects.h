// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "scenario_teddy_meteor.h"

// Builds the concrete map-owned firework, damage and ground-reward consumer.
// Weapon grants are deferred by the human (2026-11-12); actual GiftTouch uses
// the firework/damage paths without admitting or invoking the reward branch.
std::shared_ptr<CSOLTeddyMeteorEffects> CSOL_CreateTeddyMeteorEffects(
    const std::shared_ptr<CCSOLScenarioRuntime>& runtime, csol::scenario::ConfigError& error);
