// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/server/scenario/special/raid_rules.hpp"
#include "../../native/csol/server/scenario/special/siren_weapon.hpp"
#include "../../native/csol/server/scenario/special/scp682_regeneration.h"
#include "../../native/csol/server/ammo_enchant_state.hpp"
#include "../../native/csol/server/custom/ammo_enchant_config.hpp"
#include "../../native/csol/client/scenario/core/enchant_cache.hpp"
#include <cstdio>
#include <cstdlib>

namespace
{
using namespace csol::raid;
unsigned checks;
void Check(bool pass, int line)
{
    if (!pass)
    {
        std::fprintf(stderr, "raid check failed on line %d\n", line);
        std::exit(1);
    }
    ++checks;
}
#define CHECK(...) Check((__VA_ARGS__), __LINE__)

void Adaptation()
{
    for (int remaining = 1; remaining <= 10000; ++remaining)
    {
        Shell resumed;
        resumed.armored = true;
        resumed.vulnerableUntil = 100;
        resumed.damage[1] = 800;
        resumed.ResumeAt(float(remaining), 10000);
        CHECK(!resumed.armored && !resumed.Down(1) && !resumed.damage[1]);
        CHECK(resumed.Floor(10000) < remaining && resumed.Floor(10000) + 2500 >= remaining);
        float shot = 1;
        resumed.Apply(shot, float(remaining), 10000, 1, Type::Shot, true, false);
        CHECK(shot == 1);
    }
    Shell shell;
    using Change = Shell::Change;
    float hp = 10000.f;
    auto hit = [&](float time, Type type, float amount, Change expected, bool direct = true, bool heavy = false)
    {
        CHECK(shell.Apply(amount, hp, 10000, time, type, direct, heavy) == expected);
        hp -= amount;
        return amount;
    };
    hit(0, Type::Heat, 1500, Change::None);
    CHECK(hit(.1f, Type::Shot, 20000, Change::Adapt) == 1000);
    CHECK(hp == 7500 && shell.adapted == Type::Heat && shell.stage == 1);
    CHECK(hit(1, Type::Heat, 800, Change::None) == 200);
    CHECK(hit(2, Type::Acid, 100, Change::None, false) == 100);
    CHECK(hit(4, Type::Cold, 50000, Change::None) == 950);
    CHECK(hit(4, Type::Shot, 100, Change::None) == 0);
    CHECK(hit(5, Type::Current, 150, Change::Break) == 300);
    CHECK(!shell.armored && shell.Down(9.999f) && !shell.Down(10));
    CHECK(hit(6, Type::Cold, 80000, Change::None) == 950);
    CHECK(hp == 5000 && shell.stage == 1 && shell.Recover(hp, 10000, 9) == Change::None);
    CHECK(shell.Recover(hp, 10000, 10) == Change::Adapt && shell.adapted == Type::Cold);
    CHECK(hit(11, Type::Blast, 100, Change::None, false, true) == 100);
    CHECK(hit(12, Type::Blast, 100, Change::None, true, false) == 100);
    CHECK(hit(13, Type::Blade, 60, Change::Break, true, true) == 120);
    CHECK(hit(18, Type::Shot, 8000, Change::Adapt) == 2180);
    CHECK(hp == 2500 && shell.stage == 3 && shell.adapted == Type::Shot);
    CHECK(hit(18, Type::Shot, 999999, Change::None) == 1250);
    CHECK(hit(18, Type::Blast, 9999, Change::Break, true, true) == 1250 && hp == 0);
    CHECK(shell.Recover(0, 10000, 30) == Change::None);
    csol::special::Scp682Regeneration regen;
    regen.Reset(0);
    hp = 5000;
    regen.RecordDamage(0, 2500, 10000);
    regen.Pause(5);
    regen.Advance(5, hp, 10000);
    CHECK(hp == 5000);
    regen.Advance(6, hp, 10000);
    CHECK(hp == 5500);
}

void Signals()
{
    Horns head;
    CHECK(!head.Window(25.99f, 60) && head.Window(26, 60) && !head.Window(60, 60));
    CHECK(!head.Strike(0, 299, 12000) && head.Strike(0, 1, 12000));
    CHECK(!head.Strike(0, 1500, 12000) && head.Range(800) == 400 && head.Armor() == .72f);
    CHECK(head.Strike(1, 300, 12000) && !head.Window(32, 60));
    CHECK(head.Range(800) == 0 && head.Armor() == 1.25f);
    for (int a : {1, 2, 3, 9, 10, 15, 22, 25})
    {
        for (int b : {1, 2, 3, 9, 10, 15, 22, 25})
        {
            Reaction react;
            CHECK(!react.Apply(Element(a), 0));
            CHECK(!react.Apply(Type::Shot, 1));
            CHECK(react.Apply(Element(b), 2) == (Element(a) != Element(b)));
            CHECK(!react.Apply(Element(a), 5));
        }
    }
}

void SirenSalvage()
{
    SirenWeapon weapon;
    CHECK(SirenWeapon::BaseDamage == 1200.f);
    using Action = SirenWeapon::Action;
    CHECK(weapon.energy == 100 && weapon.Tick(0, true, false) == Action::None);
    weapon.Draw(0, true);
    CHECK(weapon.Tick(.2f, true, false) == Action::None);
    CHECK(weapon.Tick(.4f, true, false) == Action::Idle);
    CHECK(weapon.Tick(.5f, true, false) == Action::None);
    CHECK(weapon.Tick(.6f, false, true) == Action::Return);
    weapon.Holster();
    weapon.Draw(1, false);
    CHECK(weapon.Tick(1.5f, true, false) == Action::Slap);
    weapon.Holster();
    CHECK(weapon.Tick(1.9f, true, false) == Action::None && weapon.energy == 100);

    weapon.Draw(2, false);
    float impact{};
    for (int shot = 0; shot < 5; ++shot)
    {
        const float time = 2.5f + shot * .9f;
        CHECK(weapon.Tick(time, true, false) == Action::Slap && weapon.Committed());
        CHECK(weapon.Tick(time + .29f, false, true) == Action::None && weapon.energy == 100 - shot * 20);
        impact = time + SirenWeapon::ImpactTime;
        CHECK(weapon.Tick(impact, true, false) == Action::Pulse && weapon.energy == 80 - shot * 20);
        CHECK(weapon.Tick(impact, true, false) == Action::None);
        CHECK(weapon.Tick(time + .83f, false, true) == Action::None);
        CHECK(weapon.Tick(time + .84f, false, false) == Action::Idle && !weapon.Committed());
    }
    CHECK(weapon.Tick(impact + .9f, true, false) == Action::None && weapon.energy == 0);
    for (int second = 1; second <= 4; ++second)
    {
        CHECK(weapon.Tick(impact + second, true, false) == Action::None);
        CHECK(weapon.energy == second * 5);
    }
    CHECK(weapon.Tick(impact + 4.1f, false, false) == Action::None);
    CHECK(weapon.Tick(impact + 4.2f, true, false) == Action::Slap);
    CHECK(weapon.Tick(impact + 4.6f, false, false) == Action::Pulse && weapon.energy == 0);
    weapon.Tick(impact + 6.7f, false, false);
    CHECK(weapon.energy == 10);
    weapon.Holster();
    CHECK(weapon.Tick(44, true, false) == Action::None && weapon.energy == 10);
    weapon.Draw(45, false);
    CHECK(weapon.Tick(45.5f, true, false) == Action::Idle && weapon.energy == 10);
    CHECK(weapon.Tick(46, false, false) == Action::None && weapon.energy == 15);
    CHECK(weapon.Tick(46.9f, true, false) == Action::None && weapon.energy == 15);
    CHECK(weapon.Tick(47, false, false) == Action::None && weapon.energy == 20);
    CHECK(weapon.Tick(48, true, false, false) == Action::None);
    CHECK(weapon.Tick(90, true, false) == Action::None && weapon.energy == 100);
}

void RoundTiming()
{
    for (int seconds : {60, 90, 120, 150, 180, 320})
        for (int count : {1, 2})
            for (int r = 0; r <= 100; ++r)
            {
                RiftClock clock;
                clock.Start(15, float(seconds), count, r * .01f);
                CHECK(!clock.Due(15) && clock.Due(clock.first));
                CHECK(clock.first + clock.duration + .6f < clock.second);
                CHECK(clock.first < clock.altar && clock.altar < clock.second);
                CHECK(clock.second < 15 + seconds);
                if (seconds >= 120) CHECK(clock.altar + 60 < 15 + seconds);
                clock.Spawned();
                CHECK(!clock.Due(clock.altar));
                CHECK(clock.Due(clock.second) == (count == 2));
                if (count == 2) clock.Spawned();
                CHECK(!clock.Due(10000));
            }
    CHECK(DropHeight(0, 80) == 80 && DropHeight(.5f, 80) == 60 && DropHeight(1.01f, 80) == 0);
    CoreCharge core;
    CHECK(core.Update(1, false, true) && core.reserve == 91);
    CHECK(core.Update(3, true, true) && core.reserve == 100);
    CHECK(!core.Update(50, false, false) && core.reserve == 0);
    CHECK(Linked(450 * 450) && !Linked(450 * 450 + 1));
}

void Contracts()
{
    Offer offer;
    offer.Press(1);
    CHECK(!offer.Release(1.1f) && offer.selection == Deal::Blood);
    offer.Press(2);
    CHECK(offer.Release(2.1f) && offer.selection == Deal::Link);
    offer.Press(3);
    CHECK(offer.Release(3.1f) && offer.selection == Deal::Forge && Price == 50);
    offer.Press(4);
    CHECK(!offer.Confirm(5.19f) && offer.Confirm(5.21f) && !offer.Confirm(6));
    CHECK(!offer.Release(6) && offer.selection == Deal::Forge);
    offer.Press(16);
    CHECK(offer.selection == Deal::Blood && !offer.Confirm(25));

    namespace e = csol::scenario::enchant;
    e::Carry c;
    e::Config cfg;
    c.hands[1] = {25, 1, 0, 7};
    CHECK(e::BloodReward(cfg, c, 2) == 2 && c.hands[1].level == 3 && c.hands[1].awakening);
    CHECK(e::Apply(cfg, c, {1, 2, e::Action::Awaken, 2, 0, false}, [](int) { return 0; }));
    CHECK(c.hands[1].id == 25 && c.hands[1].branch == 2 && c.hands[1].level == 4);
    CHECK(e::BloodReward(cfg, c, 2) == 1 && c.hands[0].id == 1);
    CHECK(e::BloodReward(cfg, c, 1) == 0 && c.tickets == 1);
    csol::client::EnchantCache cache;
    e::Packet start{e::Kind::Reset};
    start.enabled = true;
    cache.Apply(start);
    cache.Observe(1, 0, 0, 100, 13, 28);
    e::Packet self{e::Kind::Self};
    self.player = 1;
    self.viewmodel = 13;
    cache.Apply(self);
    e::Packet rate{e::Kind::Hud};
    rate.player = 1;
    rate.hud = {0, 0, 0, 28, PurifierInterval, 1.f};
    cache.Apply(rate);
    CHECK(!cache.Equipped() && cache.players[1].hud.shotTime == .75f);
    self.viewmodel = 0;
    cache.Apply(self);
    cache.Apply(rate);
    CHECK(cache.players[1].hud.shotTime == 1.f && cache.armed == 0);
    const auto receive = [&](const e::Packet& input)
    {
        e::Packet packet{};
        CHECK(e::Decode(e::Encode(input).Data(), packet));
        cache.Apply(packet);
    };
    receive(start);
    self.viewmodel = 13;
    receive(self);
    receive(rate);
    CHECK(cache.enabled && !cache.glint && !cache.Equipped() && !cache.armed);
    CHECK(cache.players[1].hud.shotTime == .75f && cache.players[1].hud.weapon == 28);
    CHECK(cache.players[2].hud.shotTime == 1.f);
    receive(e::Packet{e::Kind::Reset});
    CHECK(!cache.enabled && cache.players[1].hud.shotTime == 1.f && !cache.players[1].detailed);
    receive(rate);
    CHECK(cache.players[1].hud.shotTime == 1.f && !cache.armed);
}
}

int main()
{
    Adaptation();
    Signals();
    SirenSalvage();
    RoundTiming();
    Contracts();
    std::printf("raid: %u checks passed\n", checks);
}
