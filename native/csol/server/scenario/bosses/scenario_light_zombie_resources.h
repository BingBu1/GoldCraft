// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../../../scenario/bosses/light_zombie.hpp"
#include <array>

// 109871C0 PrecacheOther(lightzb_bomb, lightzb_nukebomb, lightzb_blackhole)
// plus explode.wav (scenario_monster_models.cpp). lightzb_blackhole has no
// factory in MP; it is not created.
// Landing dust: global 122BBDB0 = PRECACHE_MODEL("models/concrete_gibs.mdl")
// (11551DFC), distinct from concretegibs.mdl (122BBDB4).
inline constexpr std::array<const char*, 1> CSOLLightZombieModels{"models/concrete_gibs.mdl"};
inline constexpr std::array<const char*, 1> CSOLLightZombieSounds{
    csol::scenario::light_zombie::BombExplodeSound};
inline constexpr std::array<const char*, 2> CSOLLightZombieEmitterSprites{
    csol::scenario::light_zombie::BombSprite, "sprites/smoke_ia.spr"};

// CBomb::Precache 10987180 and CNukeBomb::Precache 109871F0, in their order.
inline constexpr std::array<const char*, 1> CSOLLightZombieBombModels{
    "models/monster/lightzombieboss_bomb.mdl"};
inline constexpr std::array<const char*, 4> CSOLLightZombieBombSounds{
    "zombi/lightzombieboss/zombieboss_bomb/move.wav",
    "zombi/lightzombieboss/zombieboss_bomb/Throw1.wav",
    "zombi/lightzombieboss/zombieboss_bomb/Throw2.wav",
    "zombi/lightzombieboss/zombieboss_bomb/Throw3.wav"};
inline constexpr std::array<const char*, 2> CSOLLightZombieNukeModels{
    "models/monster/lightzombieboss_nukebomb.mdl",
    "models/monster/lightzombieboss_nukebombshadow.mdl"};
inline constexpr std::array<const char*, 1> CSOLLightZombieNukeSounds{
    "zombi/lightzombieboss/zombieboss_bomb/explode2.wav"};
