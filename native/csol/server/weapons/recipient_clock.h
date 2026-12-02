// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

struct edict_s;

// Acquire the engine function once for this map. It selects its current
// outgoing packet recipient each time GetWeaponData is called.
void CSOL_ActivateRecipientClock();
void CSOL_DeactivateRecipientClock();
bool CSOL_ReadRecipientCommandEnd(const edict_s* recipient, double& commandEnd);
