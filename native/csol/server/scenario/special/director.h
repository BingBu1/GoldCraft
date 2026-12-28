// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../../scenario/custom/phase.hpp"
#include <array>

class CCSOLScenarioSession;

// Only a pending cooldown may outlive a survival wave. A warning belongs
// to one round's players, route and brush state, even when the site still fits.
struct CSOLSpecialDirector
{
    void Update(CCSOLScenarioSession& session, csol::scenario::custom::Phase phase, int aliveCtCount);
    void BeginRound(bool advancingSurvival) noexcept
    {
        const float remaining = !advancingSurvival || !nextSiren ? -1.f :
            warningEnds || nextSiren <= lastActive ? 0.f : nextSiren - lastActive;
        *this = {};
        resumeSiren = remaining;
    }
    void ActiveFrame(float now) noexcept
    {
        lastActive = now;
        if (resumeSiren < 0) return;
        nextSiren = now + resumeSiren;
        resumeSiren = -1;
    }
    float nextCheck{}, nextSpawn{}, nextSiren{}, warningEnds{};
    float lastActive{}, resumeSiren{-1};
    unsigned warningRotation{};
    std::array<float, 3> warningFeet{};
    bool warningStanding{};
};
