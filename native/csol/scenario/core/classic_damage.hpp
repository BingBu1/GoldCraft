// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "classic_upgrades.hpp"

namespace csol::scenario::classic
{
// The original x86 engine retains the intermediate on the x87 stack.
// Rounding the upgraded hit to float before applying the wall ratio, or
// assuming a fixed x87 precision, changes damage at integer boundaries.
// Keep the calling thread's control word and leave the FPU stack balanced.
inline float Damage(float base, int level, float ratio = 1.0f)
{
#if defined(_M_IX86)
    const double step = 0.1;
    int upgrades = level - 1;
    float result;
    __asm
    {
        fild upgrades
        fmul step
        fld1
        faddp st(1), st(0)
        fmul base
        fmul ratio
        fstp result
    }
    return result;
#else
    return static_cast<float>(static_cast<double>(base) * Attack(level) * ratio);
#endif
}

// 101F64B4..101F64FE adds the current health before rounding the new
// value to float. Full recovery assigns the purchased maximum directly.
inline float Recovery30(float health, float maximum)
{
#if defined(_M_IX86)
    const double fraction = 0.3;
    float result;
    __asm
    {
        fld maximum
        fmul fraction
        fadd health
        fstp result
    }
#else
    const float result = static_cast<float>(maximum * 0.3 + health);
#endif
    return (std::min)(result, maximum);
}

inline float MonsterWallDamage(float base, float ratio, int level)
{
#if defined(_M_IX86)
    const double step = 0.1;
    int upgrades = level - 1;
    float result;
    __asm
    {
        fld ratio
        fild upgrades
        fmul step
        fsubp st(1), st(0)
        fmul base
        fstp result
    }
    return result;
#else
    return static_cast<float>((static_cast<double>(ratio) - (level - 1) * 0.1) * base);
#endif
}
}
