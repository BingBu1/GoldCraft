// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <string_view>

namespace csol {
inline constexpr std::array Balrog3Resources{
    "models/v_balrog3.mdl", "models/p_balrog3.mdl", "models/w_balrog3.mdl",
    "models/v_balrog3b.mdl", "models/p_balrog3b.mdl", "models/w_balrog3b.mdl",
    "models/pshell.mdl", "sprites/balrog5stack.spr", "sprites/balrog5stack_blue.spr",
    "sprites/csol/640hud86.spr", "sprites/csol/640hud3_v2.spr",
    "events/balrog3.sc", "sprites/csol/weapon_balrog3_v1.txt",
    "sound/weapons/balrig3-1.wav", "sound/weapons/balrig3-2.wav"
};
inline constexpr std::string_view Balrog3HUD =
    "3\nweapon 640 csol/640hud86 0 90 170 45\nweapon_s 640 csol/640hud86 0 135 170 45\n"
    "ammo 640 csol/640hud3_v2 222 64 24 24\n";
}
