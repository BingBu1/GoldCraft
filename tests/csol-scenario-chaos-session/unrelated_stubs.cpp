// SPDX-License-Identifier: GPL-3.0-or-later
// Link-only symbols for trigger_clearpoint, sharing scenario_trigger.cpp with
// the tested zbstrigger. Every invocation aborts: no Rules or breakable behavior
// is substituted into the Map test's executed path.
#include "precompiled.h"
#include "../../native/csol/server/scenario/core/game_rules_gate.h"
#include "../../native/csol/server/scenario/core/scenario_breakable_guard.h"
#include <cstdlib>
#include <iostream>
namespace
{
[[noreturn]] void Unrelated(const char* name)
{ std::cerr << "UNEXPECTED UNRELATED CLEARPOINT: " << name << '\n'; std::abort(); }
}
CSOLScenarioSdkScope::CSOLScenarioSdkScope() { Unrelated("SdkScope"); }
CSOLScenarioSdkScope::~CSOLScenarioSdkScope() { Unrelated("~SdkScope"); }
bool CSOLScenarioSdkScope::Current() const { Unrelated("SdkScope::Current"); }
CSOLBreakableScope::CSOLBreakableScope(Guard, bool, bool) { Unrelated("BreakableScope"); }
CSOLBreakableScope::~CSOLBreakableScope() { Unrelated("~BreakableScope"); }
bool CSOLBreakableScope::Current(const CBaseEntity*) { Unrelated("BreakableScope::Current"); }
void CBaseTrigger::InitTrigger() { Unrelated("InitTrigger"); }
void CBaseTrigger::KeyValue(KeyValueData*) { Unrelated("Trigger::KeyValue"); }
void CBaseTrigger::ActivateMultiTrigger(CBaseEntity*) { Unrelated("ActivateMultiTrigger"); }
