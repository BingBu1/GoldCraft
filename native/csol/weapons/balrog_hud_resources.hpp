// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string_view>

namespace csol
{
struct BalrogHudCard
{
    const char* classname;
    const char* list;
    const char* atlas;
    const char* originalAtlas;
    const char* ammoAtlas;
    std::string_view rows;
};

// Each base/B pair uses identical rectangles in its two original descriptors.
inline constexpr char Balrog1AttachmentSprite[] = "sprites/flame_burn01.spr";

inline constexpr BalrogHudCard BalrogHudCards[]{
    {"weapon_balrog1", "sprites/csol/weapon_balrog1_v1.txt", "sprites/csol/640hud83.spr", "sprites/640hud83.spr",
     "sprites/csol/640hud4.spr",
     "3\nweapon 640 csol/640hud83 0 90 170 45\nweapon_s 640 csol/640hud83 0 135 170 45\nammo 640 csol/640hud4 38 232 24 24\n"},
    {"weapon_balrog5", "sprites/csol/weapon_balrog5_v1.txt", "sprites/csol/640hud78.spr", "sprites/640hud78.spr",
     "sprites/csol/640hud2.spr",
     "3\nweapon 640 csol/640hud78 0 0 170 45\nweapon_s 640 csol/640hud78 0 45 170 45\nammo 640 csol/640hud2 221 24 24 24\n"},
    {"weapon_balrog7", "sprites/csol/weapon_balrog7_v1.txt", "sprites/csol/640hud76.spr", "sprites/640hud76.spr",
     "sprites/csol/640hud2.spr",
     "3\nweapon 640 csol/640hud76 0 0 170 45\nweapon_s 640 csol/640hud76 0 45 170 45\nammo 640 csol/640hud2 145 231 24 24\n"},
    // knife_balrog9*.txt has a single card for both selection states.
    {"weapon_balrog9", "sprites/csol/weapon_balrog9_v1.txt", "sprites/csol/640hud75.spr", "sprites/640hud75.spr",
     nullptr,
     "2\nweapon 640 csol/640hud75 0 180 170 45\nweapon_s 640 csol/640hud75 0 180 170 45\n"},
};

inline constexpr const BalrogHudCard* FindBalrogHudCard(std::string_view stem)
{
    if (stem.ends_with('b')) stem.remove_suffix(1);
    for (const auto& card : BalrogHudCards)
        if (std::string_view(card.classname).substr(sizeof("weapon_") - 1) == stem) return &card;
    return nullptr;
}

inline constexpr const BalrogHudCard* BalrogHudForWeapon(std::string_view classname)
{
    constexpr std::string_view prefix = "weapon_";
    return classname.starts_with("weapon_balrog") ? FindBalrogHudCard(classname.substr(prefix.size())) : nullptr;
}
}
