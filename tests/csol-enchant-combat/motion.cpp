// SPDX-License-Identifier: GPL-3.0-or-later
// Compile with the server's x86 SDK include paths and definitions.
#include "precompiled.h"
#include "../../native/csol/server/scenario/monsters/scenario_monster_speed.h"
#include <cstdio>

// The server precompiled header references this process-wide SDK switch.
bool g_bAllowedCSBot{};

int main()
{
    int count{};
    for (int iteration = 0; iteration < 500; ++iteration)
    {
        // Combine forward, reverse, strafe, zero and sub-unit components with
        // rising and falling Z values. Always start with a fresh steering step.
        const Vector source{(iteration - 250) * 1.125f,
            ((iteration * 73) % 499 - 249) * .625f, (iteration % 95 - 47) * 7.25f};
        for (float factor : {1.f, .65f, 1.5f, 0.f})
        {
            Vector tick = source;
            CSOLMonsterSpeedState::ApplyEnchantSpeed(tick, factor);
            if (tick.x != source.x * factor || tick.y != source.y * factor || tick.z != source.z)
                return 1;
            ++count;
        }
    }
    std::printf("combat ground movement checks=%d\n", count);
}
