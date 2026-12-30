// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "weapons.hpp"
struct tempent_s;
#include "../../weapons/weapon_slots.hpp"

namespace csol::client
{
void InitializeBeamgun();
void ResetBeamgun();
void BeamgunVideoInit();
void ReceiveBeamgunState(const WeaponCurrent& current);
// -1 leaves unrelated models alone. Charge textures use skin, never hands/body.
int BeamgunViewSkin(const cl_entity_t* entity);
void DrawBeamgunTracers();
// Bounded world effects shared by weapons with the original stretched,
// source-shaded laser and animated Studio materials.
void QueueWeaponBeam(model_t* sprite, const std::array<float,3>& start,
    const std::array<float,3>& end, float width, float life, float brightness, int fps);
void QueueLaserBeam(model_t* sprite, const std::array<float,3>& start,
    const std::array<float,3>& end, float width, bool local);
void ResetLaserBeams();
void RegisterWeaponEffect(tempent_s* entity);
unsigned BeamEffectIdentity(const cl_entity_t* entity);
void PruneBeamEffects();
bool PredictBeamgun(local_state_t* from, local_state_t* to, usercmd_t* command,
    int runFunctions, double time, unsigned seed);
void DrawBeamgunHUD(int hidden, int intermission, bool drawAmmo = true);
WeaponCurrent BeamgunHudState();
bool BeamgunSecondaryAmmoVisible(int hidden, int intermission);
void BeamgunDiagnostics(std::ostream& output);
void DrawBeamScope(int weapon, int width, int height, float ratio);
void ResetBeamScope();
}
