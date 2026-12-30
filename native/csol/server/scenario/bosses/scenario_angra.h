// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "scenario_zombi_boss.h"
#include "scenario_angra_resources.h"
#include "scenario_tentacle_effects.h"

class CCSOLAngraBehavior;
class CCSOLAngraEffect;

// The BSP fires boss_detect with the triggering func_button as its caller.
// Only the boss that opened the current window may consume that signal.
class CCSOLAngraDetect final : public CBaseEntity
{
public:
    void Spawn() override;
    void EXPORT Detect(CBaseEntity*, CBaseEntity*, USE_TYPE, float);
    EHANDLE boss;
    std::uint64_t lease{};
};

// Original MP 113E561F -> 113B3AD0, vtable 119B704C. One controller per
// borrowed monster, including the two button states and flight destination.
class CCSOLAngraBehavior final : public CCSOLZombiBossBehavior
{
    using Row = csol::scenario::BossSkillRow;
    using Runtime = std::shared_ptr<CCSOLScenarioRuntime>;
    using Call = CSOLMonsterSpawnCall;
    using StateRef = const StatePtr&;
public:
    CCSOLAngraBehavior(std::shared_ptr<CCSOLZombiBossServices>,
        std::shared_ptr<CCSOLOrdinaryMonsterDamage>, std::shared_ptr<csol::scenario::BossSkills>,
        std::shared_ptr<CCSOLSessionTentacleEffects>, const CSOLTeddyTentacleResources&);
    bool ResetForSpawn(Call&, CSOLMonsterSpawnState&, csol::scenario::ConfigError&) override;
    bool ResolveHitDamage(CSOLMonsterDamageCall&, int, csol::scenario::ConfigError&) override;
    void Press(CCSOLScenarioMonster&, std::uint64_t lease, int button);
private:
    bool SkillRowAllowed(const Row& row) const override
    { return csol::scenario::angra::Allowed(row.type, m_flying); }
    bool AfterSelection(Call&, StateRef) override;
    CSOLBossBeginResult BeginSkill(Call&, StateRef) override;
    bool SkillEffects(Call&, StateRef, const Runtime&) override;
    bool UpdatePosition(Call&, StateRef, CCSOLOrdinaryMonsterServices&) override;
    bool Locomotion(Call&, StateRef) override;
    bool PhaseStep(Call&, StateRef) override;
    const Row* Skill(StateRef) const;
    bool Hull(Call&, StateRef, bool);
    bool Sequence(Call&, StateRef, int, float rate = 1.0f);
    bool Travel(Call&, StateRef, int, const Vector&);
    bool Marker(Call&, StateRef, int, bool snap = false);
    bool Arrived(Call&, StateRef, const Row&);
    bool Dive(Call&, StateRef, int);
    bool Hint(Call&, StateRef, int);
    bool Switches(Call&, StateRef, bool);
    bool Attack(Call&, StateRef, const Runtime&, const Row&);
    bool Quake(Call&, StateRef, const Runtime&, const Row&, bool);
    bool Spines(Call&, StateRef, const Runtime&, const Row&);
    bool Breath(Call&, StateRef, const Runtime&, const Row&);
    bool Roar(Call&, StateRef, const Runtime&, const Row&);
    bool DeathStrike(Call&, StateRef, const Runtime&);
    bool Complete(Call&, StateRef, const Runtime&);
    bool ClearZones(Call&, StateRef);
    bool EmitBreath(Call&, StateRef, const Runtime&, const Row&, bool);
    bool AddSpine(Call&, StateRef, const Runtime&, const Row&, const Vector&, float);
    std::shared_ptr<CCSOLSessionTentacleEffects> m_effects;
    CSOLTeddyTentacleResources m_tentacles;
    Vector m_min{}, m_max{}, m_center{}, m_goal{}, m_breathVelocity{};
    csol::scenario::angra::Buttons m_buttons;
    EHANDLE m_detector, m_indicators[2], m_cloud;
    int m_action{};
    bool m_flying{}, m_open{};
};
