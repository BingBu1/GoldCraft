// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
namespace csol::scenario::enchant::stage_files
{
inline constexpr const char* SpritePaths[] = {
    "sprites/goldcraft/ench/e01.spr", // Arc
    "sprites/goldcraft/ench/e02.spr", // Frost
    "sprites/goldcraft/ench/e03.spr", // Acid
    "sprites/goldcraft/ench/e04.spr", // Blast
    "sprites/goldcraft/ench/e05.spr", // Singularity
    "sprites/goldcraft/ench/e06.spr", // Refund
    "sprites/goldcraft/ench/e07.spr", // Fury
    "sprites/goldcraft/ench/e08.spr", // Pact
    "sprites/goldcraft/ench/e09.spr", // Fire
    "sprites/goldcraft/ench/e10.spr", // Plague
    "sprites/goldcraft/ench/e11.spr", // Holy
    "sprites/goldcraft/ench/e12.spr", // Gold
    "sprites/goldcraft/ench/e13.spr", // Nano
    "sprites/goldcraft/ench/e14.spr", // Lock
    "sprites/goldcraft/ench/e15.spr", // Shock
    "sprites/goldcraft/ench/e16.spr", // Bounce
    "sprites/goldcraft/ench/e17.spr", // Pierce
    "sprites/goldcraft/ench/e18.spr", // Split
    "sprites/goldcraft/ench/e19.spr", // Execute
    "sprites/goldcraft/ench/e20.spr", // Final
    "sprites/goldcraft/ench/e21.spr", // Overclock
    "sprites/goldcraft/ench/e22.spr", // Beam
    "sprites/goldcraft/ench/e23.spr", // Roulette
    "sprites/goldcraft/ench/e24.spr", // Fuse
    "sprites/goldcraft/ench/e25.spr", // Bomb
    "sprites/goldcraft/ench/e26.spr", // Collapse
    "sprites/goldcraft/ench/e27.spr", // Ignite
    "sprites/goldcraft/ench/e28.spr", // Thunder
    "sprites/goldcraft/ench/e29.spr", // Glow
    "sprites/goldcraft/ench/e30.spr", // Streak
    "sprites/goldcraft/ench/e31.spr", // 8-bit smoke opacity
    "sprites/goldcraft/ench/e32.spr", // Spark
};
inline constexpr const char* ModelPaths[] = {
    "models/goldcraft/ench/ice.mdl", // Ice
    "models/goldcraft/ench/fleck.mdl", // Fleck
    "models/goldcraft/ench/brass.mdl", // Brass
    "models/goldcraft/ench/coin.mdl", // Coin
    "models/goldcraft/ench/stone.mdl", // Stone
};
inline constexpr int SpriteWidths[] = {128, 128, 96, 160, 160, 96, 96, 96, 128, 128, 128, 96, 128, 128, 128, 96, 96, 96, 128, 128, 128, 128, 160, 96, 160, 128, 128, 128, 64, 64, 96, 64};
inline constexpr int SpriteHeights[] = {128, 128, 96, 160, 160, 96, 96, 96, 128, 128, 128, 96, 128, 128, 128, 96, 96, 96, 128, 128, 128, 128, 160, 96, 160, 128, 128, 192, 64, 64, 96, 64};
inline constexpr int SpriteFrames[] = {9, 10, 9, 12, 10, 8, 8, 8, 12, 10, 9, 9, 10, 9, 8, 7, 7, 7, 9, 9, 9, 9, 12, 3, 12, 9, 10, 8, 1, 1, 12, 1};
inline constexpr int Smoke = 31;
inline constexpr int FuseRate = 40;

// One clock for the private preview's picture and sound, in seconds.
inline constexpr float FuseTimes[] = {.30f, .90f, 1.34f, 1.67f, 1.90f, 2.10f};
inline constexpr float ThunderTime = .88f, RuptureTime = 1.12f, CollapseTime = 1.69f, IgniteTime = 1.08f;
} // namespace csol::scenario::enchant::stage_files
