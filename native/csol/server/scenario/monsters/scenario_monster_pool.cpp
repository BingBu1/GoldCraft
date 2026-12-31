// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "../../ammo_enchant_combat.h"
#include "scenario_monster_death.h"
#include "scenario_monster_pool.h"
#include "../../custom/body_stains.h"
#include "scenario_monster_resources.h"
#include "scenario_monster_effects.h"
#include "../core/scenario_death_notice.h"
#include "../core/game_rules_gate.h"
#include "../core/scenario_runtime.h"
#include "../core/scenario_session.h"
#include "../../damage_notice.h"
#include "../../custom/weapon_mastery.h"
#include "scenario_monster_ordinary.h"
#include "scenario_monster_factory.h"
#include "../../../scenario/monsters/monster_impact.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

LINK_ENTITY_TO_CLASS(monster_entity, CCSOLScenarioMonster, CCSEntity)

namespace
{
thread_local std::shared_ptr<const CSOLScenarioEntityAccess> spawningAccess;
struct SpawnAccessScope
{
    std::shared_ptr<const CSOLScenarioEntityAccess> previous;
    explicit SpawnAccessScope(std::shared_ptr<const CSOLScenarioEntityAccess> access)
        : previous(std::move(spawningAccess)) { spawningAccess = std::move(access); }
    ~SpawnAccessScope() { spawningAccess = std::move(previous); }
};
struct Operation
{
    bool& busy;
    explicit Operation(bool& value) : busy(value) { busy = true; }
    ~Operation() { busy = false; }
};
bool Live(CBaseEntity* entity)
{
    return entity && UTIL_IsValidEntity(entity->edict());
}
// A pool callback may replay the round without revoking map access. Check the
// pool generation before resolving old handles, then the complete lease.
struct PoolCall
{
    CCSOLMonsterPool& pool;
    CSOLScenarioSdkScope scope;
    std::shared_ptr<const CSOLScenarioEntityAccess> access;
    std::uint64_t generation, lease;
    std::size_t slot;
    CCSOLScenarioMonster* identity;
    const csol::scenario::MonsterType* type;
    std::shared_ptr<CCSOLMonsterBehavior> behavior;
    PoolCall(CCSOLMonsterPool& owner, CCSOLScenarioMonster& monster)
        : pool(owner), scope(CSOL_ScenarioOwnerRules(&owner)), access(owner.EntityAccess()),
          generation(owner.Generation()), lease(owner.Lease(monster)), slot(monster.Slot()),
          identity(&monster), type(monster.Type()), behavior(monster.RetainBehavior()) {}
    CCSOLScenarioMonster* Current() const
    {
        if ((scope.Scenario() && !scope.Current()) || !access || !access->Allowed() ||
            pool.EntityAccess() != access || pool.Generation() != generation ||
            pool.State() != CSOLMonsterPoolState::Ready) return nullptr;
        auto* monster = pool.At(slot);
        return monster == identity && monster && pool.Lease(*monster) == lease &&
            monster->Type() == type && monster->Behavior() == behavior.get() ? monster : nullptr;
    }
    CSOLMonsterEffectGuard Guard() const
    {
        return {[](const void* context) { return static_cast<const PoolCall*>(context)->Current(); }, this};
    }
};
struct FreeDispatch
{
    static thread_local FreeDispatch* active;
    const PoolCall& call;
    FreeDispatch* previous{active};
    explicit FreeDispatch(const PoolCall& value) : call(value) { active = this; }
    ~FreeDispatch() { active = previous; }
    static bool Contains(const PoolCall& call)
    {
        for (auto* entry = active; entry; entry = entry->previous)
            if (&entry->call.pool == &call.pool && entry->call.slot == call.slot &&
                entry->call.lease == call.lease) return true;
        return false;
    }
};
thread_local FreeDispatch* FreeDispatch::active{};
bool ClearPoolEffects(CCSOLMonsterPool& pool, CCSOLScenarioMonster& monster)
{
    const PoolCall call(pool, monster);
    auto effects = monster.DamageEffects();
    return effects && effects->ClearAll(call.Guard());
}
}

void CCSOLScenarioMonster::Precache()
{
    PRECACHE_MODEL(CSOLScenarioInitialMonsterModel);
}

void CCSOLScenarioMonster::Spawn()
{
    // Pool initialization sets this before DispatchSpawn: m_pool is published
    // only after Spawn has returned, so it cannot guard this precache callback.
    const auto access = spawningAccess;
    if (!access || !access->Allowed()) return;
    EHANDLE self(this);
    Precache();
    if (!access->Allowed() || self.Get<CBaseEntity>() != this || !Live(self.Get<CBaseEntity>())) return;
    pev->movetype = MOVETYPE_STEP;
    pev->solid = SOLID_SLIDEBOX;
    // No default CBaseEntity damage/death path: it deletes the edict and does
    // not implement CSO armor/rewards. Activation requires a concrete behavior.
    pev->takedamage = DAMAGE_NO;
    pev->flags |= FL_MONSTER;
    pev->deadflag = DEAD_NO;
    pev->health = pev->max_health = 100;
    pev->gravity = 1;
    pev->view_ofs = Vector(0, 0, 12);
    pev->velocity = g_vecZero;
    m_speed.emplace();
    m_host = {};
    if (!m_damageEffects) m_damageEffects = std::make_shared<CCSOLMonsterEffects>();
    m_touchComponents.emplace();
    pev->skin = std::max(pev->skin, 0);
    SetThink(nullptr);
    SetTouch(nullptr);
    SET_MODEL(edict(), CSOLScenarioInitialMonsterModel);
    if (access->Allowed() && self.Get<CBaseEntity>() == this && Live(this)) RefreshTraceHull();
}

bool CCSOLScenarioMonster::RefreshTraceHull()
{
    // Original CMonster::Spawn 113848BA sets pev+268 to 1; engine
    // 378EC297 consumes it to omit the player's final shield hitbox.
    // ReHLDS blindly subtracts one hull. Restrict this host adaptation to
    // layouts whose final shield box it can omit without removing any other
    // box (ordinary/elite models have 21 or 20). Preserve all Boss boxes.
    auto* pool = m_pool;
    const auto access = pool ? pool->EntityAccess() : spawningAccess;
    if (!access || !access->Allowed() || (pool && !pool->Borrowed(*this))) return false;
    const EHANDLE self(this);
    const auto lease = pool ? pool->Lease(*this) : 0;
    const auto slot = m_slot;
    const auto* type = m_type;
    const auto model = pev->model;
    const auto modelIndex = pev->modelindex;
    const auto* header = static_cast<const studiohdr_t*>(GET_MODEL_PTR(edict()));
    // GET_MODEL_PTR crosses an engine/plugin boundary. Access authority must
    // be checked before touching an owner or edict that it could retire.
    if (!access->Allowed() || self.Get<CBaseEntity>() != this || !Live(this) ||
        m_pool != pool || m_slot != slot || m_type != type ||
        pev->model != model || pev->modelindex != modelIndex) return false;
    if (pool && (pool->EntityAccess() != access || !pool->Borrowed(*this) ||
        pool->Lease(*this) != lease)) return false;
    pev->gamestate = HITGROUP_SHIELD_ENABLED;
    if (!header || header->numhitboxes <= 0 || header->numhitboxes > 21 || header->hitboxindex < 0 ||
        header->length < header->hitboxindex ||
        header->length - header->hitboxindex < header->numhitboxes * int(sizeof(mstudiobbox_t))) return true;
    const auto* boxes = reinterpret_cast<const mstudiobbox_t*>(
        reinterpret_cast<const byte*>(header) + header->hitboxindex);
    if (boxes[header->numhitboxes - 1].group == HITGROUP_SHIELD) pev->gamestate = HITGROUP_SHIELD_DISABLED;
    return true;
}

bool CCSOLScenarioMonster::InstallBehavior(std::unique_ptr<CCSOLMonsterBehavior> behavior)
{
    return m_pool && m_pool->InstallBehavior(*this, std::move(behavior));
}

void CCSOLScenarioMonster::TraceAttack(entvars_t* attacker, float damage,
    Vector direction, TraceResult* trace, int damageType)
{
    CSOLScenarioSdkScope scope(CSOL_ScenarioOwnerRules(m_pool));
    if (scope.Scenario() && !scope.Current()) return;
    // CSO's base trace stage scales the trace hitgroup, then queues damage;
    // TakeDamage has its own later hitgroup/armor/reward stages. Applying it
    // immediately here would break shotgun aggregation and attacker credit.
    if (!trace || !m_pool || m_pool->Busy() || !m_pool->Borrowed(*this) ||
        !m_behaviorReady || !m_behavior || pev->takedamage == DAMAGE_NO ||
        !std::isfinite(damage)) return;
    const EHANDLE self(this);
    const auto lease = m_pool->Lease(*this);
    auto* pool = m_pool;
    const auto access = pool->EntityAccess();
    auto behavior = RetainBehavior();
    m_host.lastHitgroup = trace->iHitgroup;
    if (trace->pHit && trace->pHit->pvPrivateData)
    {
        const auto* hit = CBaseEntity::Instance(trace->pHit);
        if (!access->Allowed() || pool->EntityAccess() != access ||
            self.Get<CBaseEntity>() != this || m_pool != pool ||
            pool->Lease(*this) != lease || m_behavior != behavior) return;
        // Preserve the trace's hitgroup even when only the stored group is
        // cleared for a trace referring to a different private entity.
        if (hit && hit != this) m_host.lastHitgroup = HITGROUP_GENERIC;
    }
    switch (trace->iHitgroup)
    {
    case HITGROUP_HEAD: damage *= 3.0f; break;
    case HITGROUP_CHEST:
    case HITGROUP_STOMACH: damage = static_cast<float>(static_cast<double>(damage) * 1.5); break;
    case HITGROUP_LEFTLEG:
    case HITGROUP_RIGHTLEG: damage = static_cast<float>(static_cast<double>(damage) * 0.75); break;
    default: break;
    }
    if (!std::isfinite(damage)) return;
    // Confirmed hits share one monster-owned effect path. No weapon event
    // needs a blood callback, and delayed projectiles never read active guns.
    const auto runtime = CSOL_ScenarioRuntimeForAccess(access.get());
    const auto session = runtime ? runtime->session : nullptr;
    const auto generation = runtime ? runtime->Generation() : 0;
    const auto round = session ? session->Map().RoundGeneration() : 0;
    const auto messages = session ? session->Messages() : CCSOLScenarioMessages{};
    const Vector position = trace->vecEndPos;
    csol::monster_impact::Effect impact;
    if (damage > 0 && trace->pHit == edict() &&
        (csol::monster_impact::DirectHit(damageType) || CSOL_IsMeleeStainTrace(*this, trace)))
        impact = csol::monster_impact::Classify("monster", STRING(pev->model),
            pev->solid, trace->iHitgroup, csol::monster_impact::UnknownBullet);
    const bool melee = damage > 0 && trace->pHit == edict() && CSOL_IsMeleeStainTrace(*this, trace);
    const auto* headSource = damage > 0 && trace->pHit == edict() && trace->iHitgroup == HITGROUP_HEAD
        ? CSOL_WeaponHeadTraceSource(*this, trace, attacker) : nullptr;
    const auto* rewardSource = headSource ? headSource : melee && attacker ? attacker->pContainingEntity : nullptr;
    const float priorDamage = rewardSource && gMultiDamage.hEntity.Get<CBaseEntity>() == this
        ? gMultiDamage.amount : 0.0f;
    AddMultiDamage(attacker, this, damage, damageType);
    // AddMultiDamage may flush another victim, whose hooks can change map,
    // restart the round, destroy this entity or reuse its pool slot.
    if ((!rewardSource && impact.kind == csol::monster_impact::Kind::None) || !session || !runtime ||
        !scope.Current() || !access->Allowed() || runtime->Closing() ||
        runtime->Generation() != generation || runtime->session != session ||
        &session->Monsters() != pool || pool->EntityAccess() != access ||
        session->Map().RoundGeneration() != round ||
        self.Get<CBaseEntity>() != this || m_pool != pool || !pool->Borrowed(*this) ||
        pool->Lease(*this) != lease || m_behavior != behavior) return;
    // AddMultiDamage clears the previous contact. The last accepted pellet
    // supplies the hitgroup for this victim's single death roll.
    if (rewardSource && gMultiDamage.hEntity.Get<CBaseEntity>() == this && gMultiDamage.amount == priorDamage + damage)
        CSOLWeaponHeadshotDamage::Record(*this, attacker, *rewardSource, lease, headSource != nullptr);
    if (impact.kind == csol::monster_impact::Kind::None) return;
    // Custom blood uses a local Studio mark instead of a second spray sprite.
    if (impact.kind == csol::monster_impact::Kind::Blood && CSOL_BodyStainsActive())
        CSOL_RecordBodyStains(*this, attacker, trace, direction);
    else
        messages.SendMonsterHit(position, impact.kind == csol::monster_impact::Kind::Spark, impact.amount);
}

BOOL CCSOLScenarioMonster::TakeDamage(entvars_t* inflictor, entvars_t* attacker,
    float damage, int damageType)
{
    CSOLMonsterActionDamageEntry actionEntry(*this, inflictor, attacker);
    CSOLScenarioSdkScope scope(CSOL_ScenarioOwnerRules(m_pool));
    if (scope.Scenario() && !scope.Current()) return FALSE;
    if (!m_pool || m_pool->Busy() || !m_pool->Borrowed(*this) || !m_behaviorReady || !m_behavior ||
        pev->takedamage == DAMAGE_NO)
        return FALSE;
    auto behavior = RetainBehavior();
    bool characterSkill{};
    const auto context = CSOL_ConsumeMonsterDamageContext(*this, inflictor, attacker, damageType, &characterSkill);
    const PoolCall owner(*m_pool, *this);
    namespace enchant = csol::scenario::enchant;
    const bool action = characterSkill || actionEntry.Bound();
    std::optional<enchant::combat::Dispatch> dispatch;
    if (enchant::Enabled()) dispatch.emplace(*this, attacker, action);
    const bool secondary = dispatch && dispatch->secondary;
    const CSOLMasteryHit mastery(*this, inflictor, attacker, action || secondary, damage,
        secondary ? dispatch->weapon : characterSkill ? 0 : actionEntry.WeaponId(), secondary);
    if (mastery.Enabled() && !owner.Current()) return FALSE;
    auto* ordinary = dynamic_cast<CCSOLOrdinaryMonsterBehavior*>(behavior.get());
    struct NumberOwner
    {
        const PoolCall& pool;
        CCSOLOrdinaryMonsterBehavior* ordinary;
        CCSOLOrdinaryMonsterBehavior::StatePtr state;
        bool Current() const
        {
            return pool.Current() && (!ordinary || (state && ordinary->SpawnState() == state));
        }
    } numberOwner{owner, ordinary, ordinary ? ordinary->SpawnState() : nullptr};
    const CSOLAttackNumberCall number(*this, attacker,
        [](const void* value) { return static_cast<const NumberOwner*>(value)->Current(); }, &numberOwner);
    const float before = pev->health;
    if (secondary)
        m_host.lastHitgroup = enchant::fx::SecondaryHead(*this) ? HITGROUP_HEAD : HITGROUP_GENERIC;
    const BOOL result = behavior->TakeDamageWithContext(*this, inflictor, attacker, damage, damageType, context);
    // MP11533410 retains v44's return; lethal hits returning FALSE still
    // notify. The caller's bits are passed to v44 by value in the original.
    if (number.Current())
    {
        const float amount = before - pev->health;
        if (amount > 0)
            number.Notify(amount, damageType, m_host.lastHitgroup, m_host.damageEffect, context.bytes[0x1c] != 0);
    }
    return result;
}

void CCSOLScenarioMonster::Killed(entvars_t* attacker, int gib)
{
    CSOLScenarioSdkScope scope(CSOL_ScenarioOwnerRules(m_pool));
    if (scope.Scenario() && !scope.Current()) return;
    if (m_pool && !m_pool->Busy() && m_pool->Borrowed(*this) && m_behaviorReady && m_behavior &&
        pev->deadflag != DEAD_DEAD)
    {
        auto behavior = RetainBehavior();
        behavior->Killed(*this, attacker, gib);
    }
}

void CCSOLScenarioMonster::ApplyCofMeleeControl(const Vector& direction, float pushSpeed, float staggerSeconds)
{
    if (!m_pool || !m_pool->Borrowed(*this) || !m_type || !CSOL_AppliesOrdinaryMonsterPhaseRules(*m_type) ||
        pev->deadflag != DEAD_NO || pev->health <= 0 || m_host.frozenRemaining > 0) return;
    if (csol::scenario::enchant::Enabled() && csol::scenario::enchant::fx::Frozen(*this)) return;
    const auto lease = m_pool->Lease(*this);
    auto& control = m_host.cofMelee;
    if (control.lease != lease) control = {};
    control.lease = lease;
    const float now = gpGlobals->time;
    const float length = direction.Length2D();
    if (pushSpeed > 0 && length > 0) {
        pev->velocity.x = direction.x * (pushSpeed / length);
        pev->velocity.y = direction.y * (pushSpeed / length);
        // The native melee path leaves engine physics in charge of displacement
        // and gives navigation up to one second before it can overwrite velocity.
        control.pushUntil = now + 1.0f;
        control.recovery = std::max(control.recovery, staggerSeconds);
    } else {
        pev->velocity.x = pev->velocity.y = 0;
        control.staggerUntil = std::max(control.staggerUntil, now + std::max(control.recovery, staggerSeconds));
        control.pushUntil = control.recovery = 0;
    }
}

bool CCSOLScenarioMonster::UpdateCofMeleeControl(float now)
{
    auto& control = m_host.cofMelee;
    if (!control.lease) return false;
    if (pev->deadflag != DEAD_NO || pev->health <= 0 || !m_pool || m_pool->Lease(*this) != control.lease) {
        control = {};
        return false;
    }
    if (control.pushUntil > 0) {
        const float speedSquared = pev->velocity.x * pev->velocity.x + pev->velocity.y * pev->velocity.y;
        if (now < control.pushUntil && speedSquared > 1.f) return true;
        control.staggerUntil = std::max(control.staggerUntil, now + control.recovery);
        control.pushUntil = control.recovery = 0;
    }
    if (now < control.staggerUntil) return true;
    control = {};
    return false;
}

void CCSOLScenarioMonster::BehaviorThink()
{
    CSOLScenarioSdkScope scope(CSOL_ScenarioOwnerRules(m_pool));
    if (scope.Scenario() && !scope.Current()) return;
    if (m_pool && !m_pool->Busy() && m_pool->Borrowed(*this) && m_behaviorReady && m_behavior)
    {
        const auto behavior = RetainBehavior();
        auto* pool = m_pool;
        const auto access = pool->EntityAccess();
        const EHANDLE self(this);
        const auto lease = pool->Lease(*this);
        const auto current = [&]
        {
            return (!scope.Scenario() || scope.Current()) && access && access->Allowed() &&
                self.Get<CBaseEntity>() == this && m_pool == pool &&
                pool->EntityAccess() == access && pool->Borrowed(*this) &&
                pool->Lease(*this) == lease && m_behaviorReady && m_behavior == behavior;
        };
        const auto report = [&]
        {
            if (!current()) return true;
            const auto failure = behavior->Failure();
            if (failure.empty()) return false;
            const std::string reason = "scenario monster behavior failed (type=" +
                std::to_string(m_typeId) + ", pool_slot=" + std::to_string(m_slot) +
                ", skill=" + std::to_string(m_type ? m_type->skill : 0) + "): " +
                std::string(failure);
            // Retire dispatch before the diagnostic callback can reenter.
            // Keep the original error intact; the factory may enable only
            // a successfully reset behavior on a subsequent spawn.
            m_behaviorReady = false;
            pev->nextthink = 0;
            SetThink(nullptr);
            CSOL_RejectGameRules(reason.c_str());
            return true;
        };
        if (report()) return;
        behavior->Think(*this);
        report();
    }
}

bool CCSOLScenarioMonster::SetTouchComponent(std::size_t index,
    std::shared_ptr<CCSOLMonsterTouchComponent> component)
{
    if (m_destroying || !m_touchComponents || index >= m_touchComponents->size()) return false;
    (*m_touchComponents)[index] = std::move(component);
    return true;
}

void CCSOLScenarioMonster::Touch(CBaseEntity* other)
{
    CSOLScenarioSdkScope scope(CSOL_ScenarioOwnerRules(m_pool));
    if (scope.Scenario() && !scope.Current()) return;
    // CMonster vEC=11387890 is a virtual override, independent of the stock
    // m_pfnTouch member. Ownership checks adapt it to the reusable SDK pool.
    if (!m_pool || m_pool->Busy() || !m_pool->Borrowed(*this) || !m_behaviorReady || !m_behavior)
        return;
    const EHANDLE self(this), target(other);
    auto* pool = m_pool;
    const auto access = pool->EntityAccess();
    const auto lease = pool->Lease(*this);
    auto behavior = RetainBehavior();
    const auto current = [&]()
    {
        return access->Allowed() && pool->EntityAccess() == access &&
            self.Get<CBaseEntity>() == this && m_pool == pool &&
            pool->Borrowed(*this) && pool->Lease(*this) == lease && m_behavior == behavior &&
            m_touchComponents && (!other || target.Get<CBaseEntity>());
    };
    behavior->Touch(*this, other);
    if (!current()) return;
    for (std::size_t i = 0; i < m_touchComponents->size(); ++i)
    {
        auto component = (*m_touchComponents)[i];
        if (component) component->Touch(*this, target.Get<CBaseEntity>());
        if (!current()) return;
    }
    if (csol::scenario::enchant::Enabled())
        csol::scenario::enchant::fx::Contact(*this, target.Get<CBaseEntity>());
}

void CCSOLScenarioMonster::FreeThink()
{
    CompleteFree();
}

bool CCSOLScenarioMonster::CompleteFree()
{
    if (!m_pool || m_pool->Busy() || !m_pool->EntityAccessAllowed()) return false;
    const PoolCall call(*m_pool, *this);
    if (!call.Current() || FreeDispatch::Contains(call)) return false;
    const FreeDispatch dispatch(call);
    if (call.behavior) call.behavior->BeforeFree(*this);
    // The original Free prefix precedes the duplicate-return check. Keep it
    // valid for ParkForDeath, but pin its behavior and check map authority
    // before reading an edict which a death callback may have retired.
    if (!call.Current()) return false;
    return call.pool.Free(*this);
}

void CCSOLScenarioMonster::OnDestroy()
{
    auto* owner = m_pool;
    auto scope = owner ? CSOLScenarioSdkScope(CSOL_ScenarioOwnerRules(owner)) : CSOLScenarioSdkScope{};
    if (m_destroying) return;
    m_destroying = true;
    // Even detached exports can outlive map access. The rules reset the
    // stain registry on retirement. Always finish private-data cleanup.
    if (owner ? owner->EntityAccessAllowed() : scope.Current()) CSOL_ClearBodyStain(*this);
    m_pool = nullptr; // Destructors may reenter; detach before releasing them.
    m_type = nullptr;
    m_behaviorReady = false;
    m_speed.reset();
    m_touchComponents.reset();
    m_championLease.reset();
    auto effects = std::move(m_damageEffects);
    if (owner) owner->EntityDestroyed(*this);
    auto behavior = std::move(m_behavior);
    CBaseAnimating::OnDestroy();
    behavior.reset(); // Engine Mem_Free does not run the C++ destructor.
    effects.reset(); // Destruction only; map removal does not notify DOTs.
}

CCSOLMonsterPool::~CCSOLMonsterPool()
{
    Shutdown();
}

bool CCSOLMonsterPool::InstallBehavior(CCSOLScenarioMonster& monster,
    std::unique_ptr<CCSOLMonsterBehavior> behavior)
{
    if (m_busy || !behavior || !Borrowed(monster)) return false;
    Operation operation(m_busy);
    const auto index = monster.m_slot;
    monster.m_behaviorReady = false;
    auto previous = std::move(monster.m_behavior);
    previous.reset();
    auto* current = At(index);
    if (current != &monster || !current || !Borrowed(*current)) return false;
    current->m_behavior = std::move(behavior);
    current->m_behaviorReady = true;
    return true;
}

bool CCSOLMonsterPool::Fail(const char* reason)
{
    m_error = reason;
    m_state = CSOLMonsterPoolState::Failed;
    return false;
}

CCSOLScenarioMonster* CCSOLMonsterPool::At(std::size_t slot) const
{
    // FClassnameIs expands STRING and reads the engine's string table. Check
    // it before resolving this slot, including teardown and missing-service
    // failures reached indirectly through a captured death's Lease check.
    if (!EntityAccessAllowed() || !gpGlobals || !gpGlobals->pStringBase || slot >= m_slots.size()) return nullptr;
    auto* base = m_slots[slot].entity.Get<CBaseEntity>();
    const char* classname = slot < Capacity ? "monster_entity" : CSOLSpecialClassnames[slot - Capacity];
    if (!Live(base) || !FClassnameIs(base->pev, classname)) return nullptr;
    auto* entity = dynamic_cast<CCSOLScenarioMonster*>(base);
    return entity && entity->m_pool == this && entity->m_slot == slot ? entity : nullptr;
}

CCSOLScenarioMonster* CCSOLMonsterPool::ResolveLease(std::size_t slot, std::uint64_t lease,
    bool requireBorrowed) const
{
    if (!lease || m_state != CSOLMonsterPoolState::Ready || slot >= m_slots.size()) return nullptr;
    const auto& entry = m_slots[slot];
    if (entry.lease != lease || (requireBorrowed && !entry.borrowed)) return nullptr;
    // At validates entity access, handle serial, classname, RTTI, slot and pool.
    return At(slot);
}

bool CCSOLMonsterPool::Borrowed(const CCSOLScenarioMonster& monster) const
{
    return EntityAccessAllowed() && m_state == CSOLMonsterPoolState::Ready && monster.m_slot < m_slots.size() &&
        At(monster.m_slot) == &monster && m_slots[monster.m_slot].borrowed;
}

std::uint64_t CCSOLMonsterPool::Lease(const CCSOLScenarioMonster& monster) const
{
    if (!EntityAccessAllowed() || m_state != CSOLMonsterPoolState::Ready || monster.m_slot >= m_slots.size() ||
        At(monster.m_slot) != &monster) return 0;
    return m_slots[monster.m_slot].lease;
}

void CCSOLMonsterPool::Park(CCSOLScenarioMonster& monster, bool clearCallbacks)
{
    CSOL_ClearBodyStain(monster);
    monster.HostState().gibbed = false;
    monster.pev->effects |= EF_NODRAW;
    monster.pev->solid = SOLID_NOT;
    monster.pev->movetype = MOVETYPE_NONE;
    monster.pev->health = 0;
    monster.pev->deadflag = DEAD_DEAD;
    if (clearCallbacks)
    {
        monster.m_behaviorReady = false;
        monster.SetThink(nullptr);
        monster.SetTouch(nullptr);
    }
    // Original Free leaves nextthink, type identity and behavior intact.
}

void CCSOLMonsterPool::RemoveOwned()
{
    const auto access = m_entityAccess;
    if (!access->Allowed()) return;
    const auto inflictor = m_damageInflictor;
    m_damageInflictor = static_cast<CBaseEntity*>(nullptr);
    if (Live(inflictor.Get<CBaseEntity>())) UTIL_Remove(inflictor.Get<CBaseEntity>());
    for (auto& slot : m_slots)
    {
        if (!access->Allowed()) return;
        auto* base = slot.entity.Get<CBaseEntity>();
        // A matching private object marked FL_KILLME still needs detaching;
        // its OnDestroy runs later and must not call a dead pool owner.
        auto* monster = base ? dynamic_cast<CCSOLScenarioMonster*>(base) : nullptr;
        if (monster && monster->m_pool == this)
        {
            monster->m_pool = nullptr;
            monster->m_type = nullptr;
            monster->m_behaviorReady = false;
            monster->SetThink(nullptr);
            monster->SetTouch(nullptr);
            const auto handle = slot.entity;
            slot = {};
            if (m_registered) --m_registered;
            auto behavior = std::move(monster->m_behavior);
            auto effects = std::move(monster->m_damageEffects);
            behavior.reset();
            effects.reset();
            // A concrete behavior's destructor may invoke engine callbacks.
            // Resolve the entity again before touching its private data.
            if (!access->Allowed()) return;
            base = handle.Get<CBaseEntity>();
            if (Live(base) && base == monster && dynamic_cast<CCSOLScenarioMonster*>(base) == monster)
                UTIL_Remove(base);
        }
        slot = {};
    }
    m_idle = {};
    m_reserve = {};
    m_active = 0;
    m_registered = 0;
    m_category = {};
    m_events = {};
}

bool CCSOLMonsterPool::Initialize()
{
    if (!EntityAccessAllowed() || m_busy || m_state != CSOLMonsterPoolState::Empty) return false;
    Operation operation(m_busy);
    ++m_generation;
    m_error.clear();
    for (std::size_t i = 0; i < Capacity; ++i)
    {
        const auto name = ALLOC_STRING("monster_entity");
        if (!EntityAccessAllowed()) return false;
        const auto edict = CREATE_NAMED_ENTITY(name);
        if (!EntityAccessAllowed()) return false;
        EHANDLE created(edict);
        const bool nullEntity = FNullEnt(edict);
        if (!EntityAccessAllowed()) return false;
        if (nullEntity || created.Get() != edict)
        {
            RemoveOwned();
            return Fail("scenario monster entity allocation failed");
        }
        SpawnAccessScope spawnAccess(m_entityAccess);
        const int result = DispatchSpawn(edict);
        if (!EntityAccessAllowed()) return false;
        auto* base = created.Get<CBaseEntity>();
        auto* monster = Live(base) && FClassnameIs(base->pev, "monster_entity") ?
            dynamic_cast<CCSOLScenarioMonster*>(base) : nullptr;
        if (result < 0 || !monster || monster->m_pool || m_state == CSOLMonsterPoolState::Failed)
        {
            if (Live(base) && (!monster || !monster->m_pool)) UTIL_Remove(base);
            RemoveOwned();
            return Fail("scenario monster Spawn rejected or returned an invalid private object");
        }
        monster->m_pool = this;
        monster->m_slot = i;
        monster->m_type = nullptr;
        m_slots[i].entity = monster;
        m_slots[i].identity = monster;
        ++m_registered;
        Park(*monster);
        ReturnSlot(i);
    }
    // A later Spawn callback can remove an earlier slot. Do not overwrite its
    // failure notification with Ready after validating only the newest entity.
    if (m_state == CSOLMonsterPoolState::Failed || !Validate())
    {
        RemoveOwned();
        return Fail("scenario monster pool changed during initialization");
    }
    m_state = CSOLMonsterPoolState::Ready;
    return true;
}

bool CCSOLMonsterPool::Shutdown()
{
    if (m_busy) return false;
    Operation operation(m_busy);
    ++m_generation;
    RemoveOwned();
    // Engine teardown owns the remaining OnDestroy calls after revocation.
    // Their registration records must survive until those calls have returned.
    if (m_registered) return false;
    m_state = CSOLMonsterPoolState::Empty;
    m_error.clear();
    return true;
}

bool CCSOLMonsterPool::BindEntityAccess(std::shared_ptr<const CSOLScenarioEntityAccess> access)
{
    if (!access || !access->Allowed() || m_busy || m_registered ||
        m_state != CSOLMonsterPoolState::Empty) return false;
    m_entityAccess = std::move(access);
    return true;
}

bool CCSOLMonsterPool::ForgetMap()
{
    // Never abandon live entities that still point to this owner. Shutdown or
    // actual engine OnDestroy must detach them before forgetting the map.
    if (m_busy || m_registered) return false;
    ++m_generation;
    m_slots = {};
    m_damageInflictor = static_cast<CBaseEntity*>(nullptr);
    m_idle = {};
    m_reserve = {};
    m_active = 0;
    m_category = {};
    m_events = {};
    m_state = CSOLMonsterPoolState::Empty;
    m_error.clear();
    return true;
}

bool CCSOLMonsterPool::AttachSpecial(CSOLSpecialKind kind, CCSOLScenarioMonster& monster,
    const csol::scenario::MonsterType& type)
{
    const auto index = static_cast<std::size_t>(kind);
    if (index >= CSOLSpecialClassnames.size() || !EntityAccessAllowed() ||
        m_state != CSOLMonsterPoolState::Ready || m_busy || m_slots[SpecialSlot(kind)].identity ||
        monster.m_pool || !Live(&monster) || !FClassnameIs(monster.pev, CSOLSpecialClassnames[index]) ||
        m_lastLease == std::numeric_limits<std::uint64_t>::max()) return false;
    Operation operation(m_busy);
    auto& slot = m_slots[SpecialSlot(kind)];
    slot.entity = &monster;
    slot.identity = &monster;
    slot.lease = ++m_lastLease;
    slot.borrowed = true;
    monster.m_slot = SpecialSlot(kind);
    monster.m_pool = this;
    monster.m_type = &type;
    monster.m_typeId = type.id;
    monster.m_damageEffects = std::make_shared<CCSOLMonsterEffects>();
    ++m_registered;
    return true;
}

bool CCSOLMonsterPool::Validate()
{
    for (std::size_t i = 0; i < Capacity; ++i)
        if (!At(i)) return Fail("scenario monster pool lost an owned entity");
    return true;
}

bool CCSOLMonsterPool::Return(std::size_t slot, bool clearCallbacks)
{
    auto* monster = At(slot);
    if (!monster) return Fail("scenario monster return has no valid entity");
    // ParkForDeath keeps the lease for the pending money and drop callbacks.
    if (clearCallbacks && csol::scenario::enchant::Enabled())
        csol::scenario::enchant::fx::Retire(*monster);
    auto& record = m_slots[slot];
    if (slot >= Capacity)
    {
        // A special has its own edict. Detach before removal can reenter.
        record = {};
        --m_registered;
        monster->m_pool = nullptr;
        monster->m_type = nullptr;
        monster->m_behaviorReady = false;
        monster->pev->takedamage = DAMAGE_NO;
        monster->SetThink(nullptr);
        monster->SetTouch(nullptr);
        UTIL_Remove(monster);
        return true;
    }
    // NODRAW is the original guard against duplicate return. Do not infer
    // that a non-solid/dead entity has already returned: death precedes Free.
    if (record.borrowed && (!(monster->pev->effects & EF_NODRAW) || monster->HostState().gibbed))
    {
        if (!m_active || !m_category[record.priority])
            return Fail("scenario monster pool counters are inconsistent");
        if (monster->m_championLease) monster->m_championLease->Return();
        monster->m_championLease.reset();
        Park(*monster, clearCallbacks);
        record.borrowed = false;
        --m_active;
        --m_category[record.priority];
        m_events.Return(record.priority, record.formation);
        record.formation = csol::scenario::WaveReservations::None;
        ReturnSlot(slot);
    }
    else if (clearCallbacks)
    {
        monster->SetThink(nullptr);
        monster->SetTouch(nullptr);
    }
    return true;
}

bool CCSOLMonsterPool::Free(CCSOLScenarioMonster& monster)
{
    if (!EntityAccessAllowed() || m_busy || m_state != CSOLMonsterPoolState::Ready || At(monster.m_slot) != &monster)
        return false;
    Operation operation(m_busy);
    return Return(monster.m_slot);
}

bool CCSOLMonsterPool::ParkForDeath(CCSOLScenarioMonster& monster)
{
    if (!EntityAccessAllowed() || m_busy || m_state != CSOLMonsterPoolState::Ready || At(monster.m_slot) != &monster)
        return false;
    Operation operation(m_busy);
    return Return(monster.m_slot, false);
}

bool CCSOLMonsterPool::RestartRound()
{
    if (m_busy || m_state != CSOLMonsterPoolState::Ready) return false;
    Operation operation(m_busy);
    ++m_generation;
    if (!Validate()) return false;
    for (std::size_t slot = Capacity; slot < CombatCapacity; ++slot)
        if (At(slot) && !Return(slot)) return false;
    // Preserve idle FIFO. Append only borrowed slots, in ascending slot order.
    for (std::size_t i = 0; i < Capacity; ++i)
    {
        // Destination round reset must not carry an old player's DOT into
        // the new round. Ordinary Free and early death parking still retain it.
        if (!ClearPoolEffects(*this, *At(i))) return Fail("scenario round effect cleanup cancelled");
        if (!Return(i)) return false;
        At(i)->m_type = nullptr;
    }
    m_events = {};
    return true;
}

CCSOLScenarioMonster* CCSOLMonsterPool::Acquire(const csol::scenario::MonsterType& type,
    int point, csol::scenario::SpawnPoints& points, std::span<const std::size_t> protectedSlots,
    const csol::scenario::MonsterType** previousType, const CCSOLScenarioMessages* messages,
    Budget budget)
{
    if (previousType) *previousType = nullptr;
    CSOLScenarioSdkScope scope(CSOL_ScenarioOwnerRules(this));
    if ((scope.Scenario() && !scope.Current()) || !EntityAccessAllowed() ||
        m_busy || m_acquiring || m_state != CSOLMonsterPoolState::Ready) return nullptr;
    Operation acquisition(m_acquiring);
    if (!Validate()) return nullptr;
    if (type.priority < 0 || type.priority > 2)
    {
        Fail("unsupported scenario monster priority");
        return nullptr;
    }
    const auto priority = static_cast<std::size_t>(type.priority);
    if (!CategoryAvailable(type, budget)) return nullptr;
    if (m_lastLease == std::numeric_limits<std::uint64_t>::max())
    {
        Fail("scenario monster lease identity exhausted");
        return nullptr;
    }
    // Leave the normal FIFO closed to generic spawns after a horde.
    // A held event seat was already deducted during actual expansion.
    const auto limit = budget == Budget::Horde || m_events.Held(type) ? Capacity : NormalCapacity;
    // A modern champion may itself have a nonzero priority. It must not
    // consume the last physical slot held for a requested formation.
    if (m_active < limit && priority != 2 &&
        limit - m_active <= m_events.Vacant(0) + m_events.Vacant(1) && !m_events.Claims(type))
        return nullptr;
    if (m_active >= limit)
    {
        if (priority == 0 || (m_events.classic && m_active == limit)) return nullptr;
        // MP 11384DA0. After a horde, allow at most a one-for-one
        // priority replacement until excess survivors die naturally.
        const auto before = m_active;
        for (std::size_t i = 0; i < Capacity; ++i)
        {
            if (!m_slots[i].borrowed) continue;
            const auto* oldType = At(i)->m_type;
            if (!oldType || oldType->priority != 0 || m_events.Protects(*oldType) ||
                std::find(protectedSlots.begin(), protectedSlots.end(), i) != protectedSlots.end()) continue;
            auto* old = At(i);
            const PoolCall call(*this, *old);
            if (!messages)
            { Fail("scenario eviction death notice service is unavailable"); return nullptr; }
            // Original 11384EE0 notifies clients before changing the host.
            // Copy IDs: a message callback can retire the owning session.
            const auto notification = *messages;
            csol::scenario::ConfigError error;
            const bool sent = CSOL_SendMonsterDeathNotice(notification, call.Guard(), error);
            if (!call.Current()) return nullptr;
            if (!sent) { Fail(error.message.c_str()); return nullptr; }
            old->pev->health = 0;
            old->pev->movetype = MOVETYPE_TOSS;
            old->pev->flags &= ~FL_ONGROUND;
            // Original eviction has no alive/solid gate. A dying ordinary
            // monster can return its point quota again here before Free.
            points.ReturnPointQuota(old->pev->team, old->m_spawnPoint);
            old->pev->takedamage = DAMAGE_NO;
            old->pev->deadflag = DEAD_DEAD;
            old->pev->solid = SOLID_NOT;
            if (!old->CompleteFree() || !call.Current()) return nullptr;
            old->m_host.nonlethalDamage = 0.0f;
            old->m_host.damageScaleCount = 0;
            old->m_host.damageScale = 1.0f;
            const bool cleared = ClearPoolEffects(*this, *old);
            if (!call.Current()) return nullptr;
            if (!cleared)
            { Fail("scenario evicted monster effect cleanup cancelled"); return nullptr; }
            break;
        }
        if (m_active >= before) return nullptr;
    }
    if (!m_idle.count && !m_reserve.count) return nullptr;
    Operation operation(m_busy);
    const auto index = m_idle.count ? m_idle.Pop() : m_reserve.Pop();
    auto* monster = At(index);
    auto& slot = m_slots[index];
    slot.lease = ++m_lastLease;
    slot.borrowed = true;
    // Host callback guard, not a CSO status. A cancelled old-lease message
    // cannot keep the next borrow locked or clear its limits on unwinding.
    monster->SpeedState().clearingLimits = false;
    slot.priority = static_cast<std::uint8_t>(priority);
    ++m_active;
    ++m_category[priority];
    slot.formation = m_events.Acquire(type);
    if (budget == Budget::Horde &&
        (m_category[0] + m_events.Vacant(0) > RegularLimit() ||
         m_active + m_events.Vacant(0) + m_events.Vacant(1) > NormalCapacity))
        m_events.HoldHordeSeats();
    if (previousType) *previousType = monster->m_type;
    monster->m_type = &type;
    monster->m_host.soulControl.Clear(monster->pev->gravity);
    monster->m_host.soulContributors = 0;
    monster->m_host.cofMelee = {};
    monster->m_typeId = type.id;
    monster->m_spawnPoint = point;
    monster->m_behaviorReady = false;
    monster->pev->team = 1;
    monster->pev->flags = FL_MONSTER;
    monster->pev->effects &= ~EF_NODRAW;
    monster->pev->deadflag = DEAD_NO;
    monster->pev->solid = SOLID_SLIDEBOX;
    monster->pev->movetype = MOVETYPE_STEP;
    // Attribute/behavior installation is not implemented by the pool. Keep
    // this intermediate object non-damageable with no scheduled old behavior.
    monster->pev->takedamage = DAMAGE_NO;
    monster->SetThink(nullptr);
    monster->SetTouch(nullptr);
    return monster;
}

bool CCSOLMonsterPool::BeginDeath(CCSOLScenarioMonster& monster, float freeAt,
    csol::scenario::SpawnPoints& points)
{
    if (m_busy || monster.Slot() >= Capacity || !Borrowed(monster) || monster.pev->deadflag == DEAD_DEAD ||
        !std::isfinite(freeAt) || freeAt <= 0) return false;
    Operation operation(m_busy);
    if (m_slots[monster.m_slot].priority != 2)
        points.ReturnPointQuota(monster.pev->team, monster.m_spawnPoint);
    monster.pev->takedamage = DAMAGE_NO;
    monster.pev->deadflag = DEAD_DEAD;
    monster.pev->solid = SOLID_NOT;
    monster.m_host.soulControl.Clear(monster.pev->gravity);
    monster.m_host.cofMelee = {};
    monster.SetThink(&CCSOLScenarioMonster::FreeThink);
    monster.pev->nextthink = freeAt;
    return true;
}

bool CCSOLMonsterPool::HasSolidMonster(int type) const
{
    if (m_state != CSOLMonsterPoolState::Ready) return false;
    for (std::size_t i = 0; i < Capacity; ++i)
        if (const auto* monster = At(i); monster && monster->pev->solid != SOLID_NOT &&
            monster->TypeId() == type) return true;
    return false;
}

std::size_t CCSOLMonsterPool::CategoryCount(std::size_t priority) const
{
    return priority < m_category.size() ? m_category[priority] : 0;
}

void CCSOLMonsterPool::EntityDestroyed(CCSOLScenarioMonster& monster)
{
    if (monster.m_slot >= m_slots.size()) return;
    // The engine guarantees this private object for the OnDestroy call only.
    // Other edicts may already be gone; compare a saved address, not EHANDLE.
    if (m_slots[monster.m_slot].identity != &monster) return;
    m_slots[monster.m_slot] = {};
    if (m_registered) --m_registered;
    if (monster.m_slot < Capacity && EntityAccessAllowed()) Fail("scenario monster private data was destroyed before pool shutdown");
}
