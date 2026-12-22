// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "scenario_fsm_boss.h"
#include "scenario_teddy_tentacle.h"
#include "scenario_tentacle_effects.h"

class CCSOLTeddyBearBehavior final : public CCSOLFsmBossBehavior
{
public:
    CCSOLTeddyBearBehavior(std::shared_ptr<CCSOLTeddyBearServices> services,
        std::shared_ptr<CCSOLOrdinaryMonsterDamage> damage,
        std::shared_ptr<csol::scenario::BossSkills> skills,
        std::shared_ptr<CCSOLSessionTentacleEffects> tentacleEffects,
        const CSOLTeddyTentacleResources& tentacles);
    bool ResetForSpawn(CSOLMonsterSpawnCall&, CSOLMonsterSpawnState&, csol::scenario::ConfigError&) override;
    void Touch(CCSOLScenarioMonster&, CBaseEntity*) override;
    bool ResolveHitDamage(CSOLMonsterDamageCall&, int, csol::scenario::ConfigError&) override;
private:
    bool EnterSkill(CSOLMonsterSpawnCall&, const StatePtr&) override;
    bool ExitSkill(CSOLMonsterSpawnCall&, const StatePtr&) override;
    bool SkillEvent(CSOLMonsterSpawnCall&, StatePtr, const std::shared_ptr<CCSOLScenarioRuntime>&, int) override;
    bool BlackholeEffect(CSOLMonsterSpawnCall&, const StatePtr&, const std::shared_ptr<CCSOLScenarioRuntime>&);
    // 10997D20 events 0..5 -> 109388C0(kind, type 3, side, tail 1, 3).
    bool CandyTentacles(CSOLMonsterSpawnCall&, const StatePtr&, const std::shared_ptr<CCSOLScenarioRuntime>&, int id);
    // 109388C0 direction: target - origin while the target is valid and alive,
    // otherwise the host's yaw-only forward (11530060(pev->angles)).
    bool CandyDirection(CSOLMonsterSpawnCall&, const StatePtr&, Vector& direction);
    // MP10996D40: original native origin, four effects after gameplay work.
    bool GroundEffect(CSOLMonsterSpawnCall&, const StatePtr&, const std::shared_ptr<CCSOLScenarioRuntime>&,
        float distance, float side);
    bool AttackModelEffect(CSOLMonsterSpawnCall&, const StatePtr&, const std::shared_ptr<CCSOLScenarioRuntime>&,
        bool blackhole);
    bool SpawnSparks(CSOLMonsterSpawnCall&, const StatePtr&, const std::shared_ptr<CCSOLScenarioRuntime>&);
    // MP10995D20 ->10996880: group2, attachments0/1, fresh RNG/owner each.
    bool MeteorBurn(CSOLMonsterSpawnCall&, const StatePtr&, const std::shared_ptr<CCSOLScenarioRuntime>&);
    std::shared_ptr<CCSOLSessionTentacleEffects> m_tentacleEffects;
    CSOLTeddyTentacleResources m_tentacles;
};
