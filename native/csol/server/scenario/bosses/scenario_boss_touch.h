// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../monsters/scenario_monster_services.h"
#include "scenario_monster_boss_control.h"
#include "../core/scenario_gameplay.h"
#include "../core/scenario_runtime.h"

// MP 39f962f3..., CZombiBossImprov::vE0=113E7910 is also Oberon's vE0.
// Keep the original order; Current adds host map/behavior/lease protection.
template<class Current>
void CSOL_BossTouch(CBaseEntity* other, CSOLMonsterSpawnCall& call,
    CCSOLScenarioMonsterServices& services, const std::shared_ptr<CCSOLScenarioRuntime>& runtime,
    CSOLBossControlState& control, const csol::scenario::BossSkillTable& skills,
    csol::scenario::ConfigError& error, Current&& ownerCurrent)
{
    #pragma clang fp contract(off)
    if (!other || !gpGlobals || !runtime || !runtime->gameplay || !error.message.empty()) return;
    const EHANDLE target(other);
    auto* targetMonster = dynamic_cast<CCSOLScenarioMonster*>(other);
    auto* targetPool = targetMonster ? targetMonster->Pool() : nullptr;
    if (targetMonster && (targetPool != &services.Pool() || !targetPool->Borrowed(*targetMonster))) return;
    const auto targetLease = targetMonster ? targetPool->Lease(*targetMonster) : 0;
    const auto current = [&]() -> CCSOLScenarioMonster*
    {
        auto* monster = ownerCurrent();
        if (!monster || !services.OwnerCurrent() || target.Get<CBaseEntity>() != other) return nullptr;
        // EHANDLE alone survives a pool return/reborrow of the same edict.
        if (targetMonster && (targetMonster->Pool() != targetPool ||
            !targetPool->Borrowed(*targetMonster) || targetPool->Lease(*targetMonster) != targetLease)) return nullptr;
        return monster;
    };
    const auto crush = [&]() -> bool
    {
        auto* monster = current();
        if (!monster) return false;
        if (!targetMonster || targetMonster == monster || targetMonster->pev->deadflag == DEAD_DEAD) return true;
        const auto* type = targetMonster->Type();
        if (type && (type->skill >= 1000 || type->eventClass > 149)) return true;
        if (const auto* spawn = runtime->gameplay->Factory().State(*targetMonster); spawn && spawn->goldenType) return true;
        const auto result = services.Deaths().Request(*targetMonster, CSOLMonsterDeathArguments{});
        if (!current()) return false;
        if (result != CSOLDeathRequestResult::Failed) return true;
        error.message = "Boss contact death request failed";
        return false;
    };
    try
    {
        auto* monster = current();
        if (!monster) return;
        const bool player = other->IsPlayer() != FALSE;
        if (!current()) return;
        bool classified17{};
        if (!player)
        {
            classified17 = other->Classify() == 17;
            if (!current()) return;
        }
        if (player || classified17)
        {
            const auto* appearance = csol::scenario::FindMonsterAppearance(monster->Type()->appearance);
            if (!appearance) { error.message = "Boss Touch appearance is unavailable"; return; }
            const float top = (other->pev->maxs.z + other->pev->origin.z) + 10.0f;
            if (monster->pev->origin.z + appearance->feetZ > top)
            {
                const bool nowPlayer = other->IsPlayer() != FALSE;
                monster = current();
                if (!monster) return;
                if (nowPlayer)
                {
                    other->TakeDamage(monster->pev, monster->pev, 99999.0f, 0);
                    if (!current()) return;
                }
                else if (!crush()) return;
            }
            else
            {
                const int classification = other->Classify();
                monster = current();
                if (!monster) return;
                if (classification == 17 && gpGlobals->time >= monster->Animation().LockedUntil() && !crush()) return;
            }
            monster = current();
            if (!monster) return;
            monster->pev->flags &= ~FL_ONGROUND;
        }
        if (!control.row || (!player && !classified17) || gpGlobals->time > control.contact.deadline) return;
        // The original keeps the row across damage, then reloads facing after
        // impulse. The shared immutable table remains pinned by the caller.
        const auto rowIndex = *control.row;
        if (rowIndex >= skills.rows.size()) { error.message = "Boss contact skill row is unavailable"; return; }
        const auto& row = skills.rows[rowIndex];
        const bool nowPlayer = other->IsPlayer() != FALSE;
        monster = current();
        if (!monster) return;
        if (nowPlayer)
        {
            auto* receiver = dynamic_cast<CBasePlayer*>(other);
            if (receiver && static_cast<int>(receiver->m_iTeam) != monster->pev->team)
            {
                receiver->TakeDamage(monster->pev, monster->pev, control.contactDamage, DMG_BULLET);
                if (!current()) return;
            }
        }
        if (row.type != 2) return;
        const auto& facing = control.position.motion.facingDirection;
        const float horizontal = 1.0f * row.kickSide;
        const Vector kick(horizontal * facing.x, horizontal * facing.y, 1.0f * row.kickUp);
        const bool applied = services.ApplyContactImpulse(call, target, kick, error);
        monster = current();
        if (!monster) return;
        if (!applied)
        {
            if (error.message.empty()) error.message = "Boss contact impulse failed";
            return;
        }
        monster->pev->velocity.x = row.rushPower * control.position.motion.facingDirection.x;
        monster->pev->velocity.y = control.position.motion.facingDirection.y * row.rushPower;
    }
    catch (...)
    {
        if (current()) error.message = "Boss Touch callback threw";
    }
}
