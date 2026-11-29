// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <memory>
class CSOLScenarioEntityAccess;
void CSOL_PrecacheScp682(const std::shared_ptr<const CSOLScenarioEntityAccess>& access);
bool CSOL_Scp682Ready();
