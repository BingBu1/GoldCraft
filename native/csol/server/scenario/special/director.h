// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../../scenario/custom/phase.hpp"

class CCSOLScenarioSession;

// Owned by one gameplay session and reset by BeginRound, including replay.
struct CSOLSpecialDirector
{
    void Update(CCSOLScenarioSession& session, csol::scenario::custom::Phase phase, int aliveCtCount);
    float nextCheck{}, nextSpawn{};
};
