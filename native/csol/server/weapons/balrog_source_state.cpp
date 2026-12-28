// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "balrog_source_state.h"
#include "../scenario/core/game_rules_gate.h"
#include "../scenario/core/scenario_runtime.h"

std::optional<csol::balrog::PlayerConditions> CSOL_BalrogPlayerConditions()
{
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario() || !scope.Current() || !gpGlobals) return {};
    auto runtime = CSOL_ScenarioRuntimeForAccess(scope.EntityAccess().get());
    if (!runtime || runtime->Closing() || !runtime->RuleProfile() ||
        csol::scenario::OriginalServiceMode(*runtime->RuleProfile()) != 15 || !scope.Current()) return {};
    // MP114BD5D0..114BD6B9 forces settings+21D for mode15; spawn114EF24C
    // copies it to player+192D. Spawn114EF687 resets +2EB0 to -1. The
    // evidenced event4 producer114DC306 is restricted to modes11/13, which
    // this host profile does not implement. Do not infer those modes here.
    // Carry authoritative conditions through our weapon packet rather than
    // claiming the unknown original client+244C transport has been restored.
    return csol::balrog::PlayerConditions{-1.f > gpGlobals->time, true};
}
