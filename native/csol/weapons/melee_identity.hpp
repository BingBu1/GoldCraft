// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "melee_attacks.hpp"
#include "balrog9_state.hpp"

namespace csol::melee {
// Reserved bridge identities, not original CSO weapon IDs. CSO uses weapon
// 29 with knifeType 16/10; distinct bridge entities share the native knife slot.
inline constexpr int DragonSwordId = 1022;
inline constexpr int SkullAxeId = 1023;
inline constexpr int DragonSwordItemId = 483;
inline constexpr int SkullAxeItemId = 363;
inline constexpr char EffectMessage[] = "CSOMelee";
inline constexpr int EffectBytes = 9;
constexpr bool IsWeapon(int id) { return id == DragonSwordId || id == SkullAxeId; }
// Includes separately restored native-knife strategies without feeding them
// into the older two-variant resource selector below.
constexpr bool IsInventoryWeapon(int id)
{ return IsWeapon(id) || balrog::knife9::Find(id); }
constexpr int SelectionInGameId(int item)
{
    switch(item) {
    case 161:return 4000;case DragonSwordItemId:return 4016;case SkullAxeItemId:return 4010;
    case 504:return 4017;case 689:return 4029;default:return 0;
    }
}
constexpr Variant WeaponVariant(int id)
{ return id == DragonSwordId ? Variant::DragonSword : Variant::SkullAxe; }
constexpr int WeaponId(Variant variant)
{ return variant == Variant::DragonSword ? DragonSwordId : SkullAxeId; }
}
