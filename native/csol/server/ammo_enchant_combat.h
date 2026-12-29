// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ammo_enchant.h"
#include "ammo_enchant_effects.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace csol::scenario::enchant::combat
{
// The native 32-byte death context must stay opaque. Carry the source across
// the virtual dispatch instead, including a nested hit on the same victim.
class Dispatch final
{
public:
    Dispatch(CCSOLScenarioMonster& target, entvars_s* attacker, bool action)
        : secondary(CSOLAmmoEnchantDamageGuard::Active()),
          weapon(secondary ? fx::SecondaryWeapon(target, attacker) : 0),
          direct(!action && !secondary), target_(&target), previous_(current_)
    { current_ = this; }
    ~Dispatch() { current_ = previous_; }
    Dispatch(const Dispatch&) = delete;
    Dispatch& operator=(const Dispatch&) = delete;
    static const Dispatch* For(const CCSOLScenarioMonster& target)
    { return current_ && current_->target_ == &target ? current_ : nullptr; }

    const bool secondary;
    const int weapon;
    const bool direct;
private:
    const CCSOLScenarioMonster* target_;
    const Dispatch* previous_;
    inline static thread_local const Dispatch* current_{};
};

// The monster factory routes the synthetic 32800 elite to CreateElite
// before selecting chapter bosses by skill. It shares skill 1000.
constexpr bool ChapterBoss(int id, int skill) noexcept
{ return skill >= 1000 && id != 32800; }

// Keep the existing ordinary kill path. The encounter also has hostile
// chapter targets classified as propensity 2 (e.g. type 30200).
constexpr bool MasteryKill(int id, int skill, int priority, int propensity, bool weaponHit) noexcept
{
    return propensity == 0 || (weaponHit && propensity == 2 && priority == 2 && ChapterBoss(id, skill));
}

// Bypass reduces positive mitigation. Immunities (zero), amplification and
// phase guards stay authoritative. A neutral fraction is bit-exact.
inline float Mitigated(float original, float reduced, float fraction) noexcept
{
    if (!(reduced > 0 && reduced < original && fraction < 1)) return reduced;
    return fraction <= 0 ? original : original - (original - reduced) * fraction;
}

// Only the absorbed fraction costs armor. ResolveMonsterArmorDamage already
// accounts for damage flags and insufficient armor before this adjustment.
inline void ScaleArmor(float input, float armor, float fraction, float& dealt, float& remaining) noexcept
{
    if (!(fraction < 1 && input > 0 && armor > 0)) return;
    dealt = input - (input - dealt) * fraction;
    remaining = armor - (armor - remaining) * fraction;
}

inline int KillMoney(int amount, int balance, float multiplier) noexcept
{
    if (amount <= 0 || !(multiplier > 1) || !std::isfinite(multiplier)) return amount;
    const int room = std::numeric_limits<int>::max() - std::max(0, balance);
    return static_cast<int>(std::min<double>(room, std::round(static_cast<double>(amount) * multiplier)));
}
}
