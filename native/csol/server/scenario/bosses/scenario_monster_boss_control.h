// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../monsters/scenario_monster_position.h"
#include "../core/scenario_messages.h"
#include "../../../scenario/bosses/boss_skills.hpp"

class CCSOLScenarioSession;
namespace csol::scenario { struct WaveSchedule; }

struct CSOLBossControlState
{
    std::shared_ptr<CSOLMonsterSpawnState> spawn;
    const CCSOLMonsterBehavior* behavior{};
    std::uint64_t lease{};
    EHANDLE target;
    std::optional<std::size_t> row;
    CSOLMonsterPositionState position;
    csol::scenario::BossSkillClocks clocks;
    csol::scenario::BossSkillTimer effect, path, avoidance, movement;
    csol::scenario::BossSkillTimer knownGoodClock{0.0f, -1.0f, -1.0f};
    // Original +1E28..+1E30: Oberon type5 leap, or the common type2 rush.
    Vector knownGood{}, previousKnownGood{}, launchVelocity{};
    float deltaX{}, deltaY{}, motionRemainder{}, launchOriginZ{-999999.0f}, solidAfter{};
    // CZombiBossImprov contact window +1E10..+1E18 and damage +1E1C. Reset
    // (113E87B0) and interruption (113E8190) expire it; Touch 113E7910 reads it.
    csol::scenario::BossSkillTimer contact{0.0f, -1.0f, -1.0f};
    float contactDamage{};
    int repeatCount{};
    bool knownGoodValid{}, previousKnownGoodValid{}, busy{};
};

class CCSOLBossControlServices : public CCSOLMonsterSpawnOwner
{
public:
    // Ver2 v354 is a void notification, conditional on the permission
    // directory. False reports missing presentation support; it cannot reject
    // the already-started skill. Never claim an effect was sent on this path.
    virtual bool RulesSkillStarted(CSOLMonsterSpawnCall& call,
        csol::scenario::ConfigError& error) = 0;
    virtual csol::scenario::WaveSchedule* BossWaveSchedule() const { return nullptr; }
    virtual const CCSOLScenarioMessages& BossMessages() const = 0;
};

enum class CSOLBossBeginResult { Waiting, Started, Cancelled, Failed };

// MP factory 113E5400: 30200 constructs COberonImprov; ids outside its
// explicit switch reach 113E5496 and construct CZombiBossImprov (117FE46C).
enum class CSOLBossControlKind { Oberon, ZombiBoss };

// Common SK control used by the independent Oberon behavior. This is not a
// substitute for its Think, locomotion, damage or derived skill effects. The
// factory must install a complete behavior/provider before using this owner.
class CCSOLMonsterBossControl : public std::enable_shared_from_this<CCSOLMonsterBossControl>
{
public:
    // The behavior owns this with shared_ptr. Each entry retains the control
    // through engine hooks which may detach the containing behavior/state.
    CCSOLMonsterBossControl(std::shared_ptr<csol::scenario::BossSkills> skills,
        std::weak_ptr<CCSOLBossControlServices> services,
        CSOLBossControlKind kind = CSOLBossControlKind::Oberon)
        : m_skills(std::move(skills)), m_services(std::move(services)), m_kind(kind) {}
    bool Reset(CSOLMonsterSpawnCall& call, CSOLMonsterSpawnState& spawn,
        csol::scenario::ConfigError& error);
    std::shared_ptr<CSOLBossControlState> State() const { return m_state; }
    // Samples each row's clock, then each live player via INDEXENT/IsAlive.
    // Captures handles for candidates so callback-driven slot reuse cannot
    // silently turn a selected old player into a new client.
    // allowed (optional) is a derived 1B0 row filter, e.g. CRevenantImprov
    // 113DB690 skipping types 41/43 by its overheat byte. It runs before the
    // row clock and health gates and has no side effects.
    using RowFilter = bool (*)(const void* context, const csol::scenario::BossSkillRow& row);
    bool Select(CSOLMonsterSpawnCall& call, csol::scenario::ConfigError& error,
        RowFilter allowed = nullptr, const void* context = nullptr);
    // Complete the common begin stages and rules v354 first. Only Started
    // authorizes the caller's immediate Oberon type5/6/7/9 extension.
    // ZombiBoss: 113E4A40 is the whole begin; its type2 branch stores the
    // rush velocity in launchVelocity before v354.
    CSOLBossBeginResult TryBegin(CSOLMonsterSpawnCall& call, csol::scenario::ConfigError& error);
    // Original113D6660 wraps the common begin and runs its extension in the
    // same call. Pass the actual session/factory, never a synthetic effect.
    CSOLBossBeginResult TryBeginOberon(CSOLMonsterSpawnCall& call,
        const std::shared_ptr<CCSOLScenarioSession>& session, CCSOLMonsterFactory& factory,
        csol::scenario::ConfigError& error);
    // Type5's delayed effect. Other SK effects keep ownership of their own
    // dispatch; this does not consume another type's effect clock.
    bool LaunchOberonLeap(CSOLMonsterSpawnCall& call, csol::scenario::ConfigError& error);
    // interruptState is the behavior-owned original host+1322 value. All
    // nonzero causes enter this stage, but only -1 releases the current row.
    bool Interrupt(CSOLMonsterSpawnCall& call, std::int16_t& interruptState,
        csol::scenario::ConfigError& error);
    bool Finish(CSOLMonsterSpawnCall& call, csol::scenario::ConfigError& error);

private:
    using StatePtr = std::shared_ptr<CSOLBossControlState>;
    CCSOLScenarioMonster* Current(CSOLMonsterSpawnCall& call, const StatePtr& state) const;
    bool ResetMotion(CSOLMonsterSpawnCall& call, const StatePtr& state);
    std::shared_ptr<csol::scenario::BossSkills> m_skills;
    std::weak_ptr<CCSOLBossControlServices> m_services;
    StatePtr m_state;
    CSOLBossControlKind m_kind{CSOLBossControlKind::Oberon};
};
