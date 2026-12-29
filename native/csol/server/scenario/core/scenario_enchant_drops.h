// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

class CBasePlayer;

namespace csol::scenario::enchant
{
// Main-thread authority provided by the player/session owner. False rejects
// the pickup without consuming this player's share of the entity.
bool GrantCore(CBasePlayer& player);
void CoreDropped(CBasePlayer& player);
bool Enabled() noexcept;
float CoreSeconds();
int CoreLimit();
}
