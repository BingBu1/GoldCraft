// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../weapons/scenario_arms.hpp"
class CBasePlayer;
class CBasePlayerWeapon;
struct weapon_data_s;

void CSOL_PrecacheScenarioArms();
bool CSOL_SupplyResourcesReady() noexcept;
bool CSOL_ScenarioArmsReady() noexcept;
bool CSOL_ScenarioArmReady(int id) noexcept;
const csol::scenario_arms::Weapon* CSOL_ScenarioArm(const CBasePlayerWeapon& weapon) noexcept;
bool CSOL_GiveScenarioArm(CBasePlayer& player, int id, bool starting);
int CSOL_SvdGrenades(const CBasePlayerWeapon& weapon) noexcept;
bool CSOL_RestoreSvdGrenades(CBasePlayerWeapon& weapon, int count) noexcept;
bool CSOL_RefillSvdGrenades(CBasePlayerWeapon& weapon) noexcept;
void CSOL_PackScenarioArm(const CBasePlayerWeapon* weapon, weapon_data_s* data);
