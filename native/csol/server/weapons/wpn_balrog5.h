// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
class CBasePlayer;
class CBasePlayerWeapon;
struct weapon_data_s;
void CSOL_PrecacheBalrog5();
bool CSOL_Balrog5Ready();
bool CSOL_IsBalrog5(const CBasePlayerWeapon&);
bool CSOL_Balrog5DeploymentComplete(const CBasePlayerWeapon&);
int CSOL_Balrog5ItemId(const CBasePlayerWeapon&);
void CSOL_PackBalrog5Weapon(const CBasePlayerWeapon*, weapon_data_s*);
bool CSOL_DeliverBalrog5(CBasePlayer&, int id);
