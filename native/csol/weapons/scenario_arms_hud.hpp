// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "scenario_arms.hpp"

namespace csol::scenario_arms
{
// Both HUD styles use the same source rectangles. Keep the small extension
// independent of the cached base catalog, including on an older map pack.
struct Card
{
    int id;
    const char* title;
    const char* normal;
    const char* selected;
    const char* primary;
    const char* secondary;
};
inline constexpr char RifleAmmo[] = "resource/csol/hud/arms1/rifle.tga";
inline constexpr Card Cards[]{
    {AK, "旋风AK", "resource/csol/hud/arms1/ak47l.tga", "resource/csol/hud/arms1/ak47l_s.tga", RifleAmmo, ""},
    {DualMP7, "双持MP7A1", "resource/csol/hud/arms1/mp7a1d.tga", "resource/csol/hud/arms1/mp7a1d_s.tga",
        "resource/csol/hud/arms1/mp7.tga", ""},
    {Svd, "英雄SVD", "resource/csol/hud/arms1/svdex.tga", "resource/csol/hud/arms1/svdex_s.tga",
        RifleAmmo, "resource/csol/hud/arms1/grenade.tga"},
    {WaterGun, "高压水冲", "resource/csol/hud/watergun/weapon.tga", "resource/csol/hud/watergun/selected.tga",
        "resource/csol/hud/watergun/ammo.tga", ""}
};
}
