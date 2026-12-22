// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../monsters/scenario_monster_ordinary.h"
#include "../monsters/scenario_monster_position.h"
#include "../../../scenario/bosses/teddy_bear.hpp"

#include <array>
#include <optional>
#include <vector>

class CCSOLScenarioRuntime;
class CCSOLScenarioSession;
class CCSOLScenarioMonsterServices;
class CCSOLScenarioMessages;
class CCSOLMonsterNavigation;
enum class CSOLScenarioVisual : std::uint8_t;

// Runtime and lifetime checks for the FSMBasedImprov family.
class CCSOLTeddyBearServices final : public CCSOLMonsterSpawnOwner
{
public:
    CCSOLTeddyBearServices(std::shared_ptr<CCSOLScenarioRuntime> runtime,
        std::shared_ptr<CCSOLScenarioMonsterServices> ordinary);
    bool OwnerCurrent() const override;
    // Pinned runtime; its session outlives every use of Messages() below.
    std::shared_ptr<CCSOLScenarioRuntime> Runtime() const;
    std::shared_ptr<CCSOLScenarioMonsterServices> Ordinary() const;
private:
    std::weak_ptr<CCSOLScenarioRuntime> m_runtime;
    std::weak_ptr<CCSOLScenarioMonsterServices> m_ordinary;
    std::weak_ptr<CCSOLScenarioSession> m_session;
};

class CCSOLFsmBossBehavior : public CCSOLMonsterSpawnBehavior, public CCSOLMonsterDamageBehavior
{
public:
    CCSOLFsmBossBehavior(std::shared_ptr<CCSOLTeddyBearServices> services,
        std::shared_ptr<CCSOLOrdinaryMonsterDamage> damage, std::shared_ptr<csol::scenario::BossSkills> skills);
    bool RecreateForSpawn() const override { return true; }
    void Think(CCSOLScenarioMonster&) override;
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
    bool DamageFlinch(CSOLMonsterSpawnCall&, csol::scenario::ConfigError&) override;

protected:
    // FSM StateMachine (vt 117FE650): AddState/SetState(pending)/Update.
    struct Machine { int current{-1}, pending{-1}, previous{-1}; };
    enum : int { TopSelect = 0, TopChase = 1, TopSkill = 2, MoveStop = 3, MoveIdle = 4, MoveChase = 5, MovePush = 8 };
    struct State
    {
        std::shared_ptr<CSOLMonsterSpawnState> spawn;
        std::uint64_t lease{};
        std::shared_ptr<const CCSOLMonsterNavigation> navigation;
        CSOLMonsterPositionState position;
        EHANDLE target;                     // +1D2C
        std::optional<std::size_t> row;     // host+1328
        Machine top, move;
        std::int16_t skill{};               // type of top state2 (map key)
        csol::scenario::teddy::Timeline chase, push, timer;
        csol::scenario::teddy::Push pushState;
        std::array<float, 3> slidingDirection{};
        float contactUntil{-1.0f}, contactDamage{}; // +1E14 / +1E1C
        std::vector<CBaseEntity*> contacts;          // +1E20 identity set only
        Vector previousOrigin{};
        float deltaX{}, deltaY{};                    // D0 +2B4/+2B8
        bool knownGoodValid{}, previousKnownGoodValid{};
        Vector knownGood{}, previousKnownGood{};
        csol::scenario::BossSkillTimer knownGoodClock{0.0f, -1.0f, -1.0f};
        bool thinking{}, eventing{};
        csol::scenario::ConfigError error;
    };
    using StatePtr = std::shared_ptr<State>;
    CCSOLScenarioMonster* Current(CSOLMonsterSpawnCall&, const StatePtr&) const;
    bool Step(CSOLMonsterSpawnCall&, const StatePtr&, bool, const char*);
    bool Visual(CSOLMonsterSpawnCall&, const StatePtr&, bool, CSOLScenarioVisual, const char*);
    const csol::scenario::BossSkillRow* Row(const StatePtr&) const;
    bool ValidateTarget(CSOLMonsterSpawnCall&, const StatePtr&, CCSOLOrdinaryMonsterServices&);
    bool MoveTo(CSOLMonsterSpawnCall&, const StatePtr&, const Vector&);
    bool ResetMotion(CSOLMonsterSpawnCall&, const StatePtr&);
    bool SetSequence(CSOLMonsterSpawnCall&, const StatePtr&, int sequence, bool force);
    bool SetRowSequence(CSOLMonsterSpawnCall&, const StatePtr&);
    virtual bool UpdateLocomotion(CSOLMonsterSpawnCall&, const StatePtr&);
    bool ChaseStep(CSOLMonsterSpawnCall&, const StatePtr&, CCSOLOrdinaryMonsterServices&);
    bool FallbackTarget(CSOLMonsterSpawnCall&, const StatePtr&);
    bool SelectSkill(CSOLMonsterSpawnCall&, const StatePtr&, bool& selected);
    bool Dispatch(CSOLMonsterSpawnCall&, const StatePtr&, const std::shared_ptr<CCSOLScenarioRuntime>&);
    virtual bool SkillEvent(CSOLMonsterSpawnCall&, StatePtr, const std::shared_ptr<CCSOLScenarioRuntime>&, int id) = 0;
    bool BaseEvent(CSOLMonsterSpawnCall&, const StatePtr&, const std::shared_ptr<CCSOLScenarioRuntime>&, int id);
    bool RoundAttack(CSOLMonsterSpawnCall&, const StatePtr&, const std::shared_ptr<CCSOLScenarioRuntime>&);
    bool EnterTop(CSOLMonsterSpawnCall&, const StatePtr&, int);
    bool ExitTop(CSOLMonsterSpawnCall&, const StatePtr&, int);
    bool UpdateTop(CSOLMonsterSpawnCall&, const StatePtr&);
    bool EnterMove(CSOLMonsterSpawnCall&, const StatePtr&, int);
    bool ExitMove(CSOLMonsterSpawnCall&, const StatePtr&, int);
    bool UpdateMove(CSOLMonsterSpawnCall&, const StatePtr&, CCSOLOrdinaryMonsterServices&);
    virtual bool Update140(CSOLMonsterSpawnCall&, const StatePtr&, CCSOLOrdinaryMonsterServices&);
    bool UpdatePosition(CSOLMonsterSpawnCall&, const StatePtr&, CCSOLOrdinaryMonsterServices&);
    bool UpdateBehavior(CSOLMonsterSpawnCall&, const StatePtr&);
    bool UpdateStatusTick(CSOLMonsterSpawnCall&, bool&);
    bool UpdateAmbientAndEffects(CSOLMonsterSpawnCall&, const StatePtr&, CCSOLOrdinaryMonsterServices&);
    bool Unsupported(CSOLMonsterSpawnCall&, const StatePtr&, const char* what);
    bool ResetFsm(CSOLMonsterSpawnCall&, CSOLMonsterSpawnState&, csol::scenario::ConfigError&);
    virtual bool EnterSkill(CSOLMonsterSpawnCall&, const StatePtr&) = 0;
    virtual bool ExitSkill(CSOLMonsterSpawnCall&, const StatePtr&) = 0;
    virtual bool TickSkill(CSOLMonsterSpawnCall& call, const StatePtr& state) { return Current(call, state) != nullptr; }
    virtual bool AllowSkill(const csol::scenario::BossSkillRow&) const { return true; }
    virtual const char* DeathLabel() const { return "death"; }
    std::shared_ptr<CCSOLTeddyBearServices> m_services;
    std::shared_ptr<CCSOLOrdinaryMonsterDamage> m_damage;
    std::shared_ptr<csol::scenario::BossSkills> m_skills;
    StatePtr m_state;
};
