// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../weapons/balrog_guns.hpp"

class CBasePlayer;
class Vector;

// Host port of the common MP 1141E6D0 path used by all four Balrog firearms.
Vector CSOL_FireBalrogBullet(CBasePlayer& player, const Vector& source, const Vector& forward,
    float spread, float distance, int penetration, int damage, float rangeModifier,
    unsigned seed, csol::balrog::Bullet bullet, int consumed = 1);
