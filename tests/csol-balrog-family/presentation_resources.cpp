// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/events.hpp"
#include "../../native/csol/weapons/weapon_hud_paths.hpp"
#include "../../native/csol/weapons/weapon_resources.hpp"
#include <iostream>
#include <sstream>

int main()
{
    int checks = 0, failures = 0;
    auto check = [&](bool passed, std::string_view message) {
        ++checks;
        if (!passed) { ++failures; std::cerr << message << '\n'; }
    };
    for (const char* model : {"models/v_balrog7.mdl", "models/v_balrog7b.mdl"})
    {
        const auto shot = csol::ParseSpriteEvent(5001, "#I3 S0.18 R2 F0 P30 T0.01 A1 L0 O0");
        check(shot && csol::StudioFlashResource(model, shot->Resource) == csol::Balrog7MuzzleFlash, model);
        check(csol::StudioFlashResource(model, 20) == "sprites/muzzleflash20.spr", model);
    }
    for (const char* model : {"models/v_ak47.mdl", "models/p_balrog7.mdl", "models/v_balrog11.mdl"})
        check(csol::StudioFlashResource(model, 3) == "sprites/muzzleflash3.spr", model);
    check(csol::WeaponResourceSource(csol::Balrog7MuzzleFlash) == "sprites/muzzleflash3.spr", "original flash lookup");
    for (const auto& card : csol::BalrogHudCards)
    {
        check(csol::WeaponHudList(card.classname) == card.list, card.classname);
        check(csol::WeaponHudList(std::string(card.classname) + "b") == card.list, card.classname);
        check(csol::WeaponResourceSource(card.atlas) == card.originalAtlas, card.atlas);
        std::istringstream list{std::string(csol::GeneratedWeaponResource(card.list))};
        int count = 0;
        list >> count;
        check(count == (card.ammoAtlas ? 3 : 2), card.list);
        for (const char* role : {"weapon", "weapon_s", "ammo"})
        {
            const bool ammo = std::string_view(role) == "ammo";
            if (ammo && !card.ammoAtlas) continue;
            std::string name, atlas;
            int res = 0, x = 0, y = 0, width = 0, height = 0;
            list >> name >> res >> atlas >> x >> y >> width >> height;
            check(bool(list) && res == 640 && name == role, card.list);
            check("sprites/" + atlas + ".spr" == (ammo ? card.ammoAtlas : card.atlas), card.list);
            check(x >= 0 && y >= 0 && width > 0 && height > 0 && x + width <= 256 && y + height <= 256, card.list);
        }
        std::string extra;
        check(!(list >> extra), card.list);
    }
    check(csol::WeaponHudList("weapon_ak47") == "sprites/weapon_ak47.txt", "stock HUD");
    check(csol::WeaponHudList("weapon_balrog11") == "sprites/csol/weapon_balrog11_v3.txt", "BALROG-11 HUD");
    check(!csol::BalrogHudForWeapon("weapon_balrog7bb"), "unregistered variant");
    std::cout << checks << " checks, " << failures << " failures\n";
    return failures ? 1 : 0;
}
