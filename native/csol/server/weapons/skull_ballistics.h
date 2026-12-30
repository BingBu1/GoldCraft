// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../weapons/scenario_arms.hpp"

class CBasePlayer;
class Vector;

// Dedicated 556AZ path: the original MP bullet19 has different penetration
// parameters and continuation from stock 556MM. Ammo ownership stays on the
// weapon; this routine performs only the authoritative trace/damage work.
Vector CSOL_Fire556AZ(CBasePlayer& player, const Vector& source, const Vector& forward,
    float spread, int damage, float rangeModifier, unsigned seed);
// Bullet type supplies material penetration power; each weapon separately
// supplies the maximum trace count and distance (SKULL-5: 8, SKULL-7: 7).
Vector CSOL_Fire556AZ(CBasePlayer& player, const Vector& source, const Vector& forward,
    float spread, float distance, int penetration, int damage, float rangeModifier, unsigned seed);
// MP1141E6D0 bullet32 (mountgun) shares bullet19's switch case 1141E885
// (power45, distance8000) but not 1141F97E: after a non-brush hit it keeps
// int(double(hitDamage) * 0.75) instead of the float 0.9 continuation.
Vector CSOL_FireBullet32(CBasePlayer& player, const Vector& source, const Vector& forward,
    float spread, float distance, int penetration, int damage, float rangeModifier, unsigned seed);

void CSOL_FireSoulBullet(CBasePlayer& player, const Vector& source, const Vector& forward, int damage);

// MP bullet25 (762NatoBox): power35, distance4000, default entity continuation.
Vector CSOL_FireBullet25(CBasePlayer& player, const Vector& source, const Vector& forward,
    float spread, int damage, float rangeModifier, unsigned seed);

// MP 1141E6D0 cases 11 and 16 share the default non-brush continuation.
Vector CSOL_FireScenarioBullet(CBasePlayer& player, const Vector& source, const Vector& forward,
    float spread, int damage, unsigned seed, const csol::scenario_arms::Weapon& gun);
