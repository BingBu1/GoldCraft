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
    bool PushAside(CSOLMonsterSpawnCall& call, CBaseEntity* obstacle, const Vector& direction, float now,
                   std::uint64_t* attemptedLease = nullptr);
    bool CrushBodyBlocker(CSOLMonsterSpawnCall& call, edict_t* contact, std::uint64_t lease);
    template<class Current, class Sweep>
    bool ClearBodyBlocker(CSOLMonsterSpawnCall& call, edict_t*& contact, const Vector& direction,
                          float now, const Current& current, const Sweep& sweep)
    {
        const EHANDLE blocker(contact);
        std::uint64_t lease{};
        PushAside(call, blocker.Get<CBaseEntity>(), direction, now, &lease);
        if (!current() || !lease) return false;
        if (sweep()) return true;
        if (!current() || !contact || contact != blocker.Get() || !CrushBodyBlocker(call, contact, lease))
            return false;
        return current() && sweep();
    }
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
