// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "scenario_teddy_meteor.h"
#include "scenario_teddy_resources.h"
#include "../core/game_rules_gate.h"
#include "../core/scenario_runtime.h"
#include "../core/scenario_session.h"
#include "../../../cso_tent.hpp"
#include <array>
#include <utility>

#pragma clang fp contract(off)

LINK_ENTITY_TO_CLASS(meteor, CCSOLTeddyMeteor, CCSEntity)
LINK_ENTITY_TO_CLASS(teddybeargiftbox, CCSOLTeddyGiftBox, CCSEntity)

namespace
{
struct EntityState
{
    std::weak_ptr<CCSOLScenarioRuntime> runtime;
    std::shared_ptr<CCSOLScenarioSession> session;
    std::shared_ptr<const CSOLScenarioEntityAccess> access;
    std::shared_ptr<CSOLTeddyMeteorEffects> effects;
    EHANDLE entity, attacker;
    std::uint64_t attackerLease{};
    bool spawned{}, retired{}, busy{};

    bool Authority() const
    {
        if (!access || !access->Allowed()) return false;
        const auto owner = runtime.lock();
        return owner && !owner->Closing() && owner->session == session && session &&
            session->Map().EntityAccess() == access && effects && effects->Current(*session);
    }
    EHANDLE Attacker() const
    {
        if (!Authority()) return {};
        auto* owner = attacker.Get<CBaseEntity>();
        if (auto* monster = dynamic_cast<CCSOLScenarioMonster*>(owner))
            if (monster->Pool() != &session->Monsters() || session->Monsters().Lease(*monster) != attackerLease)
                return {};
        return owner ? attacker : EHANDLE{};
    }
};
struct Operation
{
    bool& flag;
    explicit Operation(bool& value) : flag(value) { flag = true; }
    ~Operation() { flag = false; }
};
struct Allocation
{
    std::shared_ptr<const CSOLScenarioEntityAccess> access;
    EHANDLE entity;
    bool committed{};
    ~Allocation()
    {
        // Only roll back this newly allocated host object. Completed entities
        // retain the original lifetime; a revoked map must never read edicts.
        if (committed || !access || !access->Allowed()) return;
        auto* value = entity.Get<CBaseEntity>();
        if (!value || (value->pev->flags & FL_KILLME)) return;
        value->SetThink(nullptr); value->SetTouch(nullptr); value->pev->nextthink = 0;
        UTIL_Remove(value);
    }
};
float NextThink() { return static_cast<float>(static_cast<double>(gpGlobals->time) + 0.05); }

template<class Entity, class State> void Remove(const std::shared_ptr<State>& state, Entity* entity)
{
    state->retired = true;
    if (!entity) return;
    entity->SetThink(nullptr);
    entity->SetTouch(nullptr);
    entity->pev->nextthink = 0;
    UTIL_Remove(entity);
}

// Complete each already-started packet from copied fields. Subsequent packets
// are subject to the map/entity check, as in the shared Scenario message owner.
template<class Current> bool ExplosionPair(const Vector& origin, Current current)
{
    if (!current() || g_sModelIndexFireball3 <= 0 || g_sModelIndexFireball2 <= 0) return false;
    auto* state = current();
    const auto session = state->session;
    if (!session->Messages().SendTeddyMeteorExplosion(Vector(origin.x, origin.y, origin.z + 20.0f),
        origin, g_sModelIndexFireball3, 55) || !current()) return false;
    const float x = RANDOM_FLOAT(-64.0f, 64.0f) + origin.x;
    if (!current()) return false;
    const float y = RANDOM_FLOAT(-64.0f, 64.0f) + origin.y;
    if (!current()) return false;
    const float z = RANDOM_FLOAT(30.0f, 35.0f) + origin.z;
    if (!current()) return false;
    return session->Messages().SendTeddyMeteorExplosion(Vector(x, y, z), origin,
        g_sModelIndexFireball2, 60) && current();
}
}

struct CSOLTeddyMeteorState : EntityState
{
    CCSOLTeddyMeteor* identity{};
    Vector minimum{}, maximum{};
    float damage{}, poison{}, kickSide{}, kickUp{}, deadline{};
    csol::scenario::ConfigError error;
    CCSOLTeddyMeteor* Attached() const
    {
        if (!access || !access->Allowed() || retired) return nullptr;
        auto* value = dynamic_cast<CCSOLTeddyMeteor*>(entity.Get<CBaseEntity>());
        return value && value == identity && value->m_state.get() == this &&
            !(value->pev->flags & FL_KILLME) ? value : nullptr;
    }
    CCSOLTeddyMeteor* Current() const { return Authority() ? Attached() : nullptr; }
};

struct CSOLTeddyGiftState : EntityState
{
    CCSOLTeddyGiftBox* identity{};
    float damage{}, poison{}, kickSide{}, kickUp{}, height{}, deadline{};
    bool reward{};
    std::array<int, 6> weapons{};
    csol::scenario::ConfigError error;
    CCSOLTeddyGiftBox* Attached() const
    {
        if (!access || !access->Allowed() || retired) return nullptr;
        auto* value = dynamic_cast<CCSOLTeddyGiftBox*>(entity.Get<CBaseEntity>());
        return value && value == identity && value->m_state.get() == this &&
            !(value->pev->flags & FL_KILLME) ? value : nullptr;
    }
    CCSOLTeddyGiftBox* Current() const { return Authority() ? Attached() : nullptr; }
};

namespace
{
template<class State, class Entity> void Bind(State& state, Entity& entity,
    const std::shared_ptr<CCSOLScenarioRuntime>& runtime,
    const std::shared_ptr<CCSOLScenarioSession>& session,
    const std::shared_ptr<CSOLTeddyMeteorEffects>& effects)
{
    state.runtime = runtime;
    state.session = session;
    state.access = session->Map().EntityAccess();
    state.effects = effects;
    state.entity = &entity;
    state.identity = &entity;
}
void Failure(const std::shared_ptr<CSOLTeddyMeteorState>& state, const char* reason)
{
    const auto sdk = CSOLScenarioSdkScope(CSOL_ScenarioOwnerRules(state->session.get()));
    auto* entity = sdk.Current() ? state->Attached() : nullptr;
    if (!entity) return;
    Remove(state, entity);
    CSOL_RejectGameRules(reason);
}
void Failure(const std::shared_ptr<CSOLTeddyGiftState>& state, const char* reason)
{
    const auto sdk = CSOLScenarioSdkScope(CSOL_ScenarioOwnerRules(state->session.get()));
    auto* entity = sdk.Current() ? state->Attached() : nullptr;
    if (!entity) return;
    Remove(state, entity);
    CSOL_RejectGameRules(reason);
}
}

bool CCSOLTeddyMeteor::Create(const std::shared_ptr<CCSOLScenarioRuntime>& runtime,
    CSOLMonsterSpawnCall& creator, const Vector& minimum, const Vector& maximum,
    CSOLTeddyMeteorParameters parameters, std::shared_ptr<CSOLTeddyMeteorEffects> effects,
    csol::scenario::ConfigError& error)
{
    const auto session = runtime ? runtime->session : nullptr;
    auto* host = creator.Current();
    if (!host || !session || !effects || !effects->Current(*session)) return false;
    const auto access = session->Map().EntityAccess();
    const EHANDLE attacker(host);
    const auto lease = session->Monsters().Lease(*host);
    const auto currentCreator = [&]() -> CCSOLScenarioMonster*
    {
        auto* value = creator.Current();
        return value && value == attacker.Get<CBaseEntity>() && value->Pool() == &session->Monsters() &&
            session->Monsters().Borrowed(*value) && session->Monsters().Lease(*value) == lease ? value : nullptr;
    };
    if (!currentCreator()) return false;
    const auto models = session->Models().TeddyMeteorModelIndices();
    if (!access || !access->Allowed() || models[2] <= 0)
    { error.message = "Teddy Meteor model is not prepared by its map"; return false; }
    auto* edict = CREATE_NAMED_ENTITY(MAKE_STRING("meteor"));
    if (!access->Allowed()) return false;
    const EHANDLE allocated(edict);
    const bool absent = FNullEnt(edict);
    if (!access->Allowed()) return false;
    if (allocated.Get() != edict)
    { error.message = "Teddy Meteor allocation was replaced during its engine validation"; return false; }
    if (absent) { error.message = "Teddy Meteor allocation failed"; return false; }
    Allocation allocation{access, allocated};
    if (!currentCreator()) return false;
    auto* entity = dynamic_cast<CCSOLTeddyMeteor*>(CBaseEntity::Instance(edict));
    if (!entity || entity->m_state) { error.message = "Teddy Meteor entity identity is invalid"; return false; }
    auto state = std::make_shared<CSOLTeddyMeteorState>();
    Bind(*state, *entity, runtime, session, effects);
    state->attacker = attacker; state->attackerLease = lease;
    entity->m_state = state;
    entity->pev->origin = g_vecZero;
    entity->pev->angles = g_vecZero;
    entity->pev->owner = attacker.Get();
    if (DispatchSpawn(edict) < 0 || !state->Current() || !state->spawned || !currentCreator())
    { if (auto* current = state->Attached()) Remove(state, current); error.message = "Teddy Meteor Spawn did not complete"; return false; }
    host = currentCreator();
    entity = state->Current();
    if (!host || !entity) return false;
    entity->pev->effects &= ~EF_NODRAW;
    // Original monster v128 is a reference to native origin, not stock Center.
    entity->pev->origin = Vector(host->pev->origin.x + 0.0f, host->pev->origin.y + 0.0f, host->pev->origin.z + 40.0f);
    entity->pev->velocity = Vector(0, 0, 230);
    state->minimum = minimum; state->maximum = maximum;
    state->damage = parameters.damage; state->poison = 20;
    state->kickSide = parameters.kickSide; state->kickUp = parameters.kickUp;
    entity->SetThink(&CCSOLTeddyMeteor::MeteorThink);
    entity->pev->nextthink = NextThink();
    allocation.committed = true;
    return true;
}

void CCSOLTeddyMeteor::Spawn()
{
    const auto state = m_state;
    if (!state) { CSOL_RejectGameRules("Teddy Meteor requires its actual factory-owned state"); return; }
    if (!state->Current() || !gpGlobals) return;
    pev->movetype = MOVETYPE_FLY;
    pev->solid = SOLID_NOT;
    pev->effects |= EF_NODRAW;
    SET_MODEL(edict(), CSOLTeddyMeteorEntityModels[2]);
    if (!state->Current()) return;
    pev->rendermode = kRenderTransAdd; pev->renderfx = kRenderFxNone; pev->renderamt = 5;
    if (!CSOL_ResetScenarioSequenceInfo(*this, [](const void* pointer) -> CBaseAnimating*
        { return static_cast<const CSOLTeddyMeteorState*>(pointer)->Current(); }, state.get()) || !state->Current()) return;
    pev->framerate = 2;
    SetBodygroup(0, 1);
    if (!state->Current()) return;
    state->damage = state->poison = state->kickSide = state->kickUp = 0;
    state->deadline = gpGlobals->time + 3.0f;
    state->spawned = true;
}

void CCSOLTeddyMeteor::MeteorThink()
{
    const auto state = m_state;
    if (!state || state->busy || !state->Current()) return;
    Operation operation(state->busy);
    pev->velocity.z -= 3.5f;
    if (pev->renderamt < 230) pev->renderamt += 2.5f;
    if (gpGlobals->time > state->deadline)
    {
        pev->effects |= EF_NODRAW;
        state->deadline = gpGlobals->time + 6.0f;
        SetThink(&CCSOLTeddyMeteor::ExplodeThink);
        const Vector origin = pev->origin;
        if (!ExplosionPair(origin, [&]() { return state->Current() ? state.get() : nullptr; }))
        { if (state->Current()) Failure(state, "Teddy Meteor transition explosion failed"); return; }
    }
    if (auto* entity = state->Current()) entity->pev->nextthink = NextThink();
}

void CCSOLTeddyMeteor::ExplodeThink()
{
    const auto state = m_state;
    if (!state || state->busy || !state->Current()) return;
    Operation operation(state->busy);
    if (gpGlobals->time > state->deadline) return; // Original leaves the carrier; no invented Remove.
    const float baseZ = pev->origin.z;
    const float z = RANDOM_FLOAT(-50, 200) + baseZ;
    if (!state->Current()) return;
    const float y = RANDOM_FLOAT(state->minimum.y, state->maximum.y);
    if (!state->Current()) return;
    const float x = RANDOM_FLOAT(state->minimum.x, state->maximum.x);
    if (!state->Current()) return;
    if (!CCSOLTeddyGiftBox::Create(state, Vector(x, y, z), state->error))
    { if (state->Current()) Failure(state, state->error.message.c_str()); return; }
    if (auto* entity = state->Current()) entity->pev->nextthink = gpGlobals->time + 0.1f;
}

bool CCSOLTeddyGiftBox::Create(const std::shared_ptr<CSOLTeddyMeteorState>& meteor, const Vector& origin,
    csol::scenario::ConfigError& error)
{
    if (!meteor || !meteor->Current()) return false;
    const auto runtime = meteor->runtime.lock();
    const auto session = meteor->session;
    auto* edict = CREATE_NAMED_ENTITY(MAKE_STRING("teddybeargiftbox"));
    if (!meteor->access || !meteor->access->Allowed()) return false;
    const EHANDLE allocated(edict);
    const bool absent = FNullEnt(edict);
    if (!meteor->access->Allowed()) return false;
    if (allocated.Get() != edict)
    { error.message = "Teddy gift-box allocation was replaced during its engine validation"; return false; }
    if (absent) { error.message = "Teddy gift-box allocation failed"; return false; }
    Allocation allocation{meteor->access, allocated};
    if (!meteor->Current()) return false;
    auto* entity = dynamic_cast<CCSOLTeddyGiftBox*>(CBaseEntity::Instance(edict));
    if (!entity || entity->m_state) { error.message = "Teddy gift-box identity is invalid"; return false; }
    auto state = std::make_shared<CSOLTeddyGiftState>();
    Bind(*state, *entity, runtime, session, meteor->effects);
    state->attacker = meteor->Attacker(); state->attackerLease = meteor->attackerLease;
    entity->m_state = state;
    entity->pev->origin = origin; entity->pev->angles = g_vecZero;
    entity->pev->owner = state->attacker.Get();
    if (DispatchSpawn(edict) < 0 || !state->Current() || !state->spawned || !meteor->Current())
    { if (auto* current = state->Attached()) Remove(state, current); error.message = "Teddy gift-box Spawn did not complete"; return false; }
    const float damage = meteor->damage, poison = meteor->poison, side = meteor->kickSide, up = meteor->kickUp;
    // The original discards these results; retain its engine RNG consumption.
    RANDOM_FLOAT(-350, -400); if (!state->Current() || !meteor->Current()) return false;
    RANDOM_FLOAT(-20, 50); if (!state->Current() || !meteor->Current()) return false;
    RANDOM_FLOAT(-20, 50); if (!state->Current() || !meteor->Current()) return false;
    entity = state->Current();
    entity->pev->renderamt = 250;
    state->damage = damage; state->poison = poison; state->kickSide = side; state->kickUp = up;
    state->height = 5.5f; state->weapons = {228, 223, 112, 142, 172, 203};
    entity->SetThink(&CCSOLTeddyGiftBox::GiftThink);
    entity->SetTouch(&CCSOLTeddyGiftBox::GiftTouch);
    entity->pev->nextthink = gpGlobals->time + 0.05f;
    allocation.committed = true;
    return true;
}

void CCSOLTeddyGiftBox::Spawn()
{
    const auto state = m_state;
    if (!state) { CSOL_RejectGameRules("Teddy gift box requires its actual factory-owned state"); return; }
    if (!state->Current() || !gpGlobals) return;
    const auto models = state->session->Models().TeddyMeteorModelIndices();
    if (models[0] <= 0 || models[1] <= 0) return;
    pev->movetype = MOVETYPE_TOSS; pev->solid = SOLID_TRIGGER;
    const int choice = RANDOM_LONG(0, 100);
    if (!state->Current()) return;
    SET_MODEL(edict(), CSOLTeddyMeteorEntityModels[(choice & 1) ? 0 : 1]);
    if (!state->Current()) return;
    pev->rendermode = kRenderTransAdd; pev->renderfx = kRenderFxNone; pev->renderamt = 230;
    state->reward = false;
    state->damage = state->poison = state->kickSide = state->kickUp = state->height = 0;
    state->deadline = gpGlobals->time + 10.0f;
    state->spawned = true;
}

void CCSOLTeddyGiftBox::GiftThink()
{
    const auto state = m_state;
    if (!state || state->busy || !state->Current()) return;
    Operation operation(state->busy);
    pev->nextthink = NextThink();
    if (gpGlobals->time > state->deadline) Remove(state, this);
}

void CCSOLTeddyGiftBox::GiftTouch(CBaseEntity* other)
{
    const auto state = m_state;
    if (!state || state->busy || !state->Current() || !other) return;
    Operation operation(state->busy);
    const EHANDLE touched(other);
    const int classification = other->Classify();
    if (!state->Current() || touched.Get<CBaseEntity>() != other || classification == 37) return;
    if (!(pev->flags & FL_ONGROUND) && !state->reward)
    {
        const int chance = RANDOM_LONG(0, 100);
        if (!state->Current()) return;
        if (30.0f > static_cast<float>(chance))
        {
            state->reward = true;
            pev->rendermode = kRenderNormal; pev->renderfx = kRenderFxNone; pev->renderamt = 0;
            return;
        }
    }
    if (!state->reward)
    {
        const bool done = state->effects->Explode(state->entity, state->Attacker(), state->attackerLease, state->damage, state->poison,
            state->kickSide, state->kickUp, state->height, state->error);
        if (!state->Current()) return;
        if (!done) { Failure(state, state->error.message.c_str()); return; }
        Remove(state, this);
        return;
    }
    const bool player = other->IsPlayer() != FALSE;
    if (!state->Current() || touched.Get<CBaseEntity>() != other || !player) return;
    if (!state->effects->Fireworks(state->entity, state->error))
    { if (state->Current()) Failure(state, state->error.message.c_str()); return; }
    if (!state->Current()) return;
    // Human-authorized deviation, 2026-11-12: reward weapons are deferred.
    // Keep the real fireworks/removal; do not create an empty weaponbox,
    // report a successful grant, reroll, or turn this gift into an explosion.
    if (state->Current()) Remove(state, this);
}

void CCSOLTeddyMeteor::OnDestroy()
{
    if (m_state) m_state->retired = true;
    m_state.reset();
    CBaseAnimating::OnDestroy();
}
void CCSOLTeddyGiftBox::OnDestroy()
{
    if (m_state) m_state->retired = true;
    m_state.reset();
    CBaseEntity::OnDestroy();
}
