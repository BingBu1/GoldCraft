// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/server/scenario/special/scp682_regeneration.h"
#include <cmath>
#include <cstdio>

namespace
{
struct Fight
{
    explicit Fight(float max = 10000.f) : maximum(max), health(max * .7f) { regen.Reset(100.f); }

    void Hit(float now, float damage)
    {
        regen.Advance(now, health, maximum);
        health -= damage;
        regen.RecordDamage(now, damage, maximum);
    }

    bool Advance(float now)
    {
        return regen.Advance(now, health, maximum);
    }

    float Gain(float now)
    {
        const float before = health;
        regen.Advance(now, health, maximum);
        return health - before;
    }

    csol::special::Scp682Regeneration regen;
    float maximum, health;
};

int checks{}, failures{};
void Expect(const char* name, float actual, float expected)
{
    ++checks;
    if (std::isfinite(actual) && std::abs(actual - expected) <= .01f) return;
    ++failures;
    std::printf("%s: expected %.3f, got %.3f\n", name, expected, actual);
}
}

int main()
{
    Fight split;
    split.Hit(100, 1);
    split.Hit(101.875f, 600);
    split.Hit(102.125f, 400);
    Expect("two close hits across the old bucket boundary", split.Gain(103.125f), 100);
    Expect("remainder of suppressed healing", split.Gain(104.625f), 150);
    Expect("ordinary healing until four seconds", split.Gain(106.125f), 300);
    Expect("out-of-combat healing", split.Gain(107.125f), 500);

    Fight solo;
    solo.Hit(100, 1000);
    Expect("one burst, all three rates in one delayed think", solo.Gain(105), 1050);
    Expect("same timestamp cannot heal twice", solo.Gain(105), 0);

    Fight cutoff;
    cutoff.Hit(100, 600);
    cutoff.Hit(102, 400);
    Expect("damage exactly two seconds old has expired", cutoff.Gain(103), 200);

    Fight inside;
    inside.Hit(100, 600);
    inside.Hit(101.999f, 400);
    Expect("damage just inside the window counts", inside.Gain(102.999f), 100);

    Fight scaled(20000);
    scaled.Hit(100, 1000);
    Expect("threshold scales with maximum health", scaled.Gain(100.5f), 200);
    scaled.Hit(101, 1000);
    Expect("scaled threshold hit exactly", scaled.Gain(102), 200);

    Fight renew;
    renew.Hit(100, 500);
    renew.Hit(100, 500);
    renew.Hit(101, 999);
    Expect("same-frame hits add and prior threshold is spent once", renew.Gain(103), 250);
    renew.Hit(103, 1);
    Expect("spent damage cannot refresh suppression", renew.Gain(103.5f), 100);
    renew.Hit(103.5f, 999);
    Expect("a fresh burst may suppress again", renew.Gain(104.5f), 100);

    Fight other;
    other.Hit(100, 800);
    Fight another;
    another.Hit(100, 200);
    Expect("separate monsters have separate damage", another.Gain(101), 200);
    other.regen.Reset(100.5f);
    other.Hit(101, 200);
    Expect("new life discards all past hits", other.Gain(102), 200);

    Fight dense;
    for (int i = 0; i < 640; ++i) dense.Hit(100 + i / 1024.f, 1);
    for (int i = 0; i < 128; ++i) dense.Hit(102 + i / 1024.f, 1);
    dense.Hit(102.125f, 361);
    Expect("expire the oldest hits, keep all others at high event rates", dense.Gain(103.125f), 100);

    Fight late;
    late.Hit(102, 1000);
    late.Hit(101.75f, 1000);
    Expect("older callback cannot shorten an active interval", late.Gain(104.5f), 250);

    Fight cue;
    Expect("fresh entity has no fast recovery cue", cue.Advance(105), false);
    cue.Hit(106, 2000);
    Expect("suppression is silent", cue.Advance(108.5f), false);
    Expect("normal recovery is silent at the four-second boundary", cue.Advance(110), false);
    Expect("first actual fast gain signals once", cue.Advance(110.075f), true);
    Expect("same think cannot replay a cue", cue.Advance(110.075f), false);
    Expect("ongoing fast recovery is silent", cue.Advance(110.25f), false);
    cue.Hit(111, 1000);
    Expect("new injury restarts the waiting period", cue.Advance(114.99f), false);
    Expect("a new fast recovery can signal", cue.Advance(115.2f), true);
    cue.Hit(116, 1500);
    cue.regen.Reset(117);
    Expect("new life discards a pending cue", cue.Advance(123), false);

    Fight slight;
    slight.health = slight.maximum;
    slight.Hit(100, 100);
    Expect("ordinary healing fills a small injury before a delayed think", slight.Advance(106), false);
    slight.Hit(107, 2000);
    slight.health = 0;
    Expect("dead entity cannot signal", slight.Advance(113), false);
    Fight delayed;
    delayed.health = delayed.maximum;
    delayed.Hit(100, 1100);
    Expect("late think finishing with fast healing still signals once", delayed.Advance(115), true);
    Expect("full health after the cue stays silent", delayed.Advance(120), false);

    Fight limits;
    limits.health = limits.maximum - 10;
    Expect("health capped at maximum", limits.Gain(105), 10);
    limits.health = 0;
    Expect("zero health stays zero", limits.Gain(106), 0);

    std::printf("regeneration checks=%d failures=%d\n", checks, failures);
    return failures ? 1 : 0;
}
