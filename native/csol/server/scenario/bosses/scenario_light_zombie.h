// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "scenario_zombi_boss.h"
#include "../../../scenario/bosses/behavior_tree.hpp"
#include "scenario_light_zombie_resources.h"

#include <array>
#include <memory>

// CSO CLightZombieBoss (MP 39f962f3..., factory 113E5955 -> ctor 10983E90,
// vtable 11806968) for record 31500, over CBaseZombieBossImprov (10A26590,
// 1181BD68) over CZombiBossImprov. Evidence:
// docs/2026-11-08_分析-僵尸少女31500原版取证-report.md,
// docs/2026-11-08_实现-僵尸少女服务端行为类-report.md.
//
// Slot map (light / base2 over the CZombiBossImprov slots this class reuses):
//   D0 11399D20 deltas, then 13C = 10611F70 (ret 4: no 0.1 s scheduler)
//   D4 11399DB0: F4 10A29160 (face, jump flight or route), then 140 109887B0
//      (10A29100: 194 tree tick 10A28D60 + 18C locomotion 10A28F40, fade-in)
//   E0 10987080 -> 10A28260, 124 10985510, 134 109872C0, 1E0 10985420
// +1DD0 (animation lock) is the shared CCSOLMonsterAnimation lock.
// The skill tree (10983E90) uses behavior_tree.hpp; the bombs are
// scenario_light_zombie_bomb.h.

struct CSOLLightZombieContext;

class CCSOLLightZombieBehavior final : public CCSOLZombiBossBehavior
{
public:
    CCSOLLightZombieBehavior(std::shared_ptr<CCSOLZombiBossServices> services,
        std::shared_ptr<CCSOLOrdinaryMonsterDamage> damage,
        std::shared_ptr<csol::scenario::BossSkills> skills);
    ~CCSOLLightZombieBehavior() override;
    bool ResetForSpawn(CSOLMonsterSpawnCall&, CSOLMonsterSpawnState&, csol::scenario::ConfigError&) override;
    void Think(CCSOLScenarioMonster&) override;
    void Touch(CCSOLScenarioMonster&, CBaseEntity* other) override;   // E0 10987080 -> 10A28260
    // 124 10985510: the shared 113EC740 (frozen-death stage, BeforeDeath) then
    // skin 1, 130 render restore and Killed(0, 0) on every lightzb_bomb.
    bool BeforeDeath(CSOLMonsterDeathCall&, csol::scenario::ConfigError&) override;

private:
    friend struct CSOLLightZombieContext;
    using Tree = csol::scenario::behavior_tree::Node<CSOLLightZombieContext>;
    // CBaseZombieBossImprov / CLightZombieBoss members beyond the shared
    // control state (original offsets in comments).
    struct Light
    {
        csol::scenario::behavior_tree::Blackboard board;   // +1E58 "Basic" context
        csol::scenario::behavior_tree::EventTimeline timeline; // +1E74
        std::unique_ptr<Tree> tree;                         // +1E54 "LightZombieBoss"
        Vector jumpDestination{-99999.0f, 0.0f, 0.0f};      // +1BE4
        float jumpSpeed{}, jumpStep{}, jumpProgress{}, jumpThreshold{}; // +1E78..+1E84
        float reappear{-1.0f};                              // +1E88
        float jitter{};                                     // +1E44 (10A28E60)
        bool ticking{};
    };
    const csol::scenario::BossSkillRow* Row(const StatePtr&) const;
    bool Unsupported(CSOLMonsterSpawnCall&, const StatePtr&, const char* stage);
    bool BuildTree(csol::scenario::ConfigError&);
    bool Halt(CSOLMonsterSpawnCall&, const StatePtr&);                 // 11399B00
    bool Chase(CSOLMonsterSpawnCall&, const StatePtr&, const Vector&);  // 11399AD0
    bool Retarget(CSOLMonsterSpawnCall&, const StatePtr&);             // 188 113EC760
    bool SetSequence(CSOLMonsterSpawnCall&, const StatePtr&, int sequence, float lock, bool force); // 1D8 10A28CB0
    bool SetSkin(CSOLMonsterSpawnCall&, const StatePtr&, int skin);
    bool RestoreRender(CSOLMonsterSpawnCall&, const StatePtr&);        // 130 10987220
    bool Jumping(const StatePtr&) const;                              // A0 10A28220
    bool StartJump(CSOLMonsterSpawnCall&, const StatePtr&, Vector destination,
        float speed, float step, float threshold);                    // 10A284E0
    bool LandingShock(CSOLMonsterSpawnCall&, const StatePtr&);         // 10985EC0(600, 600)
    bool Attachment(CSOLMonsterSpawnCall&, const StatePtr&, int index, Vector& origin); // 113F8490
    bool Relocation(CSOLMonsterSpawnCall&, const StatePtr&, Vector& point);   // 109859A0
    bool EndSkill(CSOLMonsterSpawnCall&, const StatePtr&);             // 10A27670
    bool SectorDamage(CSOLMonsterSpawnCall&, const StatePtr&);         // 113E6670(1, ...)
    // 10987BB0 (lightzb_bomb) including its boss bodygroup (1, 0) tail.
    bool ThrowBomb(CSOLMonsterSpawnCall&, const StatePtr&, const Vector& origin, const Vector& direction, float speed);
    bool Explode(CSOLMonsterSpawnCall&, const StatePtr&, const Vector& point); // 10988C70(boss, boss, point)
    bool DropNuke(CSOLMonsterSpawnCall&, const StatePtr&, int& index);       // 10986AD0 event 0
    // Tree leaves (owner vt1C4..1D4).
    bool FindTarget(CSOLMonsterSpawnCall&, const StatePtr&, bool&);    // 10A280D0
    bool SelectSkill(CSOLMonsterSpawnCall&, const StatePtr&, bool&);   // 10A28760
    bool UseSkill(CSOLMonsterSpawnCall&, const StatePtr&, bool&);      // 10A29600
    bool FindPath(CSOLMonsterSpawnCall&, const StatePtr&, bool&);      // 10A278C0
    // Per-frame stages.
    bool UpdateFlight(CSOLMonsterSpawnCall&, const StatePtr&, CCSOLOrdinaryMonsterServices&); // F4
    bool UpdateTree(CSOLMonsterSpawnCall&, const StatePtr&);            // 140
    bool UpdateAnimation(CSOLMonsterSpawnCall&, const StatePtr&);       // 18C 10A28F40
    bool UpdateFadeIn(CSOLMonsterSpawnCall&, const StatePtr&);          // 109887B0 tail
    std::shared_ptr<Light> m_light;
};
