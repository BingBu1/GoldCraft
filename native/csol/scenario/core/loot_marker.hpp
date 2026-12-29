// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace csol::scenario::loot_marker
{
inline constexpr char BoxModel[] = "models/dropitem.mdl";
inline constexpr char Sprite[] = "sprites/zbt_supplybox.spr";

// Recipient-specific bit in the ordinary entity delta. The player delta
// independently uses this bit for the lantern.
inline constexpr int OwnerBit = 1 << 1;
}
