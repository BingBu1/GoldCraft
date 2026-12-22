// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "scenario_boss_hit_effect.h"
#include "../core/scenario_messages.h"
#include "../../../scenario/bosses/boss_hit.hpp"
#include "../../../scenario/core/config.hpp"

#include <cmath>

#pragma clang fp contract(off)

namespace
{
// User decision 2026-11-07 (replaces the CSO lobby's regional policy).
cvar_t csol_red_blood{"csol_red_blood", "1", FCVAR_SERVER};
bool registered{};
}

void CSOL_InitBossHitEffect()
{
    if (registered) return;
    CVAR_REGISTER(&csol_red_blood);
    registered = true;
}

bool CSOL_BossRedBloodEnabled() { return registered && csol_red_blood.value != 0.0f; }

bool CSOL_BossHitEffect(const CCSOLScenarioMessages& messages, CBasePlayer& player,
    csol::scenario::ConfigError& error)
{
    // 113E7AE3..113E7AF8 (vt30 call at 113E7AF6): the gate; disabled means no TE and no blood screen.
    if (!CSOL_BossRedBloodEnabled()) return true;
    // 113E7B24..113E7B63 (csol::scenario::boss_hit::Position).
    const Vector origin = player.pev->origin;
    const auto planned = csol::scenario::boss_hit::Position({origin.x, origin.y, origin.z}, player.pev->angles.y);
    const Vector position(planned[0], planned[1], planned[2]);
    if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z))
    { error.message = "boss hit effect position is not finite"; return false; }
    // 113E7B6A..113E7BC9: MSG_PVS TE115 {coords, BYTE 8} -> CsoMonFX Blood, size 8.
    const float wire[3]{position.x, position.y, position.z};
    if (!messages.SendMonsterHit(wire, false, 8))
    { error.message = "boss hit blood message failed"; return false; }
    // 113E7BE0..113E7BF5: MSG_ONE MPToCL {50} to the hit player.
    if (!messages.SendBloodScreen(player.edict()))
    { error.message = "boss hit blood-screen message failed"; return false; }
    return true;
}
