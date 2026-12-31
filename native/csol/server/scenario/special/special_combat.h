// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../monsters/scenario_monster_pool.h"
#include "../core/scenario_nav_search.h"
#include "pursuit_recovery.h"
#include "raid.h"
#include <algorithm>

class CCSOLScenarioNavWorld;
class CSOLMonsterSpawnCall;

class CCSOLScenarioRuntime;
struct CSOLMonsterDeathArguments;
class CSOLMonsterDeathCall;

namespace csol::special
{
bool Playable(const std::shared_ptr<CCSOLScenarioRuntime>& runtime);
bool JoinedHuman(const CBasePlayer* player);
bool Survivor(const CBasePlayer* player);
void AwardKill(CCSOLScenarioRuntime& runtime, CSOLMonsterDeathCall& call);

inline constexpr std::size_t MaxRecentBlockedEdges = 4;
using PursuitExclusions = std::array<CSOLNavBlockedEdge, MaxRecentBlockedEdges + 1>;

template<std::size_t Size>
void RememberBlockedEdge(std::array<CSOLNavBlockedEdge, Size>& edges, std::size_t& count,
                         std::size_t& next, const CSOLNavBlockedEdge& edge)
{
    static_assert(Size > 0);
    if (edge.from == edge.to || std::any_of(edges.begin(), edges.begin() + count, [&](const auto& previous)
        { return previous.from == edge.from && previous.to == edge.to; })) return;
    edges[next] = edge;
    next = (next + 1) % Size;
    count = std::min(count + 1, Size);
}

class Combat : public CCSOLMonsterBehavior
{
public:
    explicit Combat(const std::shared_ptr<CCSOLScenarioRuntime>& runtime) : runtime_(runtime) {}
    BOOL TakeDamage(CCSOLScenarioMonster& monster, entvars_t* source, entvars_t* actor, float amount, int bits) final;
    void Killed(CCSOLScenarioMonster& monster, entvars_t* actor, int gib) final;
protected:
    PursuitRecovery recovery_;
    // The owning behavior supplies its current posture, hull, footing and actual step.
    virtual bool RecoverySiteFits(CSOLMonsterSpawnCall&, const Vector& from, Vector& to) const = 0;
    virtual float RecoveryWalk(CSOLMonsterSpawnCall&, const Vector& direction, float stride) = 0;
    bool RecoverPursuit(CSOLMonsterSpawnCall& call, const CCSOLScenarioNavWorld& world,
        std::span<const CSOLNavBlockedEdge> blocked, CBasePlayer& target, float now, float stride,
        float visibleRadius, float visibleTop, bool& relocated);
    CBasePlayer* SelectTarget(CSOLMonsterSpawnCall& call, const CCSOLScenarioNavWorld& world,
        std::span<const CSOLNavBlockedEdge> blocked, float now);
    enum class Obstacle { Solid, Crowd, Wall };
    Obstacle Encounter(CSOLMonsterSpawnCall& call, const Vector& direction, float reach, float now);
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
    void StrikeWall(CSOLMonsterSpawnCall& call, float damage);
    bool wallSwing_{};
    EHANDLE target_;
    int targetLife_{};
    virtual void Counter(CCSOLScenarioMonster&, CBasePlayer*, float&, float now, raid::Type, bool direct, bool gun, bool heavy) = 0;
    virtual void BeforeHit(CCSOLScenarioMonster&, float) {}
    virtual void Injured(CCSOLScenarioMonster&, CBasePlayer*, float now, float dealt) = 0;
    virtual void Die(CCSOLScenarioMonster&, const std::shared_ptr<CCSOLScenarioRuntime>&,
        const CSOLMonsterDeathArguments&) = 0;
    std::weak_ptr<CCSOLScenarioRuntime> runtime_;
private:
    bool Relocate(CSOLMonsterSpawnCall& call, const CCSOLScenarioNavWorld& world,
        std::span<const CSOLNavBlockedEdge> blocked, CBasePlayer& target, float radius, float top);
    struct Threat
    {
        EHANDLE player;
        int life{};
        struct Bucket { int second{-1}; float dealt{}; };
        std::array<Bucket, 4> hits{};
    };
    struct GroundLink
    {
        unsigned from{}, to{};
        bool valid{}, reached{};
    };
    std::array<Threat, 32> threats_{};
    std::array<GroundLink, 32> links_{};
    PursuitExclusions previousEdges_{};
    std::size_t previousCount_{}, nextLink_{}, firstSlot_{};
    std::uint64_t navGeneration_{};
    void RecordDamage(CBasePlayer& player, int slot, float now, float dealt);
    float RecentDamage(const CBasePlayer& player, int slot, float now) const;
    EHANDLE wall_;
    EHANDLE pushedBlocker_;
    std::uint64_t pushedBlockerLease_{};
    Vector swingDirection_{};
    float swingReach_{}, retryWall_{}, nextPush_{};
    bool lethalCommitted_{};
};
}
