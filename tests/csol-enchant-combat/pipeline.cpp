// SPDX-License-Identifier: GPL-3.0-or-later
// Cross-check the effect calculations and the host's real armor stage.
// The SDK player lookup and the random draw are fixed for repeatability.
#include "../../native/csol/server/ammo_enchant_combat.h"
#include "../../native/csol/server/ammo_enchant_effects_runtime.hpp"
#include "../../native/csol/server/ammo_enchant_effects_direct.inl"
#include "../../native/csol/scenario/monsters/monster_damage.hpp"
#include <cstdio>
#include <cstdlib>

namespace fx = csol::scenario::enchant::fx;
namespace battle = fx::battle;
namespace combat = csol::scenario::enchant::combat;

bool battle::host::Alive(const battle::Source& source, bool)
{ return source.slot.generation == 7 && source.actor == 1; }
float battle::host::Random() { return 0; }

namespace
{
int checks{};
void Check(bool successful)
{
    if (!successful)
    {
        std::fprintf(stderr, "pipeline check %d failed\n", checks + 1);
        std::abort();
    }
    ++checks;
}
bool Near(float a, float b) { return std::abs(a - b) < .001f; }
}

int main()
{
    using namespace battle;
    fx::Config config{};
    Clear(fx::Policy{&config});
    scene.now = 18;
    Source source{};
    source.actor = 1;
    source.weapon = 47;
    source.epoch = scene.epoch;
    source.slot.generation = 7;
    source.slot.slot = 1;
    source.slot.level = 4;
    Hero actor{};
    actor.money = 50000;
    static Shot shot;
    HitPlan hit;
    auto fire = [&](int id, int branch, Kind kind, float amount, float hp = 1000)
    {
        source.slot.id = id;
        source.slot.branch = branch;
        ++source.serial;
        Hand(source);
        shot.Begin(source, {});
        hit = {};
        hit.target.ref = {5, 29};
        hit.target.hp = hp;
        hit.target.maximum = 1000;
        hit.target.kind = kind;
        return Modify(hit, &shot, nullptr, actor, amount);
    };
    auto& state = StateFor({5, 29});
    state.acid = 3;
    state.corroded = {source, 20, 11, .25f};
    Check(Vulnerability(state) == 1 && SharedStrength(state) == 0);
    state.holy = {source, 20, .50f};
    state.marked = {source, 20, .22f};
    state.charged = {source, 20, .30f};
    // MAX, neutral weapon class, 1000 max HP. The Midas cash bonus
    // and capped exposure affect only the independent enchantment.
    constexpr float bounty = 1000.f * .0035f * 1.5f * .14f * 1.35f * 2.f;
    Check(Near(Vulnerability(state), 2.f));
    for (const float base : {1.f, 100.f, 850.f})
        Check(Near(fire(Midas, 1, Kind::Boss, base, 500) - base, bounty));
    const float exposed = fire(Midas, 1, Kind::Boss, 100);
    Check(Near(exposed, 100.f + bounty));
    Check(Near(hit.armor, 1.f));
    Check(Near(combat::Mitigated(exposed, exposed * .5f, hit.armor), exposed * .5f));
    constexpr float partialArmor = .7f;
    const float reduced = combat::Mitigated(exposed, exposed * .5f, partialArmor);
    Check(Near(reduced, (100.f + bounty) * .65f));
    csol::scenario::MonsterArmorDamage resolved{};
    Check(csol::scenario::ResolveMonsterArmorDamage(reduced, 100, 0, resolved));
    combat::ScaleArmor(reduced, 100, partialArmor, resolved.healthDamage, resolved.remainingArmor);
    Check(Near(resolved.healthDamage, reduced * .65f));
    Check(Near(resolved.remainingArmor, 100.f - reduced * .25f * .7f));
    const auto reward = Reward(source, hit.target);
    Check(reward.guaranteed && combat::KillMoney(50, 0, reward.money) == 160);
    Check(Near(reward.coins, 1.15f) && Near(reward.chance, 1.35f));
    // Secondary damage carries its original result. It stays unaffected by
    // the current primary's multiplier and the target's exposure a second time.
    const Packet packet{source, hit.target.ref, 70, 0, true, true, false, false};
    HitPlan secondary{};
    secondary.target = hit.target;
    Check(Modify(secondary, &shot, &packet, actor, packet.damage) == 70);
    Check(secondary.head && secondary.gib && !secondary.direct && secondary.src.weapon == 47);
    scene.now = 20;
    Check(Vulnerability(state) == 1);
    Check(Near(fire(Pierce, 2, Kind::Siren, 200), 213.5f) && hit.bypass);
    Check(combat::Mitigated(200, 100, 0) == 200 && combat::Mitigated(200, 0, 0) == 0);
    for (const float base : {1.f, 100.f, 850.f})
    {
        Check(Near(Wall(source, base, 1000) - base, 10.5f));
        Check(Near(Wall(source, base, 2000) - base, 21.f));
        Check(Wall(source, base, 0) == base);
    }
    // Reference values for a 1000 HP target. Low-HP execution applies a
    // 40% boost to the bonus only. The elite jackpot hits the 45% limit.
    constexpr struct { Kind kind; float lowBonus, jackpotBonus; } profiles[] = {
        {Kind::Elite, 75.6f, 450.f}, {Kind::Boss, 1.323f, 9.45f},
        {Kind::Siren, 18.9f, 135.f}, {Kind::Reptile, 18.9f, 135.f}
    };
    for (const auto& [kind, lowBonus, jackpotBonus] : profiles)
    {
        const auto low = fire(Execute, 1, kind, 20, 100);
        Check(Near(low, 20 + lowBonus) && !hit.execute && !hit.gib);
        Check(Near(Final(hit, low), 20 + lowBonus));
        const auto jackpot = fire(Roulette, 1, kind, 600);
        Check(hit.jackpot && Near(jackpot, 600 + jackpotBonus));
        Check(Near(Final(hit, jackpot), 600 + jackpotBonus));
        const auto critical = Final(hit, jackpot * 1.3f);
        Check(Near(critical, 780.f + std::min(500.f, jackpotBonus * 1.3f)));
        Check(Near(Final(hit, critical), critical));
    }
    scene.policy.nukeCap = 110;
    for (const float base : {1.f, 200.f, 850.f})
    {
        const auto jackpot = fire(Roulette, 1, Kind::Elite, base);
        Check(Near(Final(hit, jackpot), base + 110));
        const auto critical = Final(hit, jackpot * 1.3f);
        Check(Near(critical, base * 1.3f + 110));
        Check(Near(Final(hit, critical), critical));
    }
    const auto jackpot = fire(Roulette, 1, Kind::Boss, 200);
    Check(Near(Final(hit, jackpot), 209.45f));
    fire(Execute, 1, Kind::Ordinary, 1, 300);
    Check(!hit.execute);
    fire(Execute, 1, Kind::Ordinary, 1, 299);
    Check(hit.execute && hit.gib && hit.bypass);
    Check(Final(hit, 1) == 300 && Final(hit, 0) == 0);
    state.freeze = 21;
    Check(Speed(state) == 0);
    state.marked = {source, 22, .22f};
    Check(Near(Vulnerability(state), 1.22f));
    auto& reused = StateFor({5, 30});
    Check(!Find({5, 29}) && Speed(reused) == 1 && Vulnerability(reused) == 1);
    Clear({});
    Check(!Find({5, 30}) && !Session(source.epoch));
    std::printf("combat pipeline checks=%d\n", checks);
}
