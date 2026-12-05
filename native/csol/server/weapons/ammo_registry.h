// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <vector>

class CBasePlayer;
struct AmmoInfo;

// CSOWpnList encodes a signed 16-bit type, with -1 for no ammunition.
constexpr int CSOL_MaxAmmoIndex = 32767;

int CSOL_AmmoSlotCount();
int CSOL_FindExtendedAmmo(const char* name);
void CSOL_RegisterAmmoName(int index, const char* name);
AmmoInfo* CSOL_AmmoInfo(int index);
void CSOL_ClearAmmoRegistry();
void CSOL_ClearExtendedAmmo(const CBasePlayer& player);

int* CSOL_AmmoSlot(CBasePlayer& player, int index);
int CSOL_AmmoCount(const CBasePlayer& player, int index);
void CSOL_SetAmmoCount(CBasePlayer& player, int index, int value);
std::vector<int> CSOL_AmmoSnapshot(const CBasePlayer& player);
