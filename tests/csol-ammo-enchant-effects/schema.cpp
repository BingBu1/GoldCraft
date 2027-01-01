// SPDX-License-Identifier: GPL-3.0-or-later
#include "native/csol/server/ammo_enchant_effects_config.hpp"
#include <cstdio>
#include <limits>
#include <set>
#include <string_view>

namespace fx = csol::scenario::enchant::fx;
int main()
{
    int failures{}, checks{}, fields{};
    const auto check = [&](bool ok, int id = 0, const char* key = "")
    {
        ++checks;
        if (!ok) { ++failures; std::printf("FAILED %d %s\n", id, key); }
    };
    fx::Config cfg{};
    const fx::Config original{};
    check(fx::Valid(cfg));
    for (int id = 1; id <= 26; ++id)
    {
        std::set<std::string_view> keys;
        bool lv1{}, lv2{}, lv3{}, a{}, b{};
        check(fx::Visit(cfg,id,[&](const fx::Field& f, float& value)
        {
            ++fields;
            check(keys.insert(f.key).second,id,f.key);
            const std::string_view name = f.key;
            lv1 |= name.starts_with("lv1_");
            lv2 |= name.starts_with("lv2_");
            lv3 |= name.starts_with("lv3_");
            a |= name.starts_with("a_"); b |= name.starts_with("b_");
            check(value == f.initial && value >= f.minimum && value <= f.maximum,id,f.key);
            value = f.minimum - 1;
            check(!fx::Valid(cfg),id,f.key);
            value = f.maximum + 1;
            check(!fx::Valid(cfg),id,f.key);
            value = std::numeric_limits<float>::quiet_NaN();
            check(!fx::Valid(cfg),id,f.key);
            if (f.integer)
            {
                value = f.minimum + .5f;
                check(!fx::Valid(cfg),id,f.key);
            }
            value = f.initial;
            return true;
        }),id);
        check(lv1 && lv2 && lv3 && a && b,id);
        check(cfg == original,id);
        int calls{};
        check(!fx::Visit(original,id,[&](const fx::Field&,const float&) { ++calls; return false; }) && calls==1,id);
    }
    for(int id: {0,27,-1}) check(!fx::Visit(original,id,[](const auto&,float) { return true; }));
    check(original.midas.coins[4] == 1.15f && original.bomb.a_generations == 2);
    check(original.pierce.distance == 600 && original.roulette.damage[4] == 10);
    cfg.deathRay.width.second=cfg.deathRay.width.first;
    check(!fx::Valid(cfg));
    cfg=original;
    cfg.laser.width.second=cfg.laser.width.first;
    check(!fx::Valid(cfg));
    cfg=original;
    cfg.pact.a_duration=10; cfg.pact.a_cooldown=5;
    check(!fx::Valid(cfg));
    std::printf("effects schema: 26 ids, %d fields, %d checks, %d failed\n", fields,checks,failures);
    return failures ? 1 : 0;
}
