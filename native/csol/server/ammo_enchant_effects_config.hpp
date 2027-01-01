// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cmath>

namespace csol::scenario::enchant::fx
{
// Scalar parameters remain strongly named in combat code. Generate validation
// and JSON keys from the same declarations so a tuning knob cannot silently
// exist on only one side. Ratios are fractions, squared radii are never stored.
struct Field
{
    const char* key;
    float minimum, maximum, initial;
    bool integer;
};
struct Levels
{
    float first, second, third;
    constexpr float operator[](int level) const noexcept
    { return level >= 3 ? third : level == 2 ? second : first; }
    bool operator==(const Levels&) const = default;
};

// L(name, level1, level2, level3, lower, upper, integer)
// P(name, default, lower, upper, integer). A/B rules use a_ and b_ prefixes.
#define GC_FX_ARC(L,P) \
    L(chance, .24f, .28f, .32f, 0, 1, false) \
    L(icd, .55f, .35f, .28f, .03f, 60, false) \
    L(targets, 2, 3, 4, 1, 12, true) \
    L(radius, 180, 220, 260, 1, 1000, false) \
    L(damage, .35f, .45f, .55f, 0, 5, false) \
    L(stun, 0, 0, .6f, 0, 5, false) \
    P(conduction, 1, 0, 5, false) \
    P(a_radius, 140, 1, 1000, false) \
    P(a_damage, 1.6f, 0, 10, false) \
    P(b_duration, 5, .1f, 60, false) \
    P(b_exposure, .25f, 0, 1, false) \
    P(b_hits, 3, 1, 20, true)

#define GC_FX_CRYO(L,P) \
    L(stacks, 5, 4, 3, 1, 30, true) \
    L(duration, 2, 2.2f, 2.5f, .1f, 10, false) \
    L(slow, 0, .08f, .08f, 0, .5f, false) \
    L(shatter, 0, 0, 140, 0, 1000, false) \
    P(stack_duration, 5, .1f, 60, false) \
    P(shatter_damage, .75f, 0, 5, false) \
    P(icd, .20f, .03f, 60, false) \
    P(elite_duration, 4, .1f, 30, false) \
    P(elite_slow, .30f, 0, .5f, false) \
    P(elite_exposure, .15f, 0, 1, false) \
    P(a_radius, 160, 1, 1000, false) \
    P(b_critical, .4f, 0, 2, false)

#define GC_FX_ACID(L,P) \
    L(dot, .08f, .10f, .12f, .001f, 5, false) \
    L(duration, 6, 8, 8, .1f, 60, false) \
    L(burst, .70f, .75f, .80f, .001f, 5, false) \
    P(radius, 160, 1, 1000, false) \
    P(stacks, 5, 1, 30, true) \
    P(a_fraction, .015f, 0, .10f, false) \
    P(a_cap, 500, 1, 10000, false) \
    P(b_radius, 160, 1, 1000, false) \
    P(b_transfer, .5f, 0, 1, false)

#define GC_FX_BLAST(L,P) \
    L(chance, .18f, .22f, .26f, 0, 1, false) \
    L(icd, .55f, .4f, .32f, .03f, 60, false) \
    L(radius, 90, 120, 150, 1, 1000, false) \
    L(damage, .45f, .60f, .75f, 0, 5, false) \
    L(wall, .30f, .50f, .75f, 0, 5, false) \
    L(lift, 0, 0, 220, 0, 700, false) \
    P(a_delay, .4f, .05f, 10, false) \
    P(a_radius, 78, 1, 1000, false) \
    P(a_damage, .40f, 0, 5, false) \
    P(b_siege, 2, 1, 5, false)

#define GC_FX_GRAVITY(L,P) \
    P(direct_mult, 1.25f, .1f, 4, false) \
    L(chance, .14f, .17f, .20f, 0, 1, false) \
    L(icd, 2.2f, 1.9f, 1.6f, .1f, 60, false) \
    L(duration, 1.2f, 1.8f, 2.2f, .1f, 20, false) \
    L(radius, 150, 210, 250, 1, 1000, false) \
    L(pull, 125, 230, 310, 0, 600, false) \
    L(crush, 0, .24f, .30f, 0, 3, false) \
    L(collapse, 0, 0, 1.5f, 0, 10, false) \
    P(elite_slow, .2f, 0, .5f, false) \
    P(elite_crush, .20f, 0, 3, false) \
    P(a_execute, .30f, 0, .5f, false) \
    P(b_radius, 320, 1, 1000, false) \
    P(b_target_cap, 6, 1, 20, true) \
    P(b_stamina, 4, 0, 100, false) \
    P(b_reserve, 2, 0, 100, true)

#define GC_FX_BEHEAD(L,P) \
    P(direct_mult, 1.4f, .1f, 4, false) \
    L(refund, 1, 2, 2, 0, 10, true) \
    L(radius, 0, 110, 110, 0, 1000, false) \
    L(focus, 0, 0, .08f, 0, .5f, false) \
    P(mist_damage, .45f, 0, 5, false) \
    P(mist_icd, .20f, .03f, 60, false) \
    P(stacks, 5, 1, 15, true) \
    P(duration, 5, .1f, 30, false) \
    P(elite_threshold, 800, 1, 100000, false) \
    P(a_duration, 2.5f, .1f, 30, false) \
    P(a_critical, .5f, 0, 3, false) \
    P(a_distance, 600, 1, 2048, false) \
    P(b_focus, 3, 1, 15, true) \
    P(b_chance, .50f, 0, 1, false) \
    P(b_kills, 4, 1, 50, true) \
    P(b_cooldown, 12, 1, 120, false)

#define GC_FX_FURY(L,P) \
    L(stamina, 2, 4, 6, 0, 100, false) \
    L(health, 3, 5, 8, 0, 100, false) \
    L(armor, 2, 4, 6, 0, 100, false) \
    L(speed, 0, 0, .12f, 0, .5f, false) \
    P(icd, .25f, .03f, 60, false) \
    P(duration, 2, .1f, 30, false) \
    P(a_kick, .22f, 0, .5f, false) \
    P(a_duration, 3, .1f, 30, false) \
    P(a_melee, .6f, 0, 5, false) \
    P(b_conversion, .75f, 0, 2, false) \
    P(b_cap, 50, 0, 100, false) \
    P(b_decay_delay, 6, .1f, 60, false) \
    P(b_decay, 2, .1f, 30, false)

#define GC_FX_PACT(L,P) \
    L(damage, .35f, .60f, .80f, 0, 5, false) \
    L(rate, 0, .25f, .25f, 0, 1, false) \
    L(elite_heal, 0, 0, 40, 0, 200, false) \
    P(cost, 2, 1, 100, false) \
    P(a_cooldown, 45, 5, 300, false) \
    P(a_duration, 4, .1f, 10, false) \
    P(a_rage, 2, 1, 5, false) \
    P(b_radius, 240, 1, 1000, false) \
    P(b_targets, 2, 1, 6, true) \
    P(b_damage, 180, 1, 5000, false)

// Milestone 2 uses the same registry and three level slots as the first eight.
#define GC_FX_FIRE(L,P) \
    L(chance, .18f, .23f, .28f, 0, 1, false) \
    L(duration, 3, 4.5f, 6, .1f, 30, false) \
    L(burn, .18f, .26f, .34f, 0, 5, false) \
    L(radius, 0, 130, 170, 0, 1000, false) \
    L(vs_burning, 0, 0, .15f, 0, 2, false) \
    P(icd, .2f, .03f, 60, false) \
    P(a_duration, 4, .1f, 20, false) \
    P(a_damage, .40f, 0, 5, false) \
    P(b_radius, 160, 1, 1000, false) \
    P(b_cap, 2500, 1, 10000, false)

#define GC_FX_PLAGUE(L,P) \
    L(radius, 110, 145, 180, 1, 1000, false) \
    L(duration, 4, 5.5f, 7, .1f, 30, false) \
    L(slow, .20f, .30f, .35f, 0, .8f, false) \
    L(damage, .24f, .36f, .5f, 0, 5, false) \
    L(extend, 0, 0, 1.5f, 0, 5, false) \
    P(icd, .25f, .03f, 60, false) \
    P(elite_bonus, 1.5f, 1, 3, false) \
    P(a_multiplier, 1.4f, 1, 2, false) \
    P(b_radius, 140, 1, 1000, false) \
    P(b_damage, .9f, 0, 5, false) \
    P(b_duration, 3, .1f, 20, false) \
    P(b_poison, .24f, 0, 5, false)

#define GC_FX_HOLY(L,P) \
    L(chance, .16f, .18f, .20f, 0, 1, false) \
    L(icd, 2.5f, 2, 1.6f, .1f, 60, false) \
    L(radius, 150, 200, 240, 1, 1000, false) \
    L(duration, 1.2f, 1.6f, 2, .1f, 10, false) \
    L(light, .28f, 2.5f, 2.5f, .1f, 5, false) \
    L(exposure, 0, 0, .2f, 0, 1, false) \
    P(elite_duration, 2, .1f, 30, false) \
    P(elite_slow, .12f, 0, .5f, false) \
    P(a_duration, 4, .1f, 30, false) \
    P(a_damage, 1.3f, 0, 10, false) \
    P(b_stamina, 25, 0, 100, false)

#define GC_FX_MIDAS(L,P) \
    L(money, 1.2f, 1.4f, 1.6f, 1, 5, false) \
    L(chance, 1, 1.2f, 1.35f, 1, 5, false) \
    L(coins, 1, 1, 1.15f, 1, 1.15f, false) \
    P(elite_bonus, 2, 1, 5, false) \
    P(a_per_thousand, .015f, 0, .20f, false) \
    P(a_cap, .35f, 0, 2, false) \
    P(b_kills, 45, 1, 1000, true) \
    P(b_coins, 12, 1, 1000, true)

#define GC_FX_NANO(L,P) \
    L(health, 6, 10, 14, 0, 100, false) \
    L(speed, 0, .12f, .15f, 0, .5f, false) \
    L(stamina, 0, 0, 10, 0, 100, false) \
    P(duration, 2, .1f, 60, false) \
    P(icd, .20f, .03f, 60, false) \
    P(a_hits, 4, 1, 20, true) \
    P(a_duration, 3, .1f, 20, false) \
    P(a_radius, 165, 1, 1000, false) \
    P(a_heal, 10, 0, 100, false) \
    P(b_cap, 35, 0, 100, false) \
    P(b_decay_delay, 5, .1f, 60, false) \
    P(b_decay, 2, .1f, 30, false)

#define GC_FX_MARK(L,P) \
    L(duration, 6, 8, 10, .1f, 60, false) \
    L(exposure, .10f, .16f, .22f, 0, 1, false) \
    L(weaken, 0, 0, .10f, 0, .5f, false) \
    P(icd, .2f, .03f, 60, false) \
    P(a_radius, 450, 1, 2000, false) \
    P(b_radius, 1100, 1, 4096, false) \
    P(b_health, 500, 1, 100000, false)

#define GC_FX_SHOCK(L,P) \
    L(chance, .22f, .25f, .28f, 0, 1, false) \
    L(icd, .45f, .36f, .28f, .03f, 60, false) \
    L(push, 360, 470, 560, 1, 800, false) \
    L(collision, 0, .75f, 1, 0, 5, false) \
    L(radius, 0, 0, 140, 0, 1000, false) \
    P(stun, 1.2f, .1f, 10, false) \
    P(slow, .4f, 0, .8f, false) \
    P(elite_slow, .12f, 0, .5f, false) \
    P(elite_damage, .6f, 0, 5, false) \
    P(a_radius, 260, 1, 1000, false) \
    P(a_push, 410, 1, 800, false) \
    P(b_push, .78f, 0, 1, false) \
    P(b_chain, 4, 1, 10, true)

#define GC_FX_BOUNCE(L,P) \
    P(direct_mult, 2, .1f, 4, false) \
    L(chance, .26f, .31f, .36f, 0, 1, false) \
    L(icd, .20f, .16f, .12f, .03f, 60, false) \
    L(radius, 260, 320, 320, 1, 1000, false) \
    L(damage, .60f, .85f, .85f, 0, 5, false) \
    L(targets, 1, 1, 2, 1, 8, true) \
    P(a_increase, .3f, 0, 1, false) \
    P(b_headshot, 3, 1, 5, false)

#define GC_FX_PIERCE(L,P) \
    L(targets, 2, 3, 4, 1, 12, true) \
    L(increase, .15f, .25f, .35f, 0, 2, false) \
    L(wall, 0, 0, .35f, 0, 3, false) \
    P(distance, 600, 1, 600, false) \
    P(icd, .08f, .03f, 60, false) \
    P(a_duration, 1.5f, .1f, 20, false) \
    P(a_radius, 28, 1, 150, false) \
    P(a_damage, .45f, 0, 5, false) \
    P(b_bypass, 1, 0, 1, true)

#define GC_FX_SPLIT(L,P) \
    P(direct_mult, 2, .1f, 4, false) \
    L(chance, .18f, .24f, .3f, 0, 1, false) \
    L(icd, .40f, .32f, .25f, .03f, 60, false) \
    L(count, 3, 4, 5, 1, 12, true) \
    L(damage, .30f, .38f, .45f, 0, 5, false) \
    P(angle, 60, 1, 120, false) \
    P(distance, 480, 1, 1500, false) \
    P(a_correction, 8, 0, 20, false) \
    P(a_headshot, 1.5f, 1, 5, false) \
    P(b_duration, 3, .1f, 20, false) \
    P(b_damage, .24f, 0, 5, false)

#define GC_FX_EXECUTE(L,P) \
    L(threshold, .18f, .24f, .30f, 0, .5f, false) \
    L(elite_damage, 0, .25f, .40f, 0, 3, false) \
    P(elite_threshold, .35f, 0, .5f, false) \
    P(a_clip, .25f, 0, 1, false) \
    P(a_reload, 1.35f, 1, 3, false) \
    P(b_radius, 180, 1, 1000, false) \
    P(b_slow, .40f, 0, .8f, false) \
    P(b_duration, 2, .1f, 30, false) \
    P(b_icd, .2f, .03f, 60, false)

#define GC_FX_FINAL(L,P) \
    L(threshold, .20f, .25f, .30f, 0, 1, false) \
    L(damage, .50f, .80f, 1.10f, 0, 5, false) \
    L(push, 0, 290, 350, 0, 800, false) \
    P(icd, .12f, .03f, 60, false) \
    P(a_radius, 128, 1, 1000, false) \
    P(a_damage, 1.6f, 0, 10, false) \
    P(b_reload, 2, 1, 3, false)

#define GC_FX_OVERCLOCK(L,P) \
    L(stacks, 10, 12, 15, 1, 30, true) \
    L(damage, .03f, .04f, .04f, 0, .2f, false) \
    L(rate, .015f, .02f, .025f, 0, .2f, false) \
    P(timeout, 1.5f, .1f, 10, false) \
    P(a_chance, .60f, 0, 1, false) \
    P(b_duration, 2, .1f, 20, false) \
    P(b_damage, .4f, 0, 5, false)

#define GC_FX_BEAM(L,P) \
    P(direct_mult, 1.8f, .1f, 4, false) \
    L(duration, 4, 3.2f, 2.5f, .1f, 60, false) \
    L(damage, 2.8f, 3.6f, 4.5f, 0, 10, false) \
    L(width, 8, 15, 18, 1, 100, false) \
    L(radius, 0, 0, 100, 0, 1000, false) \
    P(explosion, .8f, 0, 5, false) \
    P(a_duration, 2, .1f, 20, false) \
    P(a_radius, 48, 1, 150, false) \
    P(a_damage, .55f, 0, 5, false) \
    P(b_kills, 2, 1, 32, true) \
    P(b_return, .50f, 0, .90f, false)

#define GC_FX_ROULETTE(L,P) \
    L(floor, .50f, .60f, .70f, .01f, 1, false) \
    L(ceiling, 2.4f, 3, 3.5f, 1, 10, false) \
    L(chance, .02f, .03f, .04f, 0, 1, false) \
    L(damage, 6, 8, 10, 1, 20, false) \
    P(a_floor, 1, 1, 1.5f, false) \
    P(b_radius, 200, 1, 1000, false) \
    P(b_damage, 1.6f, 0, 5, false) \
    P(b_icd, .5f, .03f, 60, false)

#define GC_FX_BOMB(L,P) \
    L(chance, .50f, .65f, .80f, 0, 1, false) \
    L(icd, .50f, .35f, .20f, .1f, 60, false) \
    L(radius, 150, 190, 220, 1, 1000, false) \
    L(damage, 1.9f, 2.35f, 2.8f, 0, 10, false) \
    L(early, 0, 0, .35f, 0, 2, false) \
    P(duration, 2, .1f, 20, false) \
    P(speed, 1.5f, 1, 2, false) \
    P(a_generations, 2, 0, 2, true) \
    P(b_siege, 2, 1, 5, false)

#define GC_FX_LASER(L,P) \
    P(level_scale, 3.5f, 0, 6, false) \
    L(width, 8, 14, 20, 1, 60, true) \
    P(damage, .06f, .001f, .3f, false) \
    P(a_damage, .5f, .01f, 1, false) \
    P(a_spread, .22f, .05f, 1, false) \
    P(b_hits, 5, 2, 30, true) \
    P(b_timeout, 1, .1f, 10, false) \
    P(b_duration, 2, .25f, 10, false) \
    P(b_damage, .10f, .001f, 1, false)

#define GC_FX_DEATH_RAY(L,P) \
    P(level_scale, 2.5f, 0, 6, false) \
    L(width, 8, 14, 20, 1, 60, true) \
    P(damage, .06f, .001f, .3f, false) \
    P(a_range, 224, 16, 1024, true) \
    P(a_width, 10, 1, 60, true) \
    P(a_damage, .5f, .01f, 3, false) \
    P(b_radius, 96, 16, 512, true) \
    P(b_damage, 1, .01f, 3, false)

#define GC_FX_REGISTRY(X) \
    X(1, Arc, arc, GC_FX_ARC) \
    X(2, Cryo, cryo, GC_FX_CRYO) \
    X(3, Acid, acid, GC_FX_ACID) \
    X(4, Blast, blast, GC_FX_BLAST) \
    X(5, Gravity, gravity, GC_FX_GRAVITY) \
    X(6, Behead, behead, GC_FX_BEHEAD) \
    X(7, Fury, fury, GC_FX_FURY) \
    X(8, Pact, pact, GC_FX_PACT) \
    X(9, Fire, fire, GC_FX_FIRE) \
    X(10, Plague, plague, GC_FX_PLAGUE) \
    X(11, Holy, holy, GC_FX_HOLY) \
    X(12, Midas, midas, GC_FX_MIDAS) \
    X(13, Nano, nano, GC_FX_NANO) \
    X(14, Mark, mark, GC_FX_MARK) \
    X(15, Shock, shock, GC_FX_SHOCK) \
    X(16, Bounce, bounce, GC_FX_BOUNCE) \
    X(17, Pierce, pierce, GC_FX_PIERCE) \
    X(18, Split, split, GC_FX_SPLIT) \
    X(19, Execute, execute, GC_FX_EXECUTE) \
    X(20, Final, finale, GC_FX_FINAL) \
    X(21, Overclock, overclock, GC_FX_OVERCLOCK) \
    X(22, Beam, beam, GC_FX_BEAM) \
    X(23, Roulette, roulette, GC_FX_ROULETTE) \
    X(24, Bomb, bomb, GC_FX_BOMB) \
    X(25, LaserRound, laser, GC_FX_LASER) \
    X(26, DeathRayRound, deathRay, GC_FX_DEATH_RAY)

#define GC_FX_LEVEL(name, l1, l2, l3, lo, hi, integral) Levels name{l1,l2,l3};
#define GC_FX_PARAM(name, value, lo, hi, integral) float name{value};
#define GC_FX_OBJECT(id, type, member, schema) \
    struct type { schema(GC_FX_LEVEL, GC_FX_PARAM) bool operator==(const type&) const = default; } member;
// Custom PvE tuning. A strength of one represents one victim's full
// health before resistance, never an input from the gun or its owner.
struct Potency
{
    float first{.36f}, second{.64f}, third{.96f}, awakened{1.5f};
    float impact{.10f}, support{.14f}, focused{.18f};
    float elite{.20f}, special{.05f}, boss{.0035f}, wall{.02f};
    constexpr float Tier(int level) const noexcept
    { return level>=4 ? awakened : level==3 ? third : level==2 ? second : first; }
    bool operator==(const Potency&) const = default;
};
struct Config
{
    Potency power;
    GC_FX_REGISTRY(GC_FX_OBJECT)
    bool operator==(const Config&) const = default;
};
#undef GC_FX_LEVEL
#undef GC_FX_PARAM
#undef GC_FX_OBJECT

#define GC_FX_LEVEL(name, l1, l2, l3, lo, hi, integral) \
    if (!visitor(Field{"lv1_" #name, lo, hi, l1, integral}, row.name.first) || \
        !visitor(Field{"lv2_" #name, lo, hi, l2, integral}, row.name.second) || \
        !visitor(Field{"lv3_" #name, lo, hi, l3, integral}, row.name.third)) return false;
#define GC_FX_PARAM(name, value, lo, hi, integral) \
    if (!visitor(Field{#name, lo, hi, value, integral}, row.name)) return false;
#define GC_FX_CASE(id, type, member, schema) \
    case id: { auto& row = config.member; schema(GC_FX_LEVEL, GC_FX_PARAM) return true; }
template<class ConfigRef, class Visitor>
bool Visit(ConfigRef& config, int id, Visitor&& visitor)
{
    switch (id)
    {
        GC_FX_REGISTRY(GC_FX_CASE)
    default: return false;
    }
}
#undef GC_FX_LEVEL
#undef GC_FX_PARAM
#undef GC_FX_CASE
enum class EffectId : int
{
#define GC_FX_EFFECT_ID(id, type, member, schema) type = id,
    GC_FX_REGISTRY(GC_FX_EFFECT_ID)
#undef GC_FX_EFFECT_ID
};
#undef GC_FX_REGISTRY
#undef GC_FX_ARC
#undef GC_FX_CRYO
#undef GC_FX_ACID
#undef GC_FX_BLAST
#undef GC_FX_GRAVITY
#undef GC_FX_BEHEAD
#undef GC_FX_FURY
#undef GC_FX_PACT
#undef GC_FX_FIRE
#undef GC_FX_PLAGUE
#undef GC_FX_HOLY
#undef GC_FX_MIDAS
#undef GC_FX_NANO
#undef GC_FX_MARK
#undef GC_FX_SHOCK
#undef GC_FX_BOUNCE
#undef GC_FX_PIERCE
#undef GC_FX_SPLIT
#undef GC_FX_EXECUTE
#undef GC_FX_FINAL
#undef GC_FX_OVERCLOCK
#undef GC_FX_BEAM
#undef GC_FX_ROULETTE
#undef GC_FX_BOMB
#undef GC_FX_LASER
#undef GC_FX_DEATH_RAY

inline bool Valid(const Config& config)
{
    for (int id = 1; id <= int(EffectId::DeathRayRound); ++id)
        if (!Visit(config, id, [](const Field& field, float value)
            {
                return std::isfinite(value) && value >= field.minimum && value <= field.maximum &&
                    (!field.integer || std::trunc(value) == value);
            })) return false;
    const auto& p=config.power;
    return config.laser.width.first < config.laser.width.second &&
        config.laser.width.second < config.laser.width.third &&
        config.deathRay.width.first < config.deathRay.width.second &&
        config.deathRay.width.second < config.deathRay.width.third &&
        p.first<=p.second && p.second<=p.third && p.third<=p.awakened &&
        config.roulette.a_floor <= config.roulette.ceiling.third &&
        config.behead.b_focus <= config.behead.stacks && config.pact.a_duration <= config.pact.a_cooldown;
}
}
