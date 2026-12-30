// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "weapons.hpp"
#include "../../weapons/weapon_slots.hpp"

namespace csol::client {
void InitializeMountgun();
void ResetMountgun();
void ReceiveMountgunState(const WeaponCurrent& current);
bool PredictMountgun(local_state_t* from, local_state_t* to, usercmd_t* command,
    int runFunctions, double time, unsigned seed);
int MountgunPredictedAmmo();
int MountgunPredictedReserve();
bool MountgunCrosshairShot();
void MountgunDiagnostics(std::ostream& output);
}
