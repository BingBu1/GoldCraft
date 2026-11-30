// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../monsters/scenario_monster_pool.h"

class CCSOLScenarioRuntime;
struct CSOLMonsterDeathArguments;
class CSOLMonsterDeathCall;

namespace csol::special
{
bool Playable(const std::shared_ptr<CCSOLScenarioRuntime>& runtime);
bool Survivor(const CBasePlayer* player);
void AwardKill(CCSOLScenarioRuntime& runtime, CSOLMonsterDeathCall& call);

class Combat : public CCSOLMonsterBehavior
{
public:
    explicit Combat(const std::shared_ptr<CCSOLScenarioRuntime>& runtime) : runtime_(runtime) {}
    BOOL TakeDamage(CCSOLScenarioMonster& monster, entvars_t* source, entvars_t* actor, float amount, int bits) final;
    void Killed(CCSOLScenarioMonster& monster, entvars_t* actor, int gib) final;
protected:
    bool PushAside(CSOLMonsterSpawnCall& call, CBaseEntity* obstacle, const Vector& direction, float now);
    virtual void BeforeHit(CCSOLScenarioMonster&, float) {}
    virtual void Injured(CCSOLScenarioMonster&, CBasePlayer*, float now, float dealt) = 0;
    virtual void Die(CCSOLScenarioMonster&, const std::shared_ptr<CCSOLScenarioRuntime>&,
        const CSOLMonsterDeathArguments&) = 0;
    std::weak_ptr<CCSOLScenarioRuntime> runtime_;
private:
    float nextPush_{};
    bool lethalCommitted_{};
};
}
