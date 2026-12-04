// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
class CBasePlayer;
class CBasePlayerWeapon;
struct weapon_data_s;
struct CSOLGunPurchaseAdapter;
void CSOL_PrecacheSfsniper();
bool CSOL_SfsniperReady();
bool CSOL_IsSfsniper(const CBasePlayerWeapon&);
bool CSOL_SfsniperDeploymentComplete(const CBasePlayerWeapon&);
void CSOL_PackSfsniperWeapon(const CBasePlayerWeapon*,weapon_data_s*);
CSOLGunPurchaseAdapter CSOL_SfsniperPurchaseAdapter();
bool CSOL_DeliverSfsniper(CBasePlayer&);
