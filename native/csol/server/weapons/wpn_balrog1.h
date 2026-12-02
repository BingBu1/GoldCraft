// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
class CBasePlayer;
class CBasePlayerWeapon;
struct weapon_data_s;
void CSOL_PrecacheBalrog1();
bool CSOL_Balrog1Ready();
bool CSOL_IsBalrog1(const CBasePlayerWeapon&);
bool CSOL_Balrog1DeploymentComplete(const CBasePlayerWeapon&);
int CSOL_Balrog1ItemId(const CBasePlayerWeapon&);
void CSOL_PackBalrog1Weapon(const CBasePlayerWeapon*,weapon_data_s*);
struct CSOLGunPurchaseAdapter;
CSOLGunPurchaseAdapter CSOL_Balrog1PurchaseAdapter(int id);
bool CSOL_DeliverBalrog1(CBasePlayer&,int id);

// The host supplies the actual recipient command-end clock from IGameClient.
void CSOL_PackBalrog1CommandClock(const CBasePlayerWeapon*,weapon_data_s*,double commandEnd);
