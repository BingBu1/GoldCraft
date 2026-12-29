// SPDX-License-Identifier: GPL-3.0-or-later
#include "native/csol/scenario/custom/standalone_stamina_state.hpp"
#include "native/csol/scenario/custom/enchant_kick.hpp"
#include "native/csol/server/ammo_enchant_player.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

// The tag intentionally requires identity only. The actual binding in the
// server translates the exact DMG_CRUSH | DMG_NEVERGIB mask before Enter.
struct entvars_s {};

namespace
{
using namespace csol::scenario;
int checks;
void Check(bool condition, int line)
{
    ++checks;
    if (condition) return;
    std::fprintf(stderr, "Enchant player check failed at line %d\n", line);
    std::exit(1);
}
#define CHECK(expr) Check(bool(expr), __LINE__)
constexpr float bad = std::numeric_limits<float>::quiet_NaN();

void Stamina()
{
    using namespace custom;
    StandaloneStaminaState state;
    StandaloneStaminaConfig config;
    config.recovery.maximum = 100;
    config.recovery.delay = 1;
    config.kickCost = 10;
    const LifeKey key{{101, 3}, 17};
    CHECK(state.Begin(key, Phase::Night, 1.f, config));
    CHECK(!state.CreditEnchant({{102, 3}, 17}, 25));
    CHECK(!state.CreditEnchant({{101, 4}, 17}, 25));
    CHECK(!state.CreditEnchant({{101, 3}, 18}, 25));
    CHECK(!state.CreditEnchant(key, -1));
    CHECK(!state.CreditEnchant(key, bad));
    CHECK(!state.CreditEnchant(key, 0));
    CHECK(!state.CreditEnchant(key, std::numeric_limits<float>::infinity()));
    CHECK(!state.CreditKill(key, 19) && !state.CreditKill(key, 31));
    CHECK(state.DebitKick(key));
    CHECK(state.CreditEnchant(key, 2) == 2);
    CHECK(state.CreditEnchant(key, 6) == 6);
    CHECK(state.CreditEnchant(key, 10) == 2);
    CHECK(state.CreditEnchant(key, 25) == 0);
    const auto tick = state.Step(key, 1, 3.f, .01f);
    CHECK(tick && tick->amount == 100 && tick->nextCycle == 4.f && !state.RecoveryVoice());
    CHECK(state.DebitKick(key));
    CHECK(state.Configure(key, config, Phase::Noon));
    CHECK(state.CanKick(key) && state.View(key)->infinite);
    CHECK(!state.CreditEnchant(key, 9999));
    CHECK(state.DebitKick(key));
    CHECK(state.View(key)->amount == 90);
    CHECK(state.Configure(key, config, Phase::Dusk));
    CHECK(state.View(key)->maximum == 150 && !state.View(key)->infinite);
    CHECK(state.CreditEnchant(key, 25) == 25);
    CHECK(state.CreditKill(key, 20) == 20);
    CHECK(state.CreditEnchant(key, 9999) == 15);
    CHECK(state.Configure(key, config, Phase::Night));
    for (int i = 0; i < 10; ++i) CHECK(state.DebitKick(key));
    CHECK(!state.CanKick(key) && state.View(key)->exhausted);
    CHECK(state.CreditEnchant(key, 10) == 10);
    CHECK(state.CanKick(key) && !state.View(key)->exhausted && !state.RecoveryVoice());
    CHECK(state.Retire(key));
    CHECK(!state.CreditEnchant(key, 25));
    CHECK(!state.Begin(key, Phase::Night, 4.f, config));
    const LifeKey next{{101, 3}, 18};
    CHECK(state.Begin(next, Phase::Night, 4.f, config));
    CHECK(!state.CreditEnchant(key, 25));
    CHECK(state.View(next)->amount == 100);
}

void Kick()
{
    enchant::KickRecovery speed;
    float rate = 1.f;
    const float duration = 256.f / human_kick::PlayerFrameRate;
    CHECK(!speed.Grant(bad, .22f, 3));
    CHECK(!speed.Grant(1, -.1f, 3));
    CHECK(!speed.Grant(1, .22f, bad));
    CHECK(!speed.Grant(1, .6f, 3));
    CHECK(!speed.Pending());
    CHECK(speed.Grant(1, .22f, 3));
    CHECK(speed.Grant(1.5f, .22f, 3));
    speed.Apply(4.f, true, rate);
    CHECK(speed.Applied() && !speed.Pending());
    CHECK(std::fabs(duration / rate - (duration - .22f)) < .00001f);
    const float current = rate;
    CHECK(speed.Grant(4.1f, .22f, 3));
    speed.Apply(4.1f, true, rate);
    CHECK(rate == current && speed.Pending());
    speed.Finish(rate);
    CHECK(rate == 1 && speed.Pending() && !speed.Applied());
    speed.Apply(4.2f, true, rate);
    CHECK(rate == current && !speed.Pending());
    speed.Cancel(rate);
    CHECK(rate == 1 && !speed.Applied() && !speed.Pending());
    CHECK(speed.Grant(4.f, .5f, 3));
    speed.Apply(7.f, true, rate);
    CHECK(rate == 1 && !speed.Pending());
    CHECK(speed.Grant(4.f, .5f, 3));
    speed.Apply(5.f, false, rate);
    CHECK(rate == 1 && !speed.Pending());
    CHECK(speed.Grant(4.f, .5f, 3));
    speed.Apply(5.f, true, rate);
    CHECK(std::fabs(duration / rate - (duration - .5f)) < .00001f);
    rate = .75f;
    speed.Finish(rate);
    CHECK(rate == .75f);
    human_kick::Clock clock;
    CHECK(clock.BeginEmergency(5.f));
    CHECK(!clock.BeginEmergency(5.1f) && clock.Remaining(5.1f) == 0);
    clock.Finish();
    CHECK(clock.BeginEmergency(5.2f));
}

void Swallow()
{
    using Hit = CSOLAmmoEnchantIncoming;
    entvars_s source, victim, other;
    const auto matched = [&] { return Hit::Swallowed(&victim, &source, &source, true); };
    CHECK(!matched());
    {
        CSOLAmmoEnchantSwallow operation(&source, &victim);
        CHECK(!matched());
        {
            Hit first;
            first.Enter(&victim, &source, &source, true);
            CHECK(matched());
            CHECK(!Hit::Swallowed(&other, &source, &source, true));
            CHECK(!Hit::Swallowed(&victim, &other, &source, true));
            CHECK(!Hit::Swallowed(&victim, &source, &other, true));
            CHECK(!Hit::Swallowed(&victim, &source, &source, false));
            {
                Hit nested;
                nested.Enter(&victim, &source, &source, true);
                CHECK(!matched());
                {
                    CSOLAmmoEnchantSwallow second(&source, &other);
                    Hit secondHit;
                    secondHit.Enter(&other, &source, &source, true);
                    CHECK(!matched() && Hit::Swallowed(&other, &source, &source, true));
                }
                CHECK(!matched());
            }
            CHECK(matched());
        }
        CHECK(!matched());
        Hit replay;
        replay.Enter(&victim, &source, &source, true);
        CHECK(!matched());
    }
    CHECK(!matched());
    {
        CSOLAmmoEnchantSwallow operation(&source, &victim);
        Hit stomp;
        stomp.Enter(&victim, &source, &source, false);
        CHECK(!matched());
    }
    CHECK(!matched());
}
}

int main()
{
    Stamina();
    Kick();
    Swallow();
    std::printf("PASS %d checks, stamina, emergency kick, nested swallow\n", checks);
}
