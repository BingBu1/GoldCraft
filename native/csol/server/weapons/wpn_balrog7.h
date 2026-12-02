// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
class CBasePlayer;
class CBasePlayerWeapon;
struct weapon_data_s;
void CSOL_PrecacheBalrog7();
bool CSOL_Balrog7Ready();
bool CSOL_IsBalrog7(const CBasePlayerWeapon&);
bool CSOL_Balrog7DeploymentComplete(const CBasePlayerWeapon&);
int CSOL_Balrog7ItemId(const CBasePlayerWeapon&);
void CSOL_PackBalrog7Weapon(const CBasePlayerWeapon*, weapon_data_s*);
bool CSOL_DeliverBalrog7(CBasePlayer&, int id);
