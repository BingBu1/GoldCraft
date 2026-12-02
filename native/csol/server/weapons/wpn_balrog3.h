// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

class CBasePlayer;
class CBasePlayerWeapon;
struct weapon_data_s;

void CSOL_PrecacheBalrog3();
bool CSOL_Balrog3Ready();
bool CSOL_IsBalrog3(const CBasePlayerWeapon& weapon);
bool CSOL_Balrog3DeploymentComplete(const CBasePlayerWeapon& weapon);
int CSOL_Balrog3ItemId(const CBasePlayerWeapon& weapon);
void CSOL_PackBalrog3Weapon(const CBasePlayerWeapon* weapon, weapon_data_s* data);
bool CSOL_DeliverBalrog3(CBasePlayer& player);
