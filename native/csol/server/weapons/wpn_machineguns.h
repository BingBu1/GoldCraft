// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

class CBasePlayer;
class CBasePlayerWeapon;
struct weapon_data_s;
namespace csol::machineguns { struct Variant; }

const csol::machineguns::Variant* CSOL_MachinegunIdentity(const CBasePlayerWeapon& weapon) noexcept;
bool CSOL_MachinegunReady(int id) noexcept;
bool CSOL_DeliverMachinegun(CBasePlayer& player, int id);
void CSOL_PrecacheMachineguns();
void CSOL_PackMachinegunWeapon(const CBasePlayerWeapon* weapon, weapon_data_s* data);
