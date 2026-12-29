// SPDX-License-Identifier: GPL-3.0-or-later
// Standalone host arithmetic and virtual-dispatch test. Only the engine
// identity and the effect guard are controlled. Link monster_damage.cpp.
#include "../../native/csol/server/ammo_enchant_combat.h"
#include "../../native/csol/scenario/monsters/monster_damage.hpp"

#include <array>
#include <bit>
#include <cstdio>
#include <cstdlib>

class CCSOLScenarioMonster {};
struct entvars_s { int firedWeapon{}; };
namespace
{
int depth{}, lookups{}, checks{};
void Check(bool pass)
{
    if (!pass)
    {
        std::fprintf(stderr, "combat check %d failed\n", checks + 1);
        std::abort();
    }
    ++checks;
}
}

CSOLAmmoEnchantDamageGuard::CSOLAmmoEnchantDamageGuard() { ++depth; }
CSOLAmmoEnchantDamageGuard::~CSOLAmmoEnchantDamageGuard() { --depth; }
bool CSOLAmmoEnchantDamageGuard::Active() { return depth > 0; }
int csol::scenario::enchant::fx::SecondaryWeapon(CCSOLScenarioMonster&, entvars_s* owner)
{
    ++lookups;
    return owner ? owner->firedWeapon : 0;
}

int main()
{
    using namespace csol::scenario;
    using namespace csol::scenario::enchant::combat;
    Check(!ChapterBoss(32800, 1000));
    Check(!ChapterBoss(30100, 999));
    Check(ChapterBoss(30300, 1000));
    Check(ChapterBoss(30300, 1050));
    Check(MasteryKill(101, 0, 0, 0, false));
    Check(MasteryKill(32800, 1000, 0, 0, true));
    Check(MasteryKill(30200, 1002, 2, 2, true));
    Check(!MasteryKill(30200, 1002, 2, 2, false));
    Check(!MasteryKill(30200, 1002, 1, 2, true));
    Check(!MasteryKill(30200, 999, 2, 2, true));
    Check(!MasteryKill(30200, 1002, 2, 3, true));
    Check(!MasteryKill(32800, 1000, 2, 2, true));
    CCSOLScenarioMonster first, second;
    entvars_s actor{47};
    Check(!Dispatch::For(first));
    {
        Dispatch shot(first, &actor, false);
        Check(shot.direct && !shot.secondary && !shot.weapon && !lookups);
        Check(Dispatch::For(first) == &shot && !Dispatch::For(second));
        {
            // A character skill during a shot cannot inherit the enclosing hit.
            Dispatch skill(first, &actor, true);
            Check(!skill.direct && !skill.secondary && !skill.weapon && !lookups);
            Check(Dispatch::For(first) == &skill);
            {
                CSOLAmmoEnchantDamageGuard guard;
                Dispatch chain(second, &actor, false);
                Check(lookups == 1 && chain.secondary && !chain.direct && chain.weapon == 47);
                actor.firedWeapon = 29;
                Check(chain.weapon == 47 && !Dispatch::For(first));
                {
                    Dispatch residual(first, nullptr, false);
                    Check(lookups == 2 && residual.secondary && !residual.direct && !residual.weapon);
                }
                Check(Dispatch::For(second) == &chain);
            }
            Check(!CSOLAmmoEnchantDamageGuard::Active() && Dispatch::For(first) == &skill);
        }
        Check(Dispatch::For(first) == &shot);
    }
    Check(!Dispatch::For(first) && !Dispatch::For(second));
    Check(Mitigated(100, 0, 0) == 0);
    Check(Mitigated(100, 25, 0) == 100);
    Check(Mitigated(100, 25, .5f) == 62.5f);
    Check(Mitigated(100, 25, 1) == 25);
    Check(Mitigated(100, 150, 0) == 150);
    Check(Mitigated(100, -20, 0) == -20);
    for (const auto flags : {0u, 0x40u, 0x1000000u})
    for (const float hp : {1.f, 12.125f, 100.f, 2000.f})
    for (const float armor : {0.f, .25f, 2.f, 10.f, 55.f, 5000.f})
    {
        MonsterArmorDamage normal;
        Check(ResolveMonsterArmorDamage(hp, armor, flags, normal));
        float prevDamage = hp, prevArmor = armor;
        for (int i = 0; i <= 100; ++i)
        {
            float amount = normal.healthDamage, remaining = normal.remainingArmor;
            ScaleArmor(hp, armor, i * .01f, amount, remaining);
            Check(amount <= prevDamage && amount >= normal.healthDamage);
            Check(remaining <= prevArmor && remaining >= normal.remainingArmor);
            Check(i || (amount == hp && remaining == armor));
            if (i == 100)
            {
                Check(std::bit_cast<unsigned>(amount) == std::bit_cast<unsigned>(normal.healthDamage));
                Check(std::bit_cast<unsigned>(remaining) == std::bit_cast<unsigned>(normal.remainingArmor));
            }
            prevDamage = amount;
            prevArmor = remaining;
        }
    }
    constexpr int maximum = std::numeric_limits<int>::max();
    Check(KillMoney(25, 0, 1.6f) == 40);
    Check(KillMoney(7, 300, 1.4f) == 10);
    Check(KillMoney(7, maximum - 9, 1.6f) == 9);
    Check(KillMoney(0, 300, 1.4f) == 0);
    Check(KillMoney(-7, 300, 1.6f) == -7);
    Check(KillMoney(7, 300, std::numeric_limits<float>::infinity()) == 7);
    Check(KillMoney(maximum, 0, 5.f) == maximum);
    std::printf("combat host checks=%d\n", checks);
}
