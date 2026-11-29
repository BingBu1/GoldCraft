// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../../scenario/custom/phase.hpp"
#include <array>

class CCSOLScenarioSession;

// Owned by one gameplay session and reset by BeginRound, including replay.
struct CSOLSpecialDirector
{
    void Update(CCSOLScenarioSession& session, csol::scenario::custom::Phase phase, int aliveCtCount);
    float nextCheck{}, nextSpawn{}, nextSiren{}, warningEnds{};
    std::array<float, 3> warningFeet{};
    bool warningStanding{};
};
