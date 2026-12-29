// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "ammo_enchant_player.h"
#include "ammo_enchant.h"
#include "ammo_enchant_effects.h"
#include "scenario/core/game_rules_gate.h"
#include "scenario/core/scenario_breakable_guard.h"
#include "scenario/core/scenario_player_runtime.h"
#include <cmath>

bool CSOLAmmoEnchantIncoming::Block(CBasePlayer& target, const entvars_t* inflictor,
    const entvars_t* attacker, int type)
{
    Enter(target.pev, inflictor, attacker, type == (DMG_CRUSH | DMG_NEVERGIB));
    if (!attacker || !(attacker->flags & FL_CLIENT) || target.m_iTeam != CT) return false;
    if (CSOLAmmoEnchantDamageGuard::Active()) return true;
    const auto* shot = CSOLAmmoEnchantShot::Current();
    return shot && shot->Protects(target, attacker);
}

bool CSOLAmmoEnchantIncoming::Commit(CBasePlayer& target, const entvars_t* inflictor,
    const entvars_t* attacker, int type, float& damage)
{
    // Both equipment tails pass int(damage) to CBaseMonster. Preserve the
    // original fractional value for ordinary logs and all unchanged calls.
    const auto* vars = target.pev;
    if (!vars || target.m_iTeam != CT || target.has_disconnected || vars->deadflag != DEAD_NO ||
        vars->health <= 0 || vars->takedamage == DAMAGE_NO || (vars->flags & (FL_GODMODE | FL_KILLME | FL_DORMANT)) ||
        damage < 1.f || !std::isfinite(damage)) return true;
    const auto whole = std::trunc(damage);
    if (!(whole >= vars->health)) return true;
    const bool swallowed = Swallowed(vars, inflictor, attacker, type == (DMG_CRUSH | DMG_NEVERGIB));
    const auto life = target.m_iNumSpawns;
    const EHANDLE owner(&target);
    const auto applied = csol::scenario::enchant::fx::LethalDamage(target, whole, swallowed);
    // A weapon/slot lookup can re-enter the game even when no pact applies.
    if (!(applied > 0) || !std::isfinite(applied) || !CSOLBreakableScope::Current(nullptr) ||
        owner.Get<CBaseEntity>() != &target || target.m_iNumSpawns != life || target.pev != vars ||
        target.has_disconnected || vars->deadflag != DEAD_NO || vars->health <= 0) return false;
    if (applied != whole) damage = applied;
    return true;
}

void csol::scenario::enchant::fx::Host::Cleanse(CBasePlayer& player)
{
    if (!enchant::Enabled() || !player.pev || player.m_iTeam != CT || player.has_disconnected ||
        player.pev->deadflag != DEAD_NO || player.pev->health <= 0) return;
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario() || !scope.Current()) return;
    const auto profiles = CSOL_ScenarioPlayerAuthority(scope.EntityAccess().get());
    const EHANDLE handle(&player);
    const auto life = player.m_iNumSpawns;
    bool ringing{};
    if (!profiles || !profiles->ResetMonsterSkillState(handle,
            CCSOLScenarioPlayerRuntime::MotionReset::Cleanse, &ringing) ||
        !ringing || !scope.Current() ||
        handle.Get<CBaseEntity>() != &player || player.m_iNumSpawns != life || player.has_disconnected ||
        player.pev->deadflag != DEAD_NO || player.pev->health <= 0 || !enchant::Enabled()) return;
    Feedback(player, Cue::Cleanse);
}
