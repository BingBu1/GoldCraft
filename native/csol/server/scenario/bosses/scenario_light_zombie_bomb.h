// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "scenario_light_zombie_resources.h"
#include "../core/scenario_entity_access.h"
#include "../../../scenario/bosses/boss_skills.hpp"
#include <array>
#include <memory>

class CCSOLScenarioRuntime;
class CSOLMonsterSpawnCall;

// CSO LightZombieState::CBomb ("lightzb_bomb", size 248, vtable 11806CE0) and
// LightZombieState::CNukeBomb ("lightzb_nukebomb", vtable 11807078), thrown by
// CLightZombieBoss 31500 (MP 39f962f3...). Evidence:
// docs/2026-11-08_分析-僵尸少女31500原版取证-report.md 3.3/3.7 and
// docs/2026-11-09_实现-僵尸少女炸弹实体-report.md.
//
// CBomb Spawn (10987D10) uses the CSO contact solid 5 while it bounces; that
// needs the ReHLDS SOLID_CSOL_CONTACT support (world.h, 2026-11-08 report).

// Model indexes recorded by the map's precache stage (MODEL_INDEX on a
// missing model is a ReHLDS Sys_Error, so entities never query by name).
struct CSOLLightZombieBombResources
{
    int bomb{}, nuke{}, shadow{};
    bool Ready() const { return bomb > 0 && nuke > 0 && shadow > 0 && shadow <= 65535; }
};

struct CSOLLightZombieBombState;

// 10988C70(inflictor, attacker, point): the shared lightzb explosion. Also the
// BombJump event-0 blast at the boss's attachment 7 (inflictor = attacker =
// boss). The caller's current() must re-validate both entities and the map.
bool CSOL_LightZombieExplosion(const std::shared_ptr<CCSOLScenarioRuntime>& runtime,
    const EHANDLE& inflictor, const EHANDLE& attacker, const Vector& point,
    bool (*current)(const void*), const void* context, csol::scenario::ConfigError& error);

class CCSOLLightZombieBomb final : public CBaseAnimating
{
public:
    void Spawn() override;                                     // 10987D10
    void OnDestroy() override;
    BOOL TakeDamage(entvars_t* inflictor, entvars_t* attacker, float damage, int bits) override; // 109885A0
    void Killed(entvars_t* attacker, int gib) override;        // 10985E20
    void BounceThink();                                        // 10985220
    void BounceTouch(CBaseEntity* other);                      // 10985360
    void BombThink();                                          // 10984D00
    // 10987BB0: create at origin with the boss as owner, velocity = speed *
    // direction, a random throw sound and the 10985450 stuck test. The boss's
    // bodygroup (1, 0) tail of 10987BB0 belongs to the caller.
    static bool Throw(const std::shared_ptr<CCSOLScenarioRuntime>& runtime, CSOLMonsterSpawnCall& boss,
        const Vector& origin, const Vector& direction, float speed, const csol::scenario::BossSkillRow& row,
        const CSOLLightZombieBombResources& resources, csol::scenario::ConfigError& error);
private:
    friend struct CSOLLightZombieBombState;
    std::shared_ptr<CSOLLightZombieBombState> m_state;
};

class CCSOLLightZombieNuke final : public CBaseAnimating
{
public:
    void Spawn() override;                                     // 109884A0
    void OnDestroy() override;
    void AnimationThink();                                     // 10918630
    void BombTouch(CBaseEntity* other);                        // 10984E60
    // 10986AD0 event 0: spawn above the boss with the row's blast values,
    // fall at rushPower, send the TE138 ground shadow. Returns the entity
    // index for "nukebomb_idx", or 0 when 11408E50 created nothing.
    static bool Drop(const std::shared_ptr<CCSOLScenarioRuntime>& runtime, CSOLMonsterSpawnCall& boss,
        const csol::scenario::BossSkillRow& row, const CSOLLightZombieBombResources& resources,
        int& index, csol::scenario::ConfigError& error);
    // 10987B10: the "nukebomb_idx" entity is still a CNukeBomb.
    static bool Present(int index);
private:
    friend struct CSOLLightZombieBombState;
    std::shared_ptr<CSOLLightZombieBombState> m_state;
};
