// SPDX-License-Identifier: GPL-3.0-or-later
// Original player poison status (MP 39f962f3..., see
// docs/2026-11-07_实现-狄奥妮玩家中毒状态-report.md).
#include "precompiled.h"
#include "scenario_player_runtime.h"

#include <algorithm>
#include <cmath>

#pragma clang fp contract(off)

namespace poison = csol::scenario::poison;

bool CCSOLScenarioPlayerRuntime::AnyProtectionActive(const EHANDLE& handle, float now) const
{
    const auto state = Resolve(handle);
    if (!state) return false;
    // 107D2FF0: expiry > 0 && now >= expiry rejects; otherwise byte +21.
    return std::any_of(state->buffs.begin(), state->buffs.end(),
        [now](const CSOLScenarioStatBuff& buff) { return buff.protection && buff.Active(now); });
}

void CCSOLScenarioPlayerRuntime::RemovePoisonLabels(CSOLScenarioPlayerRuntimeState& state)
{
    // 107D19B0 removes every entry whose +14 extra key equals +2014 and only
    // marks the list dirty when something was removed (RemoveSkillLabel).
    const auto labels = std::move(state.poisonLabels);
    state.poisonLabels.clear();
    for (const auto label : labels) RemoveSkillLabel(state.player, label);
}

bool CCSOLScenarioPlayerRuntime::ApplyPoison(const EHANDLE& handle, std::uint8_t damage,
    std::uint8_t seconds, csol::scenario::ConfigError& error)
{
    const auto keepAlive = shared_from_this();
    const auto state = Resolve(handle);
    if (!state) { error.message = "player poison target has no scenario runtime state"; return false; }
    const bool label = poison::Apply(state->poison, damage, seconds);
    if (!label) return true;
    // 114EEA55: 107CE1F0(style 0, type 9, FLT_MAX, +2014). Spawn allocated
    // +2014 before any poison, so the group stays 0 and the key is owned here.
    const auto id = InstallSkillLabel(handle, 9, 0, -1.0f);
    if (!id) { error.message = "player poison status label could not be installed"; return false; }
    state->poisonLabels.push_back(id);
    return true;
}

bool CCSOLScenarioPlayerRuntime::MarkPoisonScreen(const EHANDLE& handle, std::uint8_t subtype)
{
    const auto state = Resolve(handle);
    if (!state) return false;
    switch (subtype)
    {
    case 0x4B: state->poison.screen4B = true; return true;
    case 0x52: state->poison.screen52 = true; return true;
    case 0x57: state->poison.screen57 = true; return true;
    default: return false;
    }
}

bool CCSOLScenarioPlayerRuntime::UpdatePoison(CSOLPlayerRecoveryCall& call,
    const std::shared_ptr<CSOLScenarioPlayerRuntimeState>& state, csol::scenario::ConfigError& error)
{
    const auto keepAlive = shared_from_this();
    // 114FF1A9: odd +2EC0 skips the whole block, so poison ticks once per second.
    if (state->statusTickCount & 1) return true;
    // 114FF1B6/114FF1C5: no remaining poison, or protection, skips to 114FF452
    // without any of the screen messages.
    if (state->poison.remaining == 0) return true;
    auto* player = call.Current();
    if (!player || !player->pev || Resolve(state->player) != state || !gpGlobals) return false;
    if (AnyProtectionActive(state->player, gpGlobals->time)) return true;
    // 114FF1F7: +21F2 enters a regeneration-delay branch (114FF204..114FF2FE)
    // that this host has not reconstructed. Fail before mutating health.
    if (state->profile.weaponEffectsBlocked21F2 != 0)
    { error.message = "player poison +21F2 branch (MP 114FF204) is not reconstructed"; return false; }
    const auto step = poison::Tick(state->poison, player->pev->health, false);
    player->pev->health = step.health; // 114FF1EF / 114FF34B: direct pev write, no TakeDamage.
    if (step.removeLabel) RemovePoisonLabels(*state);
    if (call.Current() != player || Resolve(state->player) != state) return false;
    // 114FF3AA..114FF452: one MSG_ONE MPToCL per set flag, in this order.
    const std::uint8_t subtypes[]{0x4B, 0x52, 0x57};
    const bool flags[]{state->poison.screen4B, state->poison.screen52, state->poison.screen57};
    for (std::size_t index = 0; index < 3; ++index)
    {
        if (!flags[index]) continue;
        auto* entity = player->edict();
        if (!entity || !m_session->Messages().SendPoisonScreen(entity, subtypes[index]))
        { error.message = "player poison screen message failed"; return false; }
        if (call.Current() != player || Resolve(state->player) != state) return false;
    }
    return true;
}
