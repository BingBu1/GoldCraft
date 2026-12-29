// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../runtime.hpp"
#include <usercmd.h>
#include <iosfwd>

namespace csol::client
{
void InitializeWeapons();
void ShutdownWeapons();
void ResetWeapons(bool forgetRegistration);
void WeaponVideoInit();
void PresentWeaponSwitch(const ref_params_t& params);
void PrepareScenarioHudSprites();
int AtAttackKnifeHudId();
int AtAttackFuel();
void ClearAtAttackFuel();
void WeaponDiagnostics(std::ostream& out);
float ViewmodelReloadRate(const cl_entity_t* entity);
int WeaponRedraw(float time, int intermission);
int ActiveWeaponHudId();
int WeaponFieldOfView();
bool ShouldHideWeaponViewmodel(const cl_entity_t* entity);
bool OwnsNativeSniperScope();
bool MachinegunStudioEvent(const mstudioevent_t* event,const cl_entity_t* entity);
void WeaponPostRunCmd(local_state_t* from, local_state_t* to, usercmd_t* cmd,
    int runFunctions, double time, unsigned int seed);
}
