// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "weapons.hpp"
namespace csol::client
{
void InitializeCofPrediction();
void ResetCofPrediction();
void CofWeaponChanged(int id);
bool PredictGuestCof(local_state_t*, local_state_t*, usercmd_t*, int, double, unsigned);
void CofPredictionDiagnostics(std::ostream&);
}
