// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "scenario_teddy_tentacle.h"
#include "../monsters/scenario_monster_factory.h"
#include "../core/scenario_runtime.h"
#include "../core/scenario_session.h"
#include "../core/scenario_player_runtime.h"
#include "../core/scenario_player_impulse.h"
#include "../core/scenario_messages.h"
#include "../core/game_rules_gate.h"
#include "../../../cso_tent.hpp"
#include "../../../scenario/bosses/oberon_combat.hpp"
#include <algorithm>
#include <cmath>
#include <string_view>

#pragma clang fp contract(off)
LINK_ENTITY_TO_CLASS(tentacle, CCSOLTeddyTentacle, CCSEntity)

namespace
{
namespace candy = csol::scenario::teddy;
bool Finite(const Vector& v)
{ return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
auto Coordinates(const Vector& v) { return std::array{v.x, v.y, v.z}; }
}

bool CSOLTeddyTentacleResources::Ready() const
{
    return sound > 0 && pierceSound > 0 && std::all_of(models.begin(), models.end(),
        [](int value) { return value > 0 && value <= 32767; });
}

bool CSOL_PrecacheTeddyTentacleResources(
    const std::shared_ptr<const CSOLScenarioEntityAccess>& access,
    CSOLTeddyTentacleResources& resources, csol::scenario::ConfigError& error)
{
    resources = {};
    CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(access.get()));
    const auto current = [&] { return sdk.Current() && access && access->Allowed(); };
    if (!current()) return false;
    if (!g_engfuncs.pfnPrecacheModel || !g_engfuncs.pfnPrecacheSound)
    { error.message = "Teddy tentacle precache services are unavailable"; return false; }
    CSOLTeddyTentacleResources candidate;
    // 113E7C10 order: every variant model, candy sound after bear_candy,
    // pierce sound last. Repeated precache returns the same index.
    for (const auto* model : CSOLTentaclePrecacheModels)
    {
        if (PRECACHE_MODEL(const_cast<char*>(model)) <= 0)
        { error.message = "Teddy tentacle variant model failed to precache"; return false; }
        if (!current()) return false;
        if (std::string_view(model) == "models/bear_candy.mdl")
        {
            candidate.sound = PRECACHE_SOUND(const_cast<char*>(CSOLTeddyTentacleSound));
            if (!current()) return false;
        }
    }
    candidate.pierceSound = PRECACHE_SOUND(const_cast<char*>(CSOLTentaclePierceSound));
    if (!current()) return false;
    for (std::size_t i = 0; i < candidate.models.size(); ++i)
    {
        candidate.models[i] = PRECACHE_MODEL(const_cast<char*>(CSOLTeddyTentacleModels[i]));
        if (!current()) return false;
    }
    if (!candidate.Ready())
    { error.message = "Teddy tentacle required model or sound failed to precache"; return false; }
    resources = candidate;
    return true;
}

struct CSOLTeddyTentacleState
{
    std::weak_ptr<CCSOLScenarioRuntime> runtime;
    std::shared_ptr<CCSOLScenarioSession> session;
    std::shared_ptr<CCSOLScenarioPlayerRuntime> players;
    std::shared_ptr<const CSOLScenarioEntityAccess> access;
    std::weak_ptr<CSOLTeddyTentacleEffects> effects;
    EHANDLE entity, creator;
    const CCSOLTeddyTentacle* identity{};
    std::uint64_t round{}, creatorLease{};
    candy::CandyConfiguration configuration;
    candy::CandyClock clock;
    CSOLTeddyTentacleResources resources;
    int type{CSOLTentacleCandy};
    bool ready{}, spawned{}, retired{}, busy{};

    bool Authority() const
    {
        const auto owner = runtime.lock();
        const auto writer = effects.lock();
        return owner && !owner->Closing() && session && owner->session == session &&
            owner->players == players && players && players->Active() &&
            access && access->Allowed() && session->Map().EntityAccess() == access &&
            session->State() == CSOLScenarioSessionState::Active &&
            session->Map().RoundGeneration() == round && writer &&
            writer->Access() == access.get() && writer->Current();
    }
    CCSOLTeddyTentacle* Attached() const
    {
        if (retired || !access || !access->Allowed()) return nullptr;
        auto* current = dynamic_cast<CCSOLTeddyTentacle*>(entity.Get<CBaseEntity>());
        return current && current == identity && current->m_state.get() == this &&
            !(current->pev->flags & FL_KILLME) ? current : nullptr;
    }
    CCSOLScenarioMonster* Creator() const
    {
        if (!Authority()) return nullptr;
        auto* current = dynamic_cast<CCSOLScenarioMonster*>(creator.Get<CBaseEntity>());
        return current && !(current->pev->flags & FL_KILLME) &&
            current->Pool() == &session->Monsters() && session->Monsters().Borrowed(*current) &&
            session->Monsters().Lease(*current) == creatorLease ? current : nullptr;
    }
    CCSOLTeddyTentacle* Current(const CSOLScenarioSdkScope& sdk) const
    { return sdk.Current() && Creator() ? Attached() : nullptr; }
    void Remove(const CSOLScenarioSdkScope& sdk)
    {
        // Retiring a round-old entity is allowed while this map remains
        // accessible. Revocation must be tested before EHANDLE, even when
        // the callback changed the rules without freeing the SDK edict.
        auto* current = sdk.Current() ? Attached() : nullptr;
        retired = true;
        if (!current) return;
        current->SetThink(nullptr);
        current->SetTouch(nullptr);
        current->pev->nextthink = 0;
        UTIL_Remove(current);
    }
    candy::CandyConfiguration Configuration(const CSOLScenarioSdkScope& sdk) const
    {
        auto value = configuration;
        if (const auto* current = Current(sdk)) value.origin = Coordinates(current->pev->origin);
        return value;
    }
};

namespace
{
bool ContinueVisual(const std::shared_ptr<CSOLTeddyTentacleState>& state,
    const CSOLScenarioSdkScope& sdk, bool sent, CSOLScenarioVisual visual, const char* detail = nullptr)
{
    if (!state->Current(sdk)) return false;
    if (sent) return true;
    state->session->Messages().WarnVisualFailure(visual, detail);
    return state->Current(sdk) != nullptr;
}

struct Operation
{
    std::shared_ptr<CSOLTeddyTentacleState> state;
    explicit Operation(std::shared_ptr<CSOLTeddyTentacleState> value) : state(std::move(value))
    { state->busy = true; }
    ~Operation() { state->busy = false; }
};

// EHANDLE catches engine deletion/reallocation. Player nativeSpawnSerial and
// monster pool lease additionally catch reuse which retains that same edict.
struct Target
{
    std::shared_ptr<CSOLTeddyTentacleState> state;
    const CSOLScenarioSdkScope& sdk;
    EHANDLE entity;
    CBaseEntity* identity{};
    std::shared_ptr<const CSOLScenarioPlayerRuntimeState> playerState;
    std::uint64_t spawn{}, lease{};
    int spawns{};
    bool player{}, monster{};

    Target(std::shared_ptr<CSOLTeddyTentacleState> owner, const CSOLScenarioSdkScope& scope,
        CBaseEntity* target) : state(std::move(owner)), sdk(scope), entity(target), identity(target)
    {
        if (auto* p = dynamic_cast<CBasePlayer*>(target))
        {
            player = true; spawns = p->m_iNumSpawns;
            playerState = state->players->Find(entity);
            if (playerState) spawn = playerState->nativeSpawnSerial;
        }
        if (auto* m = dynamic_cast<CCSOLScenarioMonster*>(target))
        { monster = true; lease = state->session->Monsters().Lease(*m); }
    }
    CBaseEntity* Current() const
    {
        if (!state->Current(sdk)) return nullptr;
        if (player && (!playerState || state->players->Find(entity) != playerState ||
            playerState->nativeSpawnSerial != spawn)) return nullptr;
        auto* target = entity.Get<CBaseEntity>();
        if (!target || target != identity || (target->pev->flags & FL_KILLME)) return nullptr;
        if (player)
        {
            const auto* p = static_cast<CBasePlayer*>(target);
            if (p->has_disconnected || p->m_iNumSpawns != spawns) return nullptr;
        }
        if (monster)
        {
            const auto* m = static_cast<CCSOLScenarioMonster*>(target);
            if (m->Pool() != &state->session->Monsters() ||
                !state->session->Monsters().Borrowed(*m) ||
                state->session->Monsters().Lease(*m) != lease) return nullptr;
        }
        return target;
    }
};

bool Blast(const std::shared_ptr<CSOLTeddyTentacleState>& state,
    const CSOLScenarioSdkScope& sdk, csol::scenario::ConfigError& error)
{
    if (gpGlobals->maxClients < 0 || gpGlobals->maxClients > 32 || !g_engfuncs.pfnPEntityOfEntIndex)
    { error.message = "Teddy tentacle client lookup is unavailable"; return false; }
    for (int slot = 1; slot <= gpGlobals->maxClients; ++slot)
    {
        if (slot > 32) { error.message = "Teddy tentacle client slots changed"; return false; }
        auto* edict = INDEXENT(slot);
        if (!state->Current(sdk)) return false;
        if (!edict || edict->free) continue;
        auto* player = dynamic_cast<CBasePlayer*>(CBaseEntity::Instance(edict));
        if (!player) continue;
        Target target(state, sdk, player);
        if (!target.Current() || static_cast<std::uint32_t>(player->pev->flags) == 0x80000000u) continue;
        const bool alive = player->IsAlive() != FALSE;
        if (!state->Current(sdk)) return false;
        auto* currentTarget = target.Current();
        if (!alive || !currentTarget) continue;
        const auto configuration = state->Configuration(sdk);
        const auto hit = candy::CandyBlast(configuration, Coordinates(currentTarget->pev->origin));
        if (!hit) continue;
        bool applied{};
        const bool impulse = CSOL_ApplyScenarioPlayerImpulse(state->session,
            target.entity, Vector(hit->impulse.data()), applied, error);
        if (!state->Current(sdk)) return false;
        currentTarget = target.Current();
        if (!currentTarget) continue;
        if (!impulse) return false;
        currentTarget->pev->velocity.z = candy::ClampCandyVertical(configuration, currentTarget->pev->velocity.z);
        auto* tentacle = state->Current(sdk);
        auto* creator = state->Creator();
        currentTarget->TakeDamage(tentacle->pev, creator->pev, hit->damage, DMG_CLUB);
        if (!state->Current(sdk)) return false;
        currentTarget = target.Current();
        if (!currentTarget) continue;
        if (!ContinueVisual(state, sdk,
            state->session->Messages().SendOberonImpact(currentTarget->edict(), false),
            CSOLScenarioVisual::BossImpact)) return false;
        currentTarget = target.Current();
        if (!currentTarget) continue;
        const auto effects = state->effects.lock();
        const bool redBlood = effects->RedBloodEnabled();
        if (!state->Current(sdk)) return false;
        currentTarget = target.Current();
        if (!currentTarget || !redBlood) continue;
        // 11530060 is the shared quantized yaw lookup, not AngleVectors.
        const float yaw = currentTarget->pev->angles.y;
        if (!std::isfinite(yaw))
        { error.message = "Teddy tentacle blood target angles are not finite"; return false; }
        const auto forward = csol::scenario::oberon::Forward(yaw);
        const Vector position(currentTarget->pev->origin.x + forward[0] * 20.0f,
            currentTarget->pev->origin.y + forward[1] * 20.0f, currentTarget->pev->origin.z + 20.0f);
        if (!ContinueVisual(state, sdk, state->session->Messages().SendMonsterHit(position, false, 8),
            CSOLScenarioVisual::BossBlood)) return false;
        currentTarget = target.Current();
        if (!currentTarget) continue;
        if (!ContinueVisual(state, sdk, effects->BloodScreen(currentTarget->edict()),
            CSOLScenarioVisual::BossBloodScreen)) return false;
    }
    return state->Current(sdk) != nullptr;
}

bool Shake(const std::shared_ptr<CSOLTeddyTentacleState>& state,
    const CSOLScenarioSdkScope& sdk, csol::scenario::ConfigError& error)
{
    // Original11532450: on ground, strict radius300, constant amplitude.
    for (int slot = 1; slot <= gpGlobals->maxClients; ++slot)
    {
        if (slot > 32) { error.message = "Teddy tentacle shake client count changed"; return false; }
        auto* edict = INDEXENT(slot);
        auto* current = state->Current(sdk);
        if (!current) return false;
        if (!edict || edict->free) continue;
        auto* player = dynamic_cast<CBasePlayer*>(CBaseEntity::Instance(edict));
        if (!player) continue;
        Target target(state, sdk, player);
        if (!target.Current() || !(player->pev->flags & FL_ONGROUND)) continue;
        const Vector delta = current->pev->origin - player->pev->origin;
        const float square = (delta.y * delta.y + delta.x * delta.x) + delta.z * delta.z;
        if (!(static_cast<float>(std::sqrt(static_cast<double>(square))) < 300.0f)) continue;
        if (!ContinueVisual(state, sdk, state->effects.lock()->Shake(player->edict()),
            CSOLScenarioVisual::TentacleShake)) return false;
    }
    return state->Current(sdk) != nullptr;
}

bool ActivateCandy(const std::shared_ptr<CSOLTeddyTentacleState>& state,
    const CSOLScenarioSdkScope& sdk, csol::scenario::ConfigError& error)
{
    // 113E9791: +0xC71 selects the model (type 3 bear_candy, default tentacle).
    const std::size_t model = state->type == CSOLTentacleGeneric ? 4 : 1;
    auto* current = state->Current(sdk);
    SET_MODEL(current->edict(), CSOLTeddyTentacleModels[model]);
    current = state->Current(sdk);
    if (!current) return false;
    if (current->pev->modelindex != state->resources.models[model])
    { error.message = "Teddy tentacle model identity changed"; return false; }
    current->pev->sequence = 0;
    struct Reset { CSOLTeddyTentacleState& state; const CSOLScenarioSdkScope& sdk; } reset{*state, sdk};
    const bool sequence = CSOL_ResetScenarioSequenceInfo(*current, [](const void* context) -> CBaseAnimating*
    { const auto& value = *static_cast<const Reset*>(context); return value.state.Current(value.sdk); }, &reset);
    if (!state->Current(sdk)) return false;
    if (!sequence) { error.message = "Teddy candy sequence reset failed"; return false; }
    if (!Blast(state, sdk, error)) return false;
    current = state->Current(sdk);
    // 113E9E75..9EA4: channel 2, pierce sound unless type 3.
    EMIT_SOUND_DYN(current->edict(), CHAN_VOICE,
        state->type == CSOLTentacleCandy ? CSOLTeddyTentacleSound : CSOLTentaclePierceSound, 0.5f, 0.8f, 0, 100);
    current = state->Current(sdk);
    if (!current) return false;
    const Vector position = current->pev->origin;
    csol::cso_tent::Model tent;
    tent.origin = {position.x, position.y, position.z + 2.0f};
    tent.angles[1] = RANDOM_FLOAT(0.0f, 180.0f);
    if (!state->Current(sdk)) return false;
    tent.model = static_cast<std::uint16_t>(state->resources.models[2]);
    tent.life = 10; tent.framerate = 25; tent.fade = 1;
    tent.renderamt = 200; tent.rendermode = 4; tent.follow = -1;
    const char* messageFailure{};
    const bool modelSent = state->session->Messages().SendCsoTent(tent, position, &messageFailure);
    if (!ContinueVisual(state, sdk, modelSent, CSOLScenarioVisual::TentacleModel, messageFailure)) return false;
    const int count = RANDOM_LONG(3, 4);
    current = state->Current(sdk);
    if (!current) return false;
    if (!ContinueVisual(state, sdk,
        state->effects.lock()->Debris(current->pev->origin, state->resources.models[3], count),
        CSOLScenarioVisual::TentacleDebris)) return false;
    if (!Shake(state, sdk, error)) return false;
    state->Current(sdk)->SetTouch(&CCSOLTeddyTentacle::CandyTouch);
    return true;
}
}

bool CCSOLTeddyTentacle::Create(const std::shared_ptr<CCSOLScenarioRuntime>& runtime,
    CSOLMonsterSpawnCall& creator, const candy::CandyConfiguration& configuration,
    std::optional<float> delay, const CSOLTeddyTentacleResources& resources,
    const std::shared_ptr<CSOLTeddyTentacleEffects>& effects, csol::scenario::ConfigError& error, int type)
{
    if (type != CSOLTentacleGeneric && type != CSOLTentacleCandy)
    { error.message = "tentacle variants other than 0/3 are not reconstructed"; return false; }
    const auto session = runtime ? runtime->session : nullptr;
    if (!session || !creator.BelongsTo(session->Map())) return false;
    CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(session.get()));
    const auto access = session->Map().EntityAccess();
    if (!effects)
    { error.message = "Teddy tentacle effect writers are unavailable"; return false; }
    const auto valid = [&]
    {
        return sdk.Current() && access && access->Allowed() && !runtime->Closing() &&
            runtime->session == session && runtime->players && runtime->players->Active() &&
            effects && effects->Access() == access.get() && effects->Current() && creator.Current();
    };
    if (!valid()) return false;
    if (!resources.Ready() || !gpGlobals || !Finite(Vector(configuration.origin.data())) ||
        !std::isfinite(configuration.damage) || !std::isfinite(configuration.side) ||
        !std::isfinite(configuration.up) || configuration.radius != 126.0f ||
        (delay && (!std::isfinite(*delay) || !std::isfinite(gpGlobals->time + *delay) ||
        !std::isfinite((gpGlobals->time + 1.5f) + *delay))) ||
        !g_engfuncs.pfnRandomFloat || !g_engfuncs.pfnRandomLong || !g_engfuncs.pfnEmitSound)
    { error.message = "Teddy tentacle requires finite type3 parameters and complete resources"; return false; }
    const EHANDLE owner(creator.Current());
    const auto lease = session->Monsters().Lease(*creator.Current());
    const Vector origin = creator.Current()->pev->origin;
    const int team = creator.Current()->pev->team;
    if (!Finite(origin)) { error.message = "Teddy tentacle creator origin is not finite"; return false; }
    const auto name = ALLOC_STRING("tentacle");
    if (!valid()) return false;
    auto* edict = CREATE_NAMED_ENTITY(name);
    if (!sdk.Current() || !access->Allowed()) return false;
    const EHANDLE allocated(edict);
    const auto discard = [&]
    {
        if (!sdk.Current() || !access->Allowed()) return;
        auto* pending = dynamic_cast<CCSOLTeddyTentacle*>(allocated.Get<CBaseEntity>());
        if (pending && !pending->m_state && !(pending->pev->flags & FL_KILLME)) UTIL_Remove(pending);
    };
    if (!valid()) { discard(); return false; }
    const bool absent = FNullEnt(edict);
    if (!valid()) { discard(); return false; }
    if (absent) { error.message = "Teddy tentacle entity allocation exhausted"; return false; }
    auto* entity = dynamic_cast<CCSOLTeddyTentacle*>(allocated.Get<CBaseEntity>());
    if (!entity || entity->m_state || (entity->pev->flags & FL_KILLME))
    { error.message = "Teddy tentacle allocation has invalid private data"; return false; }
    const auto state = std::make_shared<CSOLTeddyTentacleState>();
    state->runtime = runtime; state->session = session; state->players = runtime->players;
    state->access = access; state->effects = effects; state->entity = entity; state->identity = entity;
    state->creator = owner; state->creatorLease = lease; state->round = session->Map().RoundGeneration();
    state->configuration = configuration; state->resources = resources; state->type = type;
    entity->m_state = state;
    entity->pev->owner = owner.Get(); entity->pev->origin = origin; entity->pev->angles = g_vecZero;
    const int spawned = DispatchSpawn(edict);
    if (!valid() || !state->Current(sdk)) { state->Remove(sdk); return false; }
    if (spawned < 0 || !state->spawned)
    { state->Remove(sdk); error.message = "Teddy tentacle Spawn failed"; return false; }
    SET_MODEL(state->Current(sdk)->edict(), CSOLTeddyTentacleModels[0]);
    entity = state->Current(sdk);
    if (!valid() || !entity) { state->Remove(sdk); return false; }
    if (entity->pev->modelindex != resources.models[0])
    { state->Remove(sdk); error.message = "Teddy tentacle sign model identity changed"; return false; }
    entity->pev->effects &= ~EF_NODRAW;
    entity->pev->origin = Vector(configuration.origin.data());
    entity->pev->sequence = 0;
    struct Reset { CSOLTeddyTentacleState& state; const CSOLScenarioSdkScope& sdk; } reset{*state, sdk};
    const bool sequence = CSOL_ResetScenarioSequenceInfo(*entity, [](const void* context) -> CBaseAnimating*
    { const auto& value = *static_cast<const Reset*>(context); return value.state.Current(value.sdk); }, &reset);
    entity = state->Current(sdk);
    if (!valid() || !entity) { state->Remove(sdk); return false; }
    if (!sequence) { state->Remove(sdk); error.message = "Teddy sign sequence reset failed"; return false; }
    entity->pev->team = team;
    state->ready = true;
    if (!delay) return true; // configured, not armed (113E7630 without 113E96F0)
    return entity->Arm(*delay);
}

bool CCSOLTeddyTentacle::Arm(float delay)
{
    const auto state = m_state;
    if (!state || state->retired || state->busy || !state->ready || !gpGlobals) return false;
    CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(state->session.get()));
    auto* entity = state->Current(sdk);
    if (!entity || !std::isfinite(delay) || !std::isfinite((gpGlobals->time + 1.5f) + delay)) return false;
    // 113E96F0: expiry (1.5 + now) + delay for types 0/3, activation now + delay.
    state->clock.Arm(gpGlobals->time, delay);
    entity->SetThink(&CCSOLTeddyTentacle::CandyThink);
    entity->pev->nextthink = state->clock.ActivateAt();
    return true;
}

void CCSOLTeddyTentacle::Spawn()
{
    const auto state = m_state;
    if (!state) return;
    CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(state->session.get()));
    auto* current = state->Current(sdk);
    if (!current || !state->resources.Ready()) return;
    current->pev->movetype = MOVETYPE_FLY;
    current->pev->solid = SOLID_BBOX;
    current->pev->effects |= EF_NODRAW;
    current->pev->takedamage = DAMAGE_NO;
    current->SetThink(nullptr);
    state->spawned = true;
}

void CCSOLTeddyTentacle::CandyThink()
{
    const auto state = m_state;
    if (!state || state->retired || state->busy) return;
    CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(state->session.get()));
    if (!state->Current(sdk)) { state->Remove(sdk); return; }
    if (!state->ready || !gpGlobals) return;
    Operation operation(state);
    csol::scenario::ConfigError error;
    const auto tick = state->clock.Tick(gpGlobals->time);
    const bool activated = !tick.activate || ActivateCandy(state, sdk, error);
    auto* current = state->Current(sdk);
    if (!current || !activated)
    {
        const bool failure = current && !error.message.empty();
        state->Remove(sdk);
        if (failure && sdk.Current() && state->Authority()) CSOL_RejectGameRules(error.message.c_str());
        return;
    }
    // Activation/effect callbacks can advance the clock. The original tests
    // expiry only after the whole activation, even for an overdue first tick.
    if (gpGlobals->time > state->clock.ExpireAt()) { state->Remove(sdk); return; }
    current->pev->nextthink = gpGlobals->time + 0.1f;
}

void CCSOLTeddyTentacle::CandyTouch(CBaseEntity* other)
{
    const auto state = m_state;
    if (!state || state->retired || state->busy) return;
    CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(state->session.get()));
    auto* current = state->Current(sdk);
    if (!current) { state->Remove(sdk); return; }
    if (!state->ready || !other || other == state->Creator()) return;
    Operation operation(state);
    Target target(state, sdk, other);
    auto* receiver = target.Current();
    if (!receiver || (receiver->pev->flags & FL_DORMANT) || receiver->pev->takedamage == DAMAGE_NO) return;
    const auto* player = dynamic_cast<CBasePlayer*>(receiver);
    const int team = player ? static_cast<int>(player->m_iTeam) : receiver->pev->team;
    if (team == current->pev->team && friendlyfire.value == 0) return;
    const bool alive = receiver->IsAlive() != FALSE;
    if (!state->Current(sdk)) { state->Remove(sdk); return; }
    receiver = target.Current();
    if (!receiver || !alive) return;
    receiver->TakeDamage(state->Current(sdk)->pev, state->Creator()->pev,
        candy::CandyTouchDamage(state->configuration), DMG_CLUB);
    if (!state->Current(sdk)) { state->Remove(sdk); return; }
    receiver = target.Current();
    if (!receiver) return;
    const int classification = receiver->Classify();
    if (!state->Current(sdk)) { state->Remove(sdk); return; }
    receiver = target.Current();
    if (!receiver || classification != 17) return;
    const auto velocity = candy::CandyTouchVelocity(state->Configuration(sdk),
        Coordinates(receiver->pev->origin), Coordinates(receiver->pev->velocity));
    if (Finite(Vector(velocity.data()))) receiver->pev->velocity = Vector(velocity.data());
}

void CCSOLTeddyTentacle::OnDestroy()
{
    if (m_state) m_state->retired = true;
    m_state.reset();
    CBaseAnimating::OnDestroy();
}
