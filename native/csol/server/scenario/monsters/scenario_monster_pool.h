// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../core/scenario_entity_access.h"
#include "../special/kind.h"

#include "cbase.h"
#include "ehandle.h"
#include "scenario_monster_animation.h"
#include "scenario_monster_gait.h"
#include "scenario_monster_speed.h"
#include "../../../weapons/soulreaperex.hpp"
#include "../../../scenario/monsters/monster_types.hpp"
#include "../../../scenario/monsters/champion_budget.hpp"
#include "../../../scenario/monsters/wave_capacity.hpp"
#include "../../../scenario/monsters/wave_reservations.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

class CCSOLMonsterPool;
class CCSOLScenarioMonster;
class CCSOLMonsterModels;
class CCSOLMonsterFactory;
class CCSOLMonsterEffects;
class CSOLMonsterSpawnCall;
class CCSOLScenarioMessages;
struct CSOLMonsterDeathContext;

// Six original host component references receive Touch after the behavior.
// A callback may replace a later slot, so dispatch reads each slot in order.
class CCSOLMonsterTouchComponent
{
public:
    virtual ~CCSOLMonsterTouchComponent() = default;
    virtual void Touch(CCSOLScenarioMonster& monster, CBaseEntity* other) = 0;
};

// Original host fields survive behavior replacement and pool reuse. Only the
// documented spawn stages reset them; these are not AI-context timers.
struct CSOLMonsterHostState
{
    csol::soul::Control soulControl;
    std::uint32_t soulContributors{};
    float frozenRemaining{};
    float moveAfter{};
    // User-authorized kick stagger. A reused slot must not inherit this lease.
    std::uint64_t humanKickLease{};
    float humanKickUntil{};
    struct {
        std::uint64_t lease{};
        float pushUntil{}, recovery{}, staggerUntil{};
    } cofMelee;
    float enhancedUntil{-1.0f};
    // CSOL entvars +1EC: armor cap/proportion denominator. Ordinary attribute
    // setup writes armorvalue only; Golden's positive override writes both.
    float armorCapacity{};
    std::int16_t activeSkill{};
    // Presence of the original +1328 SK-table row, not the ordinary skill ID.
    // Ordinary pool reuse preserves it. Boss row ownership is separate.
    bool hasSkillRow{};
    bool gibbed{}; // Hidden while the death timer still owns the borrowed slot.
    bool transformed{}; // original host+1320, explicitly cleared by pooled spawn
    int lastHitgroup{};
    int targetPolicy{-1}; // original host1368, retained on ordinary reuse
    bool navigationExpired{};
    bool flinchEnabled{true}; // mode15 host+1374, set from the actual model path
    bool knockbackBlocked{}; // original host+1F8, retained across pool reuse
    int damageScaleCount{}; // original host+12C4, initially zero
    float damageScale{1.0f}; // original host+12C8
    float nonlethalDamage{}; // original host+12C0, shares damageScaleCount
    float statusUpdateAt{}; // original host+12CC, independent one-second gate
    int damageEffect{}; // original host+90; cleared by the player part stage
    double damageEffectMagnitude{}; // original host+98; consumed with nonzero effect
};

// Implementations belong to the actual monster/Boss factory. Pool ownership
// must not silently supply generic movement or damage as a substitute for it.
class CCSOLMonsterBehavior
{
public:
    virtual ~CCSOLMonsterBehavior() = default;
    virtual void Think(CCSOLScenarioMonster& monster) = 0;
    virtual BOOL TakeDamage(CCSOLScenarioMonster& monster, entvars_t* inflictor,
        entvars_t* attacker, float damage, int damageType) = 0;
    virtual BOOL TakeDamageWithContext(CCSOLScenarioMonster& monster, entvars_t* inflictor,
        entvars_t* attacker, float damage, int damageType, const CSOLMonsterDeathContext&)
    { return TakeDamage(monster, inflictor, attacker, damage, damageType); }
    virtual void Killed(CCSOLScenarioMonster& monster, entvars_t* attacker, int gib) = 0;
    // Original CMonsterImprov vE0=10611F70 is ret4. Derived ordinary behavior
    // has its own skill-specific contact path; this base performs no action.
    virtual void Touch(CCSOLScenarioMonster&, CBaseEntity*) {}
    // Original Free 1137D840 runs its skill11/13 prefix before the NODRAW
    // duplicate-return test. Behaviors without that type data do nothing.
    virtual void BeforeFree(CCSOLScenarioMonster&) {}
    // Read-only diagnostic, independent of engine callbacks. Waiting or
    // retirement has no error; only a failed current behavior reports one.
    virtual std::string_view Failure() const noexcept { return {}; }
};

class CCSOLScenarioMonster : public CBaseAnimating
{
public:
    void Precache() override;
    void Spawn() override;
    bool RefreshTraceHull();
    int Classify() override { return 17; }
    void TraceAttack(entvars_t* attacker, float damage, Vector direction,
        TraceResult* trace, int damageType) override;
    BOOL TakeDamage(entvars_t* inflictor, entvars_t* attacker, float damage, int damageType) override;
    void Killed(entvars_t* attacker, int gib) override;
    void Touch(CBaseEntity* other) override;
    void OnDestroy() override;
    void EXPORT BehaviorThink();
    void EXPORT FreeThink();

    // A factory installs a real implementation after applying the model,
    // original appearance bounds and round attributes. This alone does not
    // enable damage, schedule AI or set animation: the factory owns that order.
    // A behavior may request pool death/return, but must not synchronously
    // replace itself or delete its own private entity from inside a callback.
    bool InstallBehavior(std::unique_ptr<CCSOLMonsterBehavior> behavior);
    CCSOLMonsterBehavior* Behavior() const { return m_behavior.get(); }
    // Pin only while executing a callback. Replacement or map shutdown may
    // detach the behavior, but cannot destroy the object still on its stack.
    std::shared_ptr<CCSOLMonsterBehavior> RetainBehavior() const { return m_behavior; }
    CCSOLMonsterPool* Pool() const { return m_pool; }
    std::size_t Slot() const { return m_slot; }
    int TypeId() const { return m_typeId; }
    int SpawnPointId() const { return m_spawnPoint; }
    const csol::scenario::MonsterType* Type() const { return m_type; }
    CCSOLMonsterAnimation& Animation() { return m_animation; }
    CSOLMonsterSpeedState& SpeedState() { return *m_speed; }
    void ApplyCofMeleeControl(const Vector& direction, float pushSpeed, float staggerSeconds);
    bool UpdateCofMeleeControl(float now);
    CSOLMonsterHostState& HostState() { return m_host; }
    CSOLMonsterGaitState& GaitState() { return m_gait; }
    std::shared_ptr<CCSOLMonsterEffects> DamageEffects() const { return m_damageEffects; }
    bool SetTouchComponent(std::size_t index, std::shared_ptr<CCSOLMonsterTouchComponent> component);

private:
    friend class CCSOLMonsterPool;
    friend class CCSOLMonsterModels;
    friend class CCSOLMonsterFactory;
    bool CompleteFree();
    CCSOLMonsterPool* m_pool{};
    std::size_t m_slot{};
    int m_typeId{};
    int m_spawnPoint{};
    const csol::scenario::MonsterType* m_type{};
    std::shared_ptr<CCSOLMonsterBehavior> m_behavior;
    CCSOLMonsterAnimation m_animation;
    // GoldSrc frees private data without running its C++ destructor. Reset
    // explicitly in OnDestroy; optional also permits normal test destruction.
    std::optional<CSOLMonsterSpeedState> m_speed{std::in_place};
    CSOLMonsterHostState m_host;
    CSOLMonsterGaitState m_gait;
    std::shared_ptr<CCSOLMonsterEffects> m_damageEffects;
    std::shared_ptr<csol::scenario::ChampionLease> m_championLease;
    // Explicit reset is required when the engine releases private data.
    std::optional<std::array<std::shared_ptr<CCSOLMonsterTouchComponent>, 6>> m_touchComponents{std::in_place};
    bool m_behaviorReady{};
    bool m_destroying{};
};

enum class CSOLMonsterPoolState { Empty, Ready, Failed };

// Mode15/SubType1 pool, including zs_deadend. GameRules must own this longer
// than its entities, call Shutdown while their map is live, then ForgetMap.
// Accepted continuation does neither RestartRound nor Initialize.
class CCSOLMonsterPool
{
public:
    static constexpr std::size_t Capacity = csol::scenario::WaveMonsterCapacity;
    // Only wave slots participate in quotas, eviction and the idle FIFO.
    static constexpr std::size_t SpecialSlot(CSOLSpecialKind kind) { return Capacity + static_cast<std::size_t>(kind); }
    static constexpr std::size_t CombatCapacity = Capacity + CSOLSpecialClassnames.size();
    bool AttachSpecial(CSOLSpecialKind kind, CCSOLScenarioMonster& monster, const csol::scenario::MonsterType& type);
    // MP 113EE580 / 113EE4E0. Only priority zero has a hard category gate.
    static constexpr std::array<int, 3> CategoryLimits{39, 4, 2};
    static constexpr std::size_t NormalCapacity = 45;
    enum class Budget { Normal, Horde };
    static constexpr std::size_t OrdinaryLimit(Budget budget)
    { return budget == Budget::Horde ? Capacity : CategoryLimits[0]; }
    // CS2024 mode 15 (10184E10) has separate hard limits for all three
    // categories. Only recurring ordinary spawns can use horde capacity.
    static constexpr auto ClassicLimits = csol::scenario::WaveReservations::ClassicLimits;
    std::size_t RegularLimit() const
    { return m_events.classic ? ClassicLimits[0] : CategoryLimits[0]; }
    bool CategoryAvailable(const csol::scenario::MonsterType& type, Budget budget) const
    {
        if (type.priority == 0)
            return m_events.Allows(type, m_category[0], budget == Budget::Horde ? Capacity : RegularLimit()) ||
                (budget == Budget::Normal && m_category[0] < Capacity && m_events.Held(type));
        if (type.priority < 1 || type.priority > 2) return false;
        return !m_events.classic || m_events.Allows(type, m_category[type.priority], ClassicLimits[type.priority]);
    }
    const csol::scenario::WaveReservations& Events() const { return m_events; }
    void BeginEvents(const csol::scenario::WaveReservations& plan) { m_events = plan; }
    void AdvanceEvents(float elapsed) { m_events.Advance(elapsed); }
    CCSOLMonsterPool() = default;
    ~CCSOLMonsterPool();
    CCSOLMonsterPool(const CCSOLMonsterPool&) = delete;
    CCSOLMonsterPool& operator=(const CCSOLMonsterPool&) = delete;

    bool Initialize();
    bool BindEntityAccess(std::shared_ptr<const CSOLScenarioEntityAccess> access);
    bool EntityAccessAllowed() const { return m_entityAccess && m_entityAccess->Allowed(); }
    std::shared_ptr<const CSOLScenarioEntityAccess> EntityAccess() const { return m_entityAccess; }
    bool Shutdown();
    // Forget old-map handles without accessing the previous edict array.
    bool ForgetMap();
    bool RestartRound();
    // This is the low-level pool allocation AFTER point selection, type lookup
    // and attempted-spawn quota consumption. It never repeats initial Spawn.
    // The factory must finish attributes/behavior before enabling damage/Think.
    // The type table is borrowed and must outlive all slots until RestartRound
    // clears their type pointers, or Shutdown detaches the entities.
    CCSOLScenarioMonster* Acquire(const csol::scenario::MonsterType& type,
        int point, csol::scenario::SpawnPoints& points,
        std::span<const std::size_t> protectedSlots = {},
        const csol::scenario::MonsterType** previousType = nullptr,
        const CCSOLScenarioMessages* messages = nullptr, Budget budget = Budget::Normal);
    // Death animation selection/rewards belong to the behavior. This records
    // the original immediate non-solid state and delayed pool return.
    bool BeginDeath(CCSOLScenarioMonster& monster, float freeAt,
        csol::scenario::SpawnPoints& points);
    bool Free(CCSOLScenarioMonster& monster);
    // beforeDeath's frozen path returns the slot immediately but preserves
    // Think/Touch. Its captured death continues and installs the final Think.
    bool ParkForDeath(CCSOLScenarioMonster& monster);
    CCSOLScenarioMonster* At(std::size_t slot) const;
    // The returned entity is valid only until the next engine or plugin callback.
    CCSOLScenarioMonster* ResolveLease(std::size_t slot, std::uint64_t lease,
        bool requireBorrowed = false) const;
    bool HasSolidMonster(int type) const;
    bool Borrowed(const CCSOLScenarioMonster& monster) const;
    // Free retains this identity so an early pool return can finish its death
    // callbacks. A subsequent Acquire always has a different nonzero lease.
    // Zero means that this object has never been borrowed or is no longer ours.
    std::uint64_t Lease(const CCSOLScenarioMonster& monster) const;
    std::uint64_t Generation() const { return m_generation; }
    std::size_t ActiveCount() const { return m_active; }
    std::size_t AvailableCount(Budget budget = Budget::Normal) const
    {
        if (budget == Budget::Horde) return m_idle.count + m_reserve.count;
        return m_idle.count && m_active < NormalCapacity ? NormalCapacity - m_active : 0;
    }
    std::size_t CategoryCount(std::size_t priority) const;
    CSOLMonsterPoolState State() const { return m_state; }
    const std::string& Error() const { return m_error; }
    bool Busy() const { return m_busy; }
    bool TeardownBusy() const { return m_busy || m_creatingInflictor; }
    std::size_t RegisteredCount() const { return m_registered; }
    // One real damage-source entity per pool/session, allocated on first DOT.
    CBaseEntity* DamageInflictor(CSOLMonsterSpawnCall& call);
    // Engine private-data destruction happens before serial/free changes.
    void EntityDestroyed(CCSOLScenarioMonster& monster);

private:
    friend class CCSOLScenarioMonster;
    friend class CCSOLMonsterModels;
    struct Slot
    {
        EntityHandle<CCSOLScenarioMonster> entity;
        // Compared only as an address by actual OnDestroy; never dereferenced.
        // Unlike EHANDLE this does not read an old edict after map revocation.
        const CCSOLScenarioMonster* identity{};
        std::uint64_t lease{};
        bool borrowed{};
        std::uint8_t priority{};
        csol::scenario::WaveReservations::Group formation{};
    };
    bool Fail(const char* reason);
    bool Validate();
    bool Return(std::size_t slot, bool clearCallbacks = true);
    bool InstallBehavior(CCSOLScenarioMonster& monster, std::unique_ptr<CCSOLMonsterBehavior> behavior);
    void Park(CCSOLScenarioMonster& monster, bool clearCallbacks = true);
    void RemoveOwned();
    std::array<Slot, CombatCapacity> m_slots{};
    std::array<std::size_t, 3> m_category{};
    csol::scenario::WaveReservations m_events;
    // Keep the normal FIFO separate so a regular full-pool eviction reuses
    // its victim instead of silently borrowing the first horde-only edict.
    // Both queues are fixed at construction. Death and respawn never allocate.
    template<std::size_t N> struct IdleQueue
    {
        std::array<std::uint8_t, N> slots{};
        std::size_t head{}, count{};
        void Push(std::size_t slot)
        {
            slots[(head + count) % N] = static_cast<std::uint8_t>(slot);
            ++count;
        }
        std::size_t Pop()
        {
            const auto slot = slots[head];
            head = (head + 1) % N;
            --count;
            return slot;
        }
    };
    static_assert(Capacity > NormalCapacity && Capacity <= 256);
    IdleQueue<NormalCapacity> m_idle;
    IdleQueue<Capacity - NormalCapacity> m_reserve;
    void ReturnSlot(std::size_t slot)
    {
        if (slot < NormalCapacity) m_idle.Push(slot);
        else m_reserve.Push(slot);
    }
    std::size_t m_active{};
    std::size_t m_registered{};
    // Do not reset across Shutdown/Initialize or ForgetMap on this owner.
    std::uint64_t m_lastLease{};
    std::uint64_t m_generation{};
    CSOLMonsterPoolState m_state{CSOLMonsterPoolState::Empty};
    std::string m_error;
    bool m_busy{};
    // Eviction callbacks may damage players or retire this session. Only a
    // nested allocation is excluded; Busy must remain false for SpawnCall.
    bool m_acquiring{};
    EHANDLE m_damageInflictor;
    bool m_creatingInflictor{};
    std::shared_ptr<const CSOLScenarioEntityAccess> m_entityAccess{std::make_shared<CSOLScenarioEntityAccess>()};
};
