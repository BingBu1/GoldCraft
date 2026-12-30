// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../../../scenario/bosses/angra.hpp"
#include <array>

// MP 113B57B0, 113B5830, 113B5840, 113BB158 and 11394C30. Keep the
// downloaded dependency list identical to the worldspawn precache list.
inline constexpr char CSOLAngraQuake[] = "models/ef_quake.mdl";
inline constexpr char CSOLAngraBreath[] = "models/ef_poison03.mdl";
inline constexpr char CSOLAngraSmoke[] = "sprites/smoke_ia.spr";
inline constexpr char CSOLAngraSpit[] = "sprites/ef_smoke_poison.spr";
inline constexpr char CSOLAngraCloud[] = "sprites/ef_angrapoison.spr";
inline constexpr char CSOLAngraLandSound[] = "zombi/dione/appear2.wav";
inline constexpr char CSOLAngraSpitSound[] = "zombi/angra/angra_zbs_poison_spit.wav";
inline constexpr char CSOLAngraRocketSound[] = "monster/mortar.wav";
inline constexpr char CSOLAngraTrail[] = "sprites/smoke.spr";
inline constexpr char CSOLAngraExplosion[] = "sprites/event_bombexp2.spr";
inline constexpr char CSOLAngraImpactSound[] = "monster/mortarhit.wav";
inline constexpr std::array<const char*, 11> CSOLAngraAssets{
    CSOLAngraQuake, CSOLAngraSmoke, CSOLAngraSpit, CSOLAngraBreath,
    CSOLAngraCloud, "models/bg_angra_egg01.mdl", "models/shell_svdex.mdl",
    CSOLAngraTrail, CSOLAngraExplosion, "models/concretegibs.mdl", "models/concrete_gibs.mdl"};
inline constexpr std::array<const char*, 5> CSOLAngraSounds{
    CSOLAngraLandSound, "zombi/dione/zbs_poison_spit.wav", CSOLAngraSpitSound, CSOLAngraRocketSound, CSOLAngraImpactSound};
