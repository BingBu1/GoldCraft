// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
class CBasePlayer;class CBasePlayerWeapon;struct weapon_data_s;struct CSOLGunPurchaseAdapter;
void CSOL_PrecacheJanus1();
bool CSOL_Janus1Ready();
bool CSOL_IsJanus1(const CBasePlayerWeapon&);
bool CSOL_Janus1DeploymentComplete(const CBasePlayerWeapon&);
void CSOL_PackJanus1Weapon(const CBasePlayerWeapon*,weapon_data_s*);
CSOLGunPurchaseAdapter CSOL_Janus1PurchaseAdapter();
bool CSOL_DeliverJanus1(CBasePlayer&);
