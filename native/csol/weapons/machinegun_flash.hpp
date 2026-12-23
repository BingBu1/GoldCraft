// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <span>
#include <string_view>

namespace csol::machineguns
{
// Keep CSO's frame counts separate from the host's same-named sprites.
struct FlashSprite { const char* path; int frames; };
inline constexpr std::array<FlashSprite,2> Mg3Flashes{{
    {"sprites/csol/mg/muzzleflash2.spr",2},
    {"sprites/csol/mg/muzzleflash5.spr",4}
}};
inline constexpr std::array<FlashSprite,1> M134Flashes{{
    {"sprites/csol/mg/muzzleflash6.spr",3}
}};
constexpr std::span<const FlashSprite> FlashSprites(bool rotary)
{
    if (rotary) return M134Flashes;
    return Mg3Flashes;
}

struct FlashEvent { const FlashSprite* sprite{}; float scale{}; bool roll{}; };
// Original viewmodel event 5001, client 02A415B3 and HW 3785A310.
// MG3 emits two distinct events on the same frame. Keep both layers.
constexpr FlashEvent DecodeFlash(bool rotary, std::string_view option)
{
    if (rotary) return option == "136" ? FlashEvent{&M134Flashes[0],.3f,false} : FlashEvent{};
    if (option == "31") return {&Mg3Flashes[0],.3f,true};
    if (option == "21") return {&Mg3Flashes[0],.2f,true};
    if (option == "125") return {&Mg3Flashes[1],.2f,false};
    return {};
}
}
