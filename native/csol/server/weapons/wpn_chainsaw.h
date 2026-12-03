// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
class CBasePlayer;
class CBasePlayerWeapon;
struct weapon_data_s;
void CSOL_PrecacheChainsaw();
bool CSOL_ChainsawReady();
bool CSOL_IsChainsaw(const CBasePlayerWeapon&);
bool CSOL_ChainsawDeploymentComplete(const CBasePlayerWeapon&);
void CSOL_PackChainsawWeapon(const CBasePlayerWeapon*,weapon_data_s*);
struct CSOLGunPurchaseAdapter;
CSOLGunPurchaseAdapter CSOL_ChainsawPurchaseAdapter();
bool CSOL_DeliverChainsaw(CBasePlayer&);
