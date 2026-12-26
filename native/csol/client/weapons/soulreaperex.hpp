// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "weapons.hpp"

namespace csol::client
{
int SoulViewSkin(const cl_entity_t* entity);
void SoulFrame();
struct SoulHud
{
    int jade{};
    float orb{-1}, avoid{-1}, loop{-1};
};
void PrepareSoulHud(std::span<model_t* const> effects);
void ReleaseSoulHud();
void DrawSoulHud(const SoulHud& state, int width, int height);
}
