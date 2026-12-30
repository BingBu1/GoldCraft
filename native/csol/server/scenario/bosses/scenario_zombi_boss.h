// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../monsters/scenario_monster_ordinary.h"
#include "scenario_monster_boss_control.h"

class CCSOLScenarioRuntime;
class CCSOLScenarioMonsterServices;

// CSO CZombiBossImprov (MP 39f962f3..., ctor 113EB3A0 + vtable 117FE46C),
// built by the Boss factory 113E5400 default branch 113E5496 for every
// record id outside its explicit switch (season-one lastclue 200, chaos
// 1100, nightmare 102/103). COberonImprov derives from it and overrides only
// F4/140/148/1B4/1B8; every other slot below is the same original function.
class CCSOLZombiBossServices final : public CCSOLBossControlServices
{
public:
    CCSOLZombiBossServices(std::shared_ptr<CCSOLScenarioRuntime> runtime,
        std::shared_ptr<CCSOLScenarioMonsterServices> ordinary);
    bool OwnerCurrent() const override;
    bool RulesSkillStarted(CSOLMonsterSpawnCall&, csol::scenario::ConfigError&) override;
    csol::scenario::WaveSchedule* BossWaveSchedule() const override;
    const CCSOLScenarioMessages& BossMessages() const override;
    std::shared_ptr<CCSOLScenarioRuntime> Runtime() const;
    std::shared_ptr<CCSOLScenarioMonsterServices> Ordinary() const;
private:
    std::weak_ptr<CCSOLScenarioRuntime> m_runtime;
    std::weak_ptr<CCSOLScenarioMonsterServices> m_ordinary;
    std::shared_ptr<CCSOLScenarioSession> m_session;
};

// Not final: derived Improv classes (CDioneImprov 119B797C) replace only the
// original vtable slots exposed below; every other stage stays this class's.
class CCSOLZombiBossBehavior : public CCSOLMonsterSpawnBehavior, public CCSOLMonsterDamageBehavior
{
public:
    CCSOLZombiBossBehavior(std::shared_ptr<CCSOLZombiBossServices> services,
        std::shared_ptr<CCSOLOrdinaryMonsterDamage> damage,
        std::shared_ptr<csol::scenario::BossSkills> skills);
    bool RecreateForSpawn() const override { return true; }
    bool ResetForSpawn(CSOLMonsterSpawnCall&, CSOLMonsterSpawnState&, csol::scenario::ConfigError&) override;
    void Think(CCSOLScenarioMonster&) override;
    void Touch(CCSOLScenarioMonster&, CBaseEntity* other) override; // vE0 113E7910
    std::string_view Failure() const noexcept override
    { return m_state ? std::string_view(m_state->error.message) : std::string_view{}; }
    BOOL TakeDamage(CCSOLScenarioMonster&, entvars_t*, entvars_t*, float, int) override;
    BOOL TakeDamageWithContext(CCSOLScenarioMonster&, entvars_t*, entvars_t*, float, int,
        const CSOLMonsterDeathContext&) override;
    void Killed(CCSOLScenarioMonster&, entvars_t*, int) override;
    CSOLMonsterDeathParameters DeathParameters() const override;
    bool BeforeDeath(CSOLMonsterDeathCall&, csol::scenario::ConfigError&) override;
    bool SelectDeathSequence(CSOLMonsterDeathCall&, int&, csol::scenario::ConfigError&) override;
    bool AdjustDeathDuration(CSOLMonsterDeathCall&, float&, csol::scenario::ConfigError&) override;
    bool PostDeath(CSOLMonsterDeathCall&, csol::scenario::ConfigError&) override;
    bool ResolveHitDamage(CSOLMonsterDamageCall&, int, csol::scenario::ConfigError&) override;
    bool DamageFlinch(CSOLMonsterSpawnCall&, csol::scenario::ConfigError&) override;
protected:
    struct State
    {
        std::shared_ptr<CSOLBossControlState> control;
        std::shared_ptr<const CCSOLMonsterNavigation> navigation;
        EHANDLE distantTarget;
        Vector previousOrigin{};
        float jitter{};
        // Original host+1322. No CZombiBossImprov producer is reconstructed,
        // so it stays zero; the shared v1BC consumer is still called.
        std::int16_t interrupt{};
        bool thinking{};
        csol::scenario::ConfigError error;
    };
    using StatePtr = std::shared_ptr<State>;
    CCSOLScenarioMonster* Current(CSOLMonsterSpawnCall&, const StatePtr&) const;
    bool Step(CSOLMonsterSpawnCall&, const StatePtr&, bool, const char*);
    bool ValidateTarget(CSOLMonsterSpawnCall&, const StatePtr&, CCSOLOrdinaryMonsterServices&);
    bool SelectTarget(CSOLMonsterSpawnCall&, const StatePtr&, CCSOLOrdinaryMonsterServices&);
    bool MoveTo(CSOLMonsterSpawnCall&, const StatePtr&, const Vector&);
    bool Stop(CSOLMonsterSpawnCall&, const StatePtr&);
    bool FindPath(CSOLMonsterSpawnCall&, const StatePtr&);
    bool Effects(CSOLMonsterSpawnCall&, const StatePtr&, const std::shared_ptr<CCSOLScenarioRuntime>&);
    bool SetSequence(CSOLMonsterSpawnCall&, const StatePtr&, int sequence, bool resetFrame);
    bool Shake(CSOLMonsterSpawnCall&, const StatePtr&, float amplitude, float frequency, float duration);
    bool Dust(CSOLMonsterSpawnCall&, const StatePtr&, const Vector& origin, const Vector& size,
        const Vector& velocity, int random, int model, int flags, int count, float life);
    bool ResetSkillMotion(CSOLMonsterSpawnCall&, const StatePtr&);
    virtual bool AfterSelection(CSOLMonsterSpawnCall& call, const StatePtr& state)
    { return Current(call, state) != nullptr; }
    bool UpdateBehavior(CSOLMonsterSpawnCall&, const StatePtr&, CCSOLOrdinaryMonsterServices&);
    bool UpdateStatusTick(CSOLMonsterSpawnCall&, bool&);
    bool UpdateAmbientAndEffects(CSOLMonsterSpawnCall&, const StatePtr&, CCSOLOrdinaryMonsterServices&);
    virtual bool UpdatePosition(CSOLMonsterSpawnCall&, const StatePtr&, CCSOLOrdinaryMonsterServices&);
    // Original slots a derived Improv class may replace. Defaults are the
    // CZombiBossImprov functions named on each line.
    virtual CSOLBossBeginResult BeginSkill(CSOLMonsterSpawnCall&, const StatePtr&); // v1B4 113E4A40
    virtual bool SkillEffects(CSOLMonsterSpawnCall& call, const StatePtr& state,
        const std::shared_ptr<CCSOLScenarioRuntime>& runtime)                       // v1B8 113E8300
    { return Effects(call, state, runtime); }
    virtual bool FinishSkill(CSOLMonsterSpawnCall&, const StatePtr&);                // v1C0
    // F4 113F1CE0 tail, inside its movement-clock gate after the shared update.
    virtual bool PositionTail(CSOLMonsterSpawnCall& call, const StatePtr& state)
    { return Current(call, state) != nullptr; }
    // v140 113EA440: acts only for SK type 0xA6, which the base begin rejects.
    virtual bool PhaseStep(CSOLMonsterSpawnCall& call, const StatePtr& state)
    { return Current(call, state) != nullptr; }
    virtual bool Locomotion(CSOLMonsterSpawnCall&, const StatePtr&);                // v18C 113F1AF0
    // v16C: 113E7000 looks up "death" then falls back to the type's +0x9E
    // sequence; a derived lookup (Dione 1096AD10 "death1") may have none.
    virtual const char* DeathSequenceName() const { return "death"; }
    virtual bool DeathSequenceFallback() const { return true; }
    // v1B0 row filter. The base 113E9180 accepts every row of the group.
    virtual bool SkillRowAllowed(const csol::scenario::BossSkillRow&) const { return true; }
    // v1BC 113E8190, entered while host+1322 is nonzero. A derived class may
    // extend it for its own causes (CRevenantImprov 113D8F90: 44 = groggy).
    virtual bool InterruptSkill(CSOLMonsterSpawnCall& call, const StatePtr& state)
    { return m_control->Interrupt(call, state->interrupt, state->error); }
    std::weak_ptr<CCSOLZombiBossServices> m_services;
    std::shared_ptr<CCSOLOrdinaryMonsterDamage> m_damage;
    std::shared_ptr<csol::scenario::BossSkills> m_skills;
    std::shared_ptr<CCSOLMonsterBossControl> m_control;
    StatePtr m_state;
};
