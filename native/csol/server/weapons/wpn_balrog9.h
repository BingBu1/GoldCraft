// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
class CBasePlayerWeapon;
struct weapon_data_s;
struct CSOLBalrog9PurchaseState {int phase{},ordinal{},attackKind{};bool deployed{};};
void CSOL_PrecacheBalrog9();
bool CSOL_Balrog9Ready(int id);
bool CSOL_IsBalrog9(const CBasePlayerWeapon&);
int CSOL_Balrog9ItemId(const CBasePlayerWeapon&);
bool CSOL_Balrog9DeploymentComplete(const CBasePlayerWeapon&);
bool CSOL_SaveBalrog9Purchase(const CBasePlayerWeapon&,CSOLBalrog9PurchaseState&);
bool CSOL_RestoreBalrog9Purchase(CBasePlayerWeapon&,const CSOLBalrog9PurchaseState&);
void CSOL_PackBalrog9Weapon(const CBasePlayerWeapon*,weapon_data_s*);

bool CSOL_Balrog9MonsterMeleeParameters(const CBasePlayerWeapon&,std::array<float,7>&);
