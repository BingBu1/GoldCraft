// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

class CBasePlayerWeapon;

namespace csol::scenario::enchant
{
struct WeaponClass
{
    int hand{};     // None, primary, secondary.
    int category{}; // Config order: sniper, pistol, rifle, smg, mg, shotgun.
};
WeaponClass ClassifyScenarioEnchantWeapon(const CBasePlayerWeapon& weapon);
void MarkShot(const CBasePlayerWeapon& weapon) noexcept;
}

// Only the reload decision and transfer see this allowance. Never publish
// synthetic ammunition through AmmoX, inventory snapshots or dropped items.
bool CSOL_FreeReload(const CBasePlayerWeapon& weapon);
int CSOL_ReloadAvailable(const CBasePlayerWeapon& weapon, int reserve);
bool CSOL_HasReloadRoom(int clip, int capacity);
void CSOL_ResetEnchantShellReloads();
void CSOL_EnchantShellInserted(const CBasePlayerWeapon& weapon);
void CSOL_EnchantReloadStart(const CBasePlayerWeapon& weapon);
void CSOL_EnchantReloadEnd(CBasePlayerWeapon& weapon);
