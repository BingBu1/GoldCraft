// SPDX-License-Identifier: GPL-3.0-or-later
// CSO TeddyBear Boss (ZT32100 / SK1003). Evidence and gaps:
// docs/2026-11-05_实现-泰迪熊BOSS-report.md (MP SHA256 39f962f3...).
#include "precompiled.h"
#include "scenario_teddy_bear.h"
#include "scenario_teddy_resources.h"
#include "scenario_teddy_meteor_effects.h"
#include "../../../scenario/bosses/teddy_model_effect.hpp"
#include "scenario_oberon_attacks.h"
#include "scenario_boss_hit_effect.h"
#include "scenario_oberon_blackhole.h"
#include "../monsters/scenario_monster_services.h"
#include "../monsters/scenario_monster_damage.h"
#include "../monsters/scenario_monster_effects.h"
#include "../monsters/scenario_monster_gait.h"
#include "../core/scenario_navigation.h"
#include "../core/scenario_gameplay.h"
#include "../core/scenario_runtime.h"
#include "../core/scenario_session.h"
#include "../core/game_rules_gate.h"
#include "hostage/hostage.h"
#include "../../../scenario/monsters/monster_appearances.hpp"
#include "../../../character_skill_protocol.hpp"
#include "../../../cso_tent.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

#pragma clang fp contract(off)
namespace teddy = csol::scenario::teddy;
namespace
{
constexpr float FrameInterval = 1.0f / 30.0f;
void Start(csol::scenario::BossSkillTimer& clock, float duration)
{ clock.duration = duration; clock.deadline = gpGlobals->time + duration; clock.startedAt = gpGlobals->time; }
float Square3(const Vector& v) { return (v.y * v.y + v.x * v.x) + v.z * v.z; }
bool Finite(const Vector& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
std::array<float, 3> Array(const Vector& v) { return {v.x, v.y, v.z}; }
Vector Feet(const CCSOLScenarioMonster& monster)
{
    Vector feet = monster.pev->origin;
    if (const auto* appearance = csol::scenario::FindMonsterAppearance(monster.Type()->appearance))
        feet.z += appearance->feetZ;
    return feet;
}
// 1152C520 rejects a null/edict-less entity and the exact dormant flag bit.
bool ValidPlayerEntity(CBaseEntity* entity)
{
    return entity && entity->pev && entity->edict() && !entity->edict()->free &&
        !(static_cast<std::uint32_t>(entity->pev->flags) & 0x80000000u);
}
}

CCSOLTeddyBearServices::CCSOLTeddyBearServices(std::shared_ptr<CCSOLScenarioRuntime> runtime,
    std::shared_ptr<CCSOLScenarioMonsterServices> ordinary)
    : m_runtime(runtime), m_ordinary(ordinary), m_session(runtime->session) {}

std::shared_ptr<CCSOLScenarioRuntime> CCSOLTeddyBearServices::Runtime() const
{
    const auto runtime = m_runtime.lock();
    const auto ordinary = m_ordinary.lock();
    const auto session = m_session.lock();
    return runtime && session && !runtime->Closing() && runtime->session == session && ordinary &&
        runtime->monsterServices == ordinary && ordinary->OwnerCurrent() ? runtime : nullptr;
}
std::shared_ptr<CCSOLScenarioMonsterServices> CCSOLTeddyBearServices::Ordinary() const
{ return Runtime() ? m_ordinary.lock() : nullptr; }
bool CCSOLTeddyBearServices::OwnerCurrent() const { return Runtime() != nullptr; }

CCSOLTeddyBearBehavior::CCSOLTeddyBearBehavior(std::shared_ptr<CCSOLTeddyBearServices> services,
    std::shared_ptr<CCSOLOrdinaryMonsterDamage> damage, std::shared_ptr<csol::scenario::BossSkills> skills,
    std::shared_ptr<CCSOLSessionTentacleEffects> tentacleEffects, const CSOLTeddyTentacleResources& tentacles)
    : CCSOLFsmBossBehavior(std::move(services), std::move(damage), std::move(skills)),
      m_tentacleEffects(std::move(tentacleEffects)), m_tentacles(tentacles) {}

CCSOLFsmBossBehavior::CCSOLFsmBossBehavior(std::shared_ptr<CCSOLTeddyBearServices> services,
    std::shared_ptr<CCSOLOrdinaryMonsterDamage> damage, std::shared_ptr<csol::scenario::BossSkills> skills)
    : m_services(std::move(services)), m_damage(std::move(damage)), m_skills(std::move(skills))
{
    // MP10995960 ->10935210 ->113E4940: shared cache resets on construction.
    const auto runtime = m_services ? m_services->Runtime() : nullptr;
    if (!runtime || !runtime->session ||
        !runtime->session->BossRooms().ControllerConstructed(runtime->session->Map().EntityAccess()))
        throw std::runtime_error("TeddyBear room cache requires its live session");
}

CCSOLScenarioMonster* CCSOLFsmBossBehavior::Current(CSOLMonsterSpawnCall& call, const StatePtr& state) const
{
    if (!m_services || !m_services->OwnerCurrent() || !state || m_state != state || !state->spawn ||
        state->lease != state->spawn->lease || !m_skills) return nullptr;
    if (state->row && *state->row >= m_skills->Table().rows.size()) return nullptr;
    auto* monster = call.Current();
    return monster && monster->pev->deadflag != DEAD_DEAD && monster->Behavior() == this &&
        monster->Pool()->Borrowed(*monster) && monster->Pool()->Lease(*monster) == state->lease ? monster : nullptr;
}
bool CCSOLFsmBossBehavior::Step(CSOLMonsterSpawnCall& call, const StatePtr& state, bool result, const char* failure)
{
    if (!Current(call, state)) return false;
    if (!result && state->error.message.empty()) state->error.message = failure;
    return result && state->error.message.empty();
}
bool CCSOLFsmBossBehavior::Visual(CSOLMonsterSpawnCall& call, const StatePtr& state,
    bool sent, CSOLScenarioVisual visual, const char* detail)
{
    if (!Current(call, state) || !state->error.message.empty()) return false;
    if (sent) return true;
    const auto runtime = m_services->Runtime();
    if (!runtime || !runtime->session) return false;
    runtime->session->Messages().WarnVisualFailure(visual, detail);
    return Current(call, state) != nullptr && state->error.message.empty();
}
bool CCSOLFsmBossBehavior::Unsupported(CSOLMonsterSpawnCall& call, const StatePtr& state, const char* what)
{
    // Host safety: an omitted attack must not be reported as successful.
    // Keep the candidate and its evidence, but fail its enclosing operation.
    if (!Current(call, state)) return false;
    if (state->error.message.empty()) state->error.message = what;
    if (g_engfuncs.pfnAlertMessage) ALERT(at_console, "CSOL: %s\n", what);
    return false;
}
const csol::scenario::BossSkillRow* CCSOLFsmBossBehavior::Row(const StatePtr& state) const
{
    return state && state->row && *state->row < m_skills->Table().rows.size() ?
        &m_skills->Table().rows[*state->row] : nullptr;
}

bool CCSOLFsmBossBehavior::ResetFsm(CSOLMonsterSpawnCall& input,
    CSOLMonsterSpawnState& spawn, csol::scenario::ConfigError& error)
{
    const auto ordinary = m_services ? m_services->Ordinary() : nullptr;
    auto* monster = input.Current();
    if (!ordinary || !monster || monster->Behavior() != this || !input.BelongsTo(ordinary->Map())) return false;
    CSOLMonsterSpawnCall call(ordinary->Map(), ordinary->Pool(), ordinary->Deaths(), *monster, this, m_services);
    if (!call.Current() || !gpGlobals || !m_skills) return false;
    auto navigation = ordinary->PinNavigation();
    if (!navigation || !navigation->World().Ready())
    { error.message = "TeddyBear requires the actual loaded navigation world"; return false; }
    auto state = std::make_shared<State>();
    state->spawn = spawn.weak_from_this().lock();
    if (!state->spawn || state->spawn.get() != &spawn || !spawn.lease ||
        spawn.lease != monster->Pool()->Lease(*monster))
    { error.message = "TeddyBear requires factory-owned spawn state"; return false; }
    state->lease = spawn.lease;
    state->navigation = std::move(navigation);
    state->position.worldGeneration = state->navigation->World().Generation();
    // FSM ctor 10935210: top machine pending SelectSkill, move pending Idle.
    state->top.pending = TopSelect;
    state->move.pending = MoveIdle;
    state->previousOrigin = monster->pev->origin;
    m_state = state;
    // +134 = 10998560: common 113E87B0 reset (ResetMotion; +1D84 = -1, so the
    // common F4 is enabled; +1E14 = -1; +1DD0 = 0), then SetBodygroup(1, 0).
    monster->HostState().enhancedUntil = -1.0f;
    monster->Animation().LockUntil(0);
    if (!ResetMotion(call, state))
    { if (Current(call, state)) error.message = "TeddyBear reset motion failed"; return false; }
    return Current(call, state) != nullptr;
}

bool CCSOLTeddyBearBehavior::ResetForSpawn(CSOLMonsterSpawnCall& input,
    CSOLMonsterSpawnState& spawn, csol::scenario::ConfigError& error)
{
    auto* monster = input.Current();
    if (!monster) return false;
    if (monster->TypeId() != teddy::TypeId || !monster->Type() || monster->Type()->skill != teddy::SkillKey)
    { error.message = "TeddyBear requires its type32100/skill1003 spawn"; return false; }
    if (!ResetFsm(input, spawn, error)) return false;
    const auto state = m_state;
    monster = Current(input, state);
    if (!monster) return false;
    monster->SetBodygroup(1, 0);
    return Current(input, state) != nullptr;
}

bool CCSOLFsmBossBehavior::MoveTo(CSOLMonsterSpawnCall& call, const StatePtr& state, const Vector& goal)
{
    // CHostageImprov vt18 = 11359FB0 (same shape as the Oberon MoveTo).
    auto* monster = Current(call, state);
    if (!monster || !Finite(goal) || state->position.startingJump) return false;
    auto& position = state->position;
    const Vector change = goal - position.destination;
    if (change.z < 36 && Square3(change) < 90000 &&
        Square3(monster->pev->origin - position.destination) > 202500) return true;
    position.destination = goal;
    position.follower.Reset();
    ++position.updateSerial;
    if (!state->knownGoodValid)
    {
        state->knownGoodValid = true;
        if (!(gpGlobals->time <= position.jumpUntil) && !position.motion.crouching)
        {
            if (gpGlobals->time > state->knownGoodClock.deadline)
            {
                Start(state->knownGoodClock, 1);
                state->previousKnownGood = state->knownGood;
                state->previousKnownGoodValid = true;
            }
            state->knownGood = Feet(*monster);
        }
    }
    return true;
}

bool CCSOLFsmBossBehavior::ResetMotion(CSOLMonsterSpawnCall& call, const StatePtr& state)
{
    // 11399B00: vt78 (1135C230: MoveTo(feet), zero velocity, moveType=min(0,max)),
    // then destination.x = -99999 and +2AC..+2BC zero.
    auto* monster = Current(call, state);
    if (!monster || state->position.startingJump) return false;
    if (!MoveTo(call, state, Feet(*monster))) return false;
    monster = Current(call, state);
    if (!monster) return false;
    monster->pev->velocity = g_vecZero;
    state->position.motion.moveType = std::min(0, state->position.motion.maxMoveType);
    state->position.destination.x = -99999.0f;
    state->position.motion.velocity = Vector2D(0, 0);
    state->deltaX = state->deltaY = 0;
    return true;
}

bool CCSOLFsmBossBehavior::SetSequence(CSOLMonsterSpawnCall& call, const StatePtr& state, int sequence, bool force)
{
    auto* monster = Current(call, state);
    if (!monster) return false;
    struct Context { CCSOLFsmBossBehavior* owner; CSOLMonsterSpawnCall* call; StatePtr state; } context{this, &call, state};
    const bool animated = monster->Animation().SetSequenceGuarded(*monster, sequence, force, [](void* value)
    {
        const auto& c = *static_cast<Context*>(value);
        return CSOL_ResetMonsterSequenceInfo(*c.call, [](const void* value)
        {
            const auto& c = *static_cast<const Context*>(value);
            return c.owner->Current(*c.call, c.state) != nullptr;
        }, &c);
    }, &context);
    return Step(call, state, animated, "TeddyBear sequence could not be set");
}

bool CCSOLFsmBossBehavior::SetRowSequence(CSOLMonsterSpawnCall& call, const StatePtr& state)
{
    // vt14C lazy row+60 cache by row+48 name, then 11383350(host, seq, 1).
    const auto* row = Row(state);
    auto* monster = Current(call, state);
    if (!row || !monster) return false;
    if (m_skills->State(*state->row)->sequence == -1)
    {
        if (!g_engfuncs.pfnGetModelPtr) return Step(call, state, false, "TeddyBear sequence model query is unavailable");
        void* model = GET_MODEL_PTR(monster->edict());
        if (!Current(call, state)) return false;
        m_skills->CacheSequence(*state->row, ::LookupSequence(model, row->sequence.c_str()));
    }
    return SetSequence(call, state, m_skills->State(*state->row)->sequence, true);
}

bool CCSOLFsmBossBehavior::UpdateLocomotion(CSOLMonsterSpawnCall& call, const StatePtr& state)
{
    // FSM +18C = 10939DA0 on the D0 deltas; framerate written after the set.
    const auto choice = teddy::SelectLocomotion(state->deltaX, state->deltaY);
    const auto& sequences = state->spawn->sequences;
    using csol::scenario::MonsterSequence;
    const int sequence = choice.kind == teddy::Locomotion::Run ? sequences[MonsterSequence::Run] :
        choice.kind == teddy::Locomotion::Walk ? sequences[MonsterSequence::Walk] : sequences[MonsterSequence::Idle];
    if (!SetSequence(call, state, sequence, false)) return false;
    auto* monster = Current(call, state);
    if (!monster) return false;
    if (choice.framerate) monster->pev->framerate = *choice.framerate;
    return true;
}

bool CCSOLFsmBossBehavior::ChaseStep(CSOLMonsterSpawnCall& call, const StatePtr& state,
    CCSOLOrdinaryMonsterServices& ordinary)
{
    // FSM +1D4 = 109361F0 with dt 0x3D08850A.
    const float dt = std::bit_cast<float>(std::uint32_t{0x3d08850a});
    auto* target = state->target.Get<CBaseEntity>();
    if (!ValidPlayerEntity(target)) return true;
    const bool alive = target->IsAlive() != FALSE;
    auto* monster = Current(call, state);
    if (!monster) return false;
    target = state->target.Get<CBaseEntity>();
    if (!alive || !target) return true;
    const bool player = target->IsPlayer() != FALSE;
    monster = Current(call, state);
    target = state->target.Get<CBaseEntity>();
    if (!monster || !target) return monster != nullptr;
    Vector goal = target->pev->origin;
    if (player && monster->pev->maxspeed >= 300 && monster->HostState().activeSkill != 1)
    {
        const float scale = (monster->pev->maxspeed - 300) * std::bit_cast<float>(std::uint32_t{0x3c360b61});
        goal = target->pev->origin + target->pev->velocity * (scale * 0.2f + 0.3f);
    }
    // 11399AD0: clear the face request, vt18 MoveTo, moveType = max.
    state->position.faceRequested = false;
    if (!MoveTo(call, state, goal)) return Current(call, state) == nullptr ? false : Step(call, state, false, "TeddyBear MoveTo failed");
    state->position.motion.moveType = state->position.motion.maxMoveType;
    monster = Current(call, state);
    if (!monster) return false;
    const auto& world = state->navigation->World();
    if (world.Generation() != state->position.worldGeneration) return Step(call, state, false, "TeddyBear navigation changed");
    if (auto* area = world.AreaAt(monster->pev->origin, 120.0f)) state->position.lastArea = area;
    // vt34/vtFC/vt28 face update: the flag was just cleared by MoveTo.
    monster->pev->angles.x = 0;
    monster->pev->angles.z = 0;
    const auto* appearance = csol::scenario::FindMonsterAppearance(monster->Type()->appearance);
    if (!appearance) return Step(call, state, false, "TeddyBear appearance is unknown");
    auto& position = state->position;
    const auto tick = position.routeTick++;
    const Vector base = monster->pev->basevelocity;
    if ((tick & 1) && !position.follower.HasRoute() && position.destination.x != -99999.0f &&
        base.y * base.y + base.x * base.x < 100.0f)
    {
        const Vector feet = monster->pev->origin + Vector(0, 0, appearance->feetZ);
        position.follower.Build(call, world, feet, position.destination, false, state->navigation->ClimberLadders());
        if (!Current(call, state)) return false;
    }
    if (position.destination.x != -99999.0f)
    {
        // 113505E0(follower, dt, 1): obstacle avoidance always enabled here.
        const auto follow = position.follower.Advance(call, world, *appearance, position.lastArea,
            position.motion, dt, monster->Type()->skill, true);
        if (!Current(call, state) || follow == CSOLMonsterFollowResult::Cancelled) return false;
        if (follow == CSOLMonsterFollowResult::Failed) return Step(call, state, false, "TeddyBear route advance failed");
    }
    if (position.motion.moveType == 0) position.follower.ResetStuck();
    monster = Current(call, state);
    if (!monster) return false;
    const auto planar = teddy::ChaseVelocity({position.motion.velocity.x, position.motion.velocity.y}, monster->pev->maxspeed);
    if (!std::isfinite(planar[0]) || !std::isfinite(planar[1])) return Step(call, state, false, "TeddyBear chase velocity is not finite");
    position.motion.velocity = Vector2D(planar[0], planar[1]);
    monster->pev->velocity.x = planar[0];
    monster->pev->velocity.y = planar[1];
    position.moveFlags = 0; // +2A8
    return true;
}

bool CCSOLFsmBossBehavior::FallbackTarget(CSOLMonsterSpawnCall& call, const StatePtr& state)
{
    // 10939EA0 prefix: only when the current target is invalid or dead; every
    // valid live client in ascending slot overwrites it (last one wins).
    auto* target = state->target.Get<CBaseEntity>();
    bool keep = ValidPlayerEntity(target);
    if (keep)
    {
        keep = target->IsAlive() != FALSE;
        if (!Current(call, state)) return false;
    }
    if (keep) return true;
    for (int slot = 1; slot <= gpGlobals->maxClients && slot <= 32; ++slot)
    {
        auto* edict = INDEXENT(slot);
        if (!edict || edict->free) continue;
        auto* player = CBaseEntity::Instance(edict);
        if (!ValidPlayerEntity(player)) continue;
        EHANDLE handle(player);
        const bool alive = player->IsAlive() != FALSE;
        if (!Current(call, state)) return false;
        if (alive && handle.Get<CBaseEntity>()) state->target = handle;
    }
    return true;
}

bool CCSOLFsmBossBehavior::SelectSkill(CSOLMonsterSpawnCall& call, const StatePtr& state, bool& selected)
{
    selected = false;
    auto* monster = Current(call, state);
    if (!monster) return false;
    std::array<teddy::PlayerCandidate, 32> players{};
    std::array<EHANDLE, 32> handles;
    std::size_t count{};
    for (int slot = 1; slot <= gpGlobals->maxClients && slot <= 32; ++slot)
    {
        auto* edict = INDEXENT(slot);
        if (!edict || edict->free) continue;
        auto* player = dynamic_cast<CBasePlayer*>(CBaseEntity::Instance(edict));
        if (!player) continue;
        EHANDLE handle(player);
        const bool alive = player->IsAlive() != FALSE;
        monster = Current(call, state);
        if (!monster) return false;
        if (!handle.Get<CBaseEntity>()) continue;
        handles[count] = handle;
        players[count++] = {slot, static_cast<int>(player->m_iTeam), static_cast<std::uint32_t>(player->pev->flags),
            true, alive, Array(player->pev->origin)};
    }
    monster = Current(call, state);
    if (!monster) return false;
    const teddy::Subject subject{monster->pev->team, monster->pev->health, monster->pev->max_health,
        Array(monster->pev->origin)};
    csol::scenario::BossSkillCandidates candidates;
    if (!teddy::Candidates(*m_skills, state->spawn->skill, subject,
        std::span<const teddy::PlayerCandidate>(players.data(), count), gpGlobals->time, candidates, state->error,
        [](const void* self, const csol::scenario::BossSkillRow& row)
        { return static_cast<const CCSOLFsmBossBehavior*>(self)->AllowSkill(row); }, this))
        return false;
    const auto random = candidates.NeedsRandom() ? std::optional<std::int32_t>(std::rand()) : std::nullopt;
    std::optional<csol::scenario::BossSkillCandidate> chosen;
    if (!m_skills->Choose(candidates, random, chosen, state->error)) return false;
    if (!chosen) return true;
    std::size_t index{};
    while (index < count && players[index].slot != chosen->playerSlot) ++index;
    if (index == count || !handles[index].Get<CBaseEntity>()) return Current(call, state) != nullptr;
    // 10937FD0 commit: target, host+12B4 type, row cooldown, host+1328 row.
    state->target = handles[index];
    const auto& row = m_skills->Table().rows[chosen->row];
    monster->HostState().activeSkill = row.type;
    csol::scenario::BossSkillClocks unused; // +1D8C/+1DE0/+1DD4/+1DEC/+1E04 have no FSM consumer
    if (!m_skills->CommitSelection(chosen->row, gpGlobals->time, unused)) return false;
    state->row = chosen->row;
    monster->HostState().hasSkillRow = true;
    if (row.startMessage != -1)
    {
        const auto ordinary = m_services->Ordinary();
        if (!ordinary) return false;
        const bool sent = ordinary->Messages().SendBossSkillStart(row.startMessage);
        if (!Current(call, state)) return false;
        if (!sent && !Visual(call, state, sent, CSOLScenarioVisual::BossSkillStart,
            "TeddyBear skill-start message failed")) return false;
    }
    selected = true;
    return Current(call, state) != nullptr;
}

bool CCSOLFsmBossBehavior::BaseEvent(CSOLMonsterSpawnCall& call, const StatePtr& state,
    const std::shared_ptr<CCSOLScenarioRuntime>& runtime, int id)
{
    // 1093CF40
    const auto* row = Row(state);
    if (!row) return Current(call, state) != nullptr;
    if (id == teddy::EventSectorDamage)
    {
        // 113E6670(1,0,0,0.0f,0,-1.0f). The first bool adds 113E7AE0 per hit.
        // CSOL_BossSector applies it after each hit (csol_red_blood gate).
        const auto copy = *row;
        return Step(call, state, CSOL_BossSector(runtime, call, copy, true, state->error), "TeddyBear sector attack failed");
    }
    if (id == teddy::EventRoundDamage) return RoundAttack(call, state, runtime);
    if (id == teddy::EventEnd) state->top.pending = TopSelect;
    return Current(call, state) != nullptr;
}

bool CCSOLFsmBossBehavior::RoundAttack(CSOLMonsterSpawnCall& call, const StatePtr& state,
    const std::shared_ptr<CCSOLScenarioRuntime>& runtime)
{
    // 1093A4A0(0) -> 1093A1A0: every hostile valid live client, TakeDamage,
    // 113E77C0 knockback, MPToCL3, ScreenShake, then 113E7AE0 (1093A41D).
    const auto rowPointer = Row(state);
    const auto ordinary = m_services->Ordinary();
    if (!rowPointer || !ordinary || !runtime) return Current(call, state) != nullptr;
    const auto row = *rowPointer;
    for (int slot = 1; slot <= gpGlobals->maxClients && slot <= 32; ++slot)
    {
        auto* monster = Current(call, state);
        if (!monster) return false;
        auto* edict = INDEXENT(slot);
        if (!edict || edict->free) continue;
        auto* player = dynamic_cast<CBasePlayer*>(CBaseEntity::Instance(edict));
        if (!ValidPlayerEntity(player) || static_cast<int>(player->m_iTeam) == monster->pev->team) continue;
        EHANDLE handle(player);
        const bool alive = player->IsAlive() != FALSE;
        monster = Current(call, state);
        if (!monster) return false;
        player = dynamic_cast<CBasePlayer*>(handle.Get<CBaseEntity>());
        if (!alive || !player) continue;
        const auto hit = teddy::RoundAttack(row, Array(monster->pev->origin), monster->pev->mins.z + monster->pev->origin.z,
            Array(player->pev->origin), player->pev->mins.z + player->pev->origin.z);
        if (!hit) continue;
        player->TakeDamage(monster->pev, monster->pev, hit->damage, DMG_BULLET);
        if (!Current(call, state)) return false;
        if (!handle.Get<CBaseEntity>()) continue;
        if (!ordinary->ApplyContactImpulse(call, handle, Vector(hit->impulse.data()), state->error))
            return Step(call, state, false, "TeddyBear round knockback failed");
        if (!Current(call, state)) return false;
        auto* recipient = handle.Get<CBaseEntity>();
        if (!recipient) continue;
        if (!Visual(call, state, ordinary->Messages().SendOberonImpact(recipient->edict(), false),
            CSOLScenarioVisual::BossImpact, "TeddyBear view-kick message failed")) return false;
        recipient = handle.Get<CBaseEntity>();
        if (!Current(call, state)) return false;
        if (recipient && !Visual(call, state, ordinary->Messages().SendMonsterSkillShake(recipient->edict()),
            CSOLScenarioVisual::TentacleShake, "TeddyBear screen-shake message failed")) return false;
        if (!Current(call, state)) return false;
        if (auto* hitPlayer = dynamic_cast<CBasePlayer*>(handle.Get<CBaseEntity>()))
        {
            csol::scenario::ConfigError visualError;
            const bool sent = CSOL_BossHitEffect(ordinary->Messages(), *hitPlayer, visualError);
            if (!Visual(call, state, sent, CSOLScenarioVisual::BossBlood,
                visualError.message.empty() ? "TeddyBear hit effect failed" : visualError.message.c_str())) return false;
        }
    }
    return Current(call, state) != nullptr;
}

bool CCSOLTeddyBearBehavior::CandyDirection(CSOLMonsterSpawnCall& call, const StatePtr& state, Vector& direction)
{
    // 1152C520(target): null, edict-less or exact dormant flag -> invalid;
    // then vt A8 IsAlive. vt128 is pev->origin (10612440).
    auto* monster = Current(call, state);
    if (!monster) return false;
    auto* target = state->target.Get<CBaseEntity>();
    bool usable = target && target->pev && target->edict() &&
        static_cast<std::uint32_t>(target->pev->flags) != 0x80000000u;
    if (usable)
    {
        const EHANDLE handle(target);
        usable = target->IsAlive() != FALSE;
        monster = Current(call, state);
        if (!monster) return false;
        target = handle.Get<CBaseEntity>();
        usable = usable && target;
    }
    if (usable)
    {
        direction = Vector(target->pev->origin.x - monster->pev->origin.x,
            target->pev->origin.y - monster->pev->origin.y, target->pev->origin.z - monster->pev->origin.z);
        return true;
    }
    const auto forward = csol::scenario::oberon::Forward(monster->pev->angles.y);
    direction = Vector(forward[0], forward[1], 0.0f);
    return true;
}

bool CCSOLTeddyBearBehavior::CandyTentacles(CSOLMonsterSpawnCall& call, const StatePtr& state,
    const std::shared_ptr<CCSOLScenarioRuntime>& runtime, int id)
{
    #pragma clang fp contract(off)
    namespace teddy = csol::scenario::teddy;
    const auto event = teddy::SelectCandyEvent(id);
    const auto* rowPointer = Row(state);
    if (!event || !rowPointer) return Current(call, state) != nullptr;
    if (!m_tentacleEffects || !m_tentacles.Ready())
        return Unsupported(call, state, "TeddyBear tentacle resources or effect writers are unavailable");
    const auto row = *rowPointer;
    // 109388C0 prologue: v24 (face) toward a valid live target.
    {
        auto* monster = Current(call, state);
        if (!monster) return false;
        auto* target = state->target.Get<CBaseEntity>();
        if (target && target->pev && target->edict() && static_cast<std::uint32_t>(target->pev->flags) != 0x80000000u)
        {
            const EHANDLE handle(target);
            const bool alive = target->IsAlive() != FALSE;
            if (!Current(call, state)) return false;
            if (alive && (target = handle.Get<CBaseEntity>()))
            {
                state->position.faceGoal = target->pev->origin;
                state->position.faceRequested = true;
            }
        }
    }
    const auto create = [&](const std::array<float, 3>& planned, std::optional<float> delay)
    {
        return Step(call, state, CCSOLTeddyTentacle::Create(runtime, call, teddy::ConfigureCandy(row, planned), delay,
            m_tentacles, m_tentacleEffects, state->error, CSOLTentacleCandy), "TeddyBear candy tentacle creation failed");
    };
    const auto yawForward = [&](float side, std::array<float, 2>& forward)
    {
        Vector direction, angles;
        if (!CandyDirection(call, state, direction)) return false;
        VEC_TO_ANGLES(direction, angles); // 11533950
        if (!Current(call, state)) return false;
        forward = csol::scenario::oberon::Forward(side + angles.y); // 11530060, yaw only
        return true;
    };
    switch (event->pattern)
    {
    case teddy::CandyPattern::Ray: // 109388C0 kind 0
        for (unsigned index = 0; index < 8; ++index)
        {
            const auto ray = teddy::SelectCandyRay(*event, index, 0); // kind 0 never reads +1E38
            std::array<float, 2> forward{};
            if (!ray || !yawForward(event->side, forward)) return Current(call, state) ? Unsupported(call, state,
                "TeddyBear candy ray could not be evaluated") : false;
            auto* monster = Current(call, state);
            if (!monster) return false;
            const auto planned = teddy::CandyRayPosition({monster->pev->origin.x, monster->pev->origin.y,
                monster->pev->origin.z}, forward, *ray);
            if (!create(planned, ray->delay)) return false;
        }
        break;
    case teddy::CandyPattern::Spiral: // kind 1 reads Teddy+1E38
        // TeddyBear's ctor chain never initializes +1E38 (operator new, no
        // memset) and no path reachable by TeddyBear writes it: 10975300 (the
        // only common writer) is reached from 113EA440, which TeddyBear's own
        // v140 10939EA0 replaces. The original value is indeterminate.
        // USER DEVIATION (2026-11-08): treat it as 0, i.e. the <= 1 branch.
        for (unsigned index = 0; index < 48; ++index)
        {
            const auto ray = teddy::SelectCandyRay(*event, index, 0);
            std::array<float, 2> forward{};
            if (!ray || !yawForward(ray->side, forward)) return Current(call, state) ? Unsupported(call, state,
                "TeddyBear candy spiral could not be evaluated") : false;
            auto* monster = Current(call, state);
            if (!monster) return false;
            const auto planned = teddy::CandyRayPosition({monster->pev->origin.x, monster->pev->origin.y,
                monster->pev->origin.z}, forward, *ray);
            if (!create(planned, ray->delay)) return false;
        }
        break;
    case teddy::CandyPattern::Players: // kind 2
        if (!gpGlobals) return false;
        for (int slot = 1; slot <= gpGlobals->maxClients && slot <= 32; ++slot)
        {
            auto* player = UTIL_PlayerByIndex(slot);
            auto* monster = Current(call, state);
            if (!monster) return false;
            if (!player || static_cast<int>(player->m_iTeam) == monster->pev->team ||
                static_cast<std::uint32_t>(player->pev->flags) == 0x80000000u) continue;
            const EHANDLE handle(player);
            const bool alive = player->IsAlive() != FALSE;
            monster = Current(call, state);
            if (!monster) return false;
            player = handle.Get<CBasePlayer>();
            if (!alive || !player) continue;
            const auto planned = teddy::CandyPrediction({monster->pev->origin.x, monster->pev->origin.y,
                monster->pev->origin.z}, {player->pev->origin.x, player->pev->origin.y, player->pev->origin.z},
                {player->pev->velocity.x, player->pev->velocity.y, player->pev->velocity.z});
            if (!create(planned, 1.100000023841858f)) return false; // 0x3F8CCCCD
        }
        break;
    }
    // Tail (a5 = 1): dust 200 ahead along side+yaw, ScreenShake(4,3,1) to
    // grounded clients, then 113E6670(1,...) with the per-hit 113E7AE0.
    std::array<float, 2> forward{};
    if (!yawForward(event->side, forward)) return false;
    auto* monster = Current(call, state);
    if (!monster) return false;
    const Vector origin = monster->pev->origin;
    const Vector front(forward[0] * 200.0f + origin.x, forward[1] * 200.0f + origin.y, 0.0f * 200.0f + origin.z);
    const int dust = MODEL_INDEX("models/concretegibs.mdl"); // 122BBDB4
    if (dust <= 0) return Unsupported(call, state, "TeddyBear candy dust model is not precached");
    MESSAGE_BEGIN(MSG_PVS, SVC_TEMPENTITY, front);
    WRITE_BYTE(TE_BREAKMODEL);
    WRITE_COORD(front.x); WRITE_COORD(front.y); WRITE_COORD(front.z);
    WRITE_COORD(6.0f); WRITE_COORD(6.0f); WRITE_COORD(2.0f);
    WRITE_COORD(0.0f); WRITE_COORD(0.0f); WRITE_COORD(100.0f);
    WRITE_BYTE(5); WRITE_SHORT(dust); WRITE_BYTE(5); WRITE_BYTE(5); WRITE_BYTE(64);
    MESSAGE_END();
    if (!Current(call, state)) return false;
    if (gmsgShake > 0 && gpGlobals)
        for (int slot = 1; slot <= gpGlobals->maxClients && slot <= 32; ++slot)
        {
            auto* edict = INDEXENT(slot);
            if (!Current(call, state)) return false;
            if (!edict || edict->free || !edict->pvPrivateData || !(edict->v.flags & FL_ONGROUND)) continue;
            MESSAGE_BEGIN(MSG_ONE, gmsgShake, nullptr, edict);
            WRITE_SHORT(4 * 4096); WRITE_SHORT(1 * 4096); WRITE_SHORT(3 * 256); // 11532710(4,3,1)
            MESSAGE_END();
        }
    else return Unsupported(call, state, "TeddyBear candy shake message is unavailable");
    if (!Current(call, state)) return false;
    if (!Step(call, state, CSOL_BossSector(runtime, call, row, true, state->error), "TeddyBear candy sector failed"))
        return false;
    // 10997E4F..10997E6A reads the target again after the generator tail.
    return GroundEffect(call, state, runtime, event->groundDistance, event->side);
}

bool CCSOLTeddyBearBehavior::GroundEffect(CSOLMonsterSpawnCall& call, const StatePtr& state,
    const std::shared_ptr<CCSOLScenarioRuntime>& runtime, float distance, float side)
{
    auto* monster = Current(call, state);
    if (!monster || !runtime || m_services->Runtime() != runtime || !runtime->session) return false;
    const auto models = runtime->session->Models().TeddyGroundModelIndices();
    if (!m_tentacles.Ready() || std::any_of(models.begin(), models.end(),
        [](int model) { return model <= 0 || model > 32767; }))
        return Unsupported(call, state, "TeddyBear ground resources are not precached");
    const int tentacle = m_tentacles.models[2];
    auto* target = state->target.Get<CBaseEntity>();
    // The original caller dereferences its current target, with no forward
    // fallback. Cancel a removed host target instead of inventing a direction.
    if (!target || !target->pev || !target->edict() || target->edict()->free) return false;
    const Vector origin = monster->pev->origin; // virtual128 = 10612440, not Feet
    const Vector direction = target->pev->origin - origin;
    if (!Finite(origin) || !Finite(direction) || !g_engfuncs.pfnVecToAngles)
        return Unsupported(call, state, "TeddyBear ground direction is unavailable");
    Vector angles;
    VEC_TO_ANGLES(direction, angles);
    if (!Current(call, state)) return false;
    angles.y += side;
    if (!Finite(angles)) return Unsupported(call, state, "TeddyBear ground angles are not finite");
    const auto forward = csol::scenario::oberon::Forward(angles.y);
    const Vector position(forward[0] * distance + origin.x, forward[1] * distance + origin.y,
        0.0f * distance + origin.z);
    const auto& messages = runtime->session->Messages();
    if (!Visual(call, state, messages.SendTeddyGroundDebris(position, models[0]),
        CSOLScenarioVisual::TeddyGround, "TeddyBear ground debris message failed"))
        return false;

    // 1148E500 uses the CRT stream, independently of engine RANDOM_FLOAT.
    const float randomYaw = (static_cast<float>(std::rand()) * std::bit_cast<float>(std::uint32_t{0x38000100})) *
        180.0f + 0.0f;
    if (!Current(call, state)) return false;
    csol::cso_tent::Model sign;
    sign.origin = Array(position);
    sign.angles[1] = randomYaw;
    sign.model = static_cast<std::uint16_t>(tentacle);
    sign.life = 35;
    sign.framerate = 25;
    sign.fade = 1;
    sign.renderamt = 200;
    sign.rendermode = 4;
    if (!Visual(call, state, messages.SendCsoTent(sign, position),
        CSOLScenarioVisual::TeddyGround, "TeddyBear ground tentacle message failed"))
        return false;

    // MP115302F0->115303C0 normal zero-velocity TE145. Its compact fields
    // are decoded before the portable world message, which uses float fields.
    csol::skillfx::WorldEffect effect;
    for (unsigned axis = 0; axis != 3; ++axis)
    {
        std::int16_t coordinate{};
        std::uint8_t angle{};
        if (!csol::cso_tent::detail::Coord(origin[axis], coordinate) ||
            !csol::cso_tent::detail::Angle(angles[axis], angle))
            return Unsupported(call, state, "TeddyBear ground model coordinates cannot be encoded");
        effect.model.origin[axis] = static_cast<float>(coordinate) * .125f;
        effect.angles[axis] = static_cast<float>(std::bit_cast<std::int8_t>(angle)) * (360.0f / 256.0f);
    }
    effect.model.model = static_cast<std::uint16_t>(models[1]);
    effect.model.owner = effect.model.excludedOwner = effect.model.sequence = 0;
    effect.model.frameMax = 256;
    effect.model.life = 0;
    effect.model.frameRate = 1;
    effect.model.alpha = 100;
    effect.model.fadeSpeed = 1;
    effect.model.scale = effect.model.fadeIn = 0;
    effect.model.renderMode = 5;
    effect.flags = 0;
    if (!Visual(call, state, messages.SendWorldEffect(effect),
        CSOLScenarioVisual::TeddyGround, "TeddyBear ground attack message failed"))
        return false;

    if (!g_engfuncs.pfnRandomFloat)
        return Unsupported(call, state, "TeddyBear ground explosion RNG is unavailable");
    const float x = RANDOM_FLOAT(-16.0f, 16.0f);
    if (!Current(call, state)) return false;
    const float y = RANDOM_FLOAT(-16.0f, 16.0f);
    if (!Current(call, state)) return false;
    csol::cso_tent::Explosion explosion;
    explosion.origin = {position.x + x, position.y + y, position.z - 30.0f};
    explosion.model = static_cast<std::uint16_t>(models[2]);
    explosion.scale = 10;
    explosion.framerate = 30;
    explosion.flags = 0;
    explosion.sound = csol::cso_tent::MooncakeSound;
    return Visual(call, state, messages.SendCsoTent(explosion, position),
        CSOLScenarioVisual::TeddyGround, "TeddyBear ground explosion message failed");
}

bool CCSOLTeddyBearBehavior::AttackModelEffect(CSOLMonsterSpawnCall& call, const StatePtr& state,
    const std::shared_ptr<CCSOLScenarioRuntime>& runtime, bool blackhole)
{
    auto* monster = Current(call, state);
    if (!monster || !runtime || m_services->Runtime() != runtime || !runtime->session) return false;
    // Resolve after BaseEvent: it can change the actor before this visual.
    const int model = runtime->session->Models().TeddyGroundModelIndices()[1];
    const auto effect = teddy::AttackModelEffect(blackhole ? teddy::AttackModelVisual::Blackhole2 :
        teddy::AttackModelVisual::Attack2, Array(monster->pev->origin), Array(monster->pev->angles), model);
    if (!effect) return Unsupported(call, state, "TeddyBear attack model effect cannot be encoded");
    return Visual(call, state, runtime->session->Messages().SendWorldEffect(*effect), CSOLScenarioVisual::TeddyAttackModel,
        "TeddyBear attack model effect message failed");
}

bool CCSOLTeddyBearBehavior::SpawnSparks(CSOLMonsterSpawnCall& call, const StatePtr& state,
    const std::shared_ptr<CCSOLScenarioRuntime>& runtime)
{
    if (!Current(call, state)) return false;
    if (!g_engfuncs.pfnRandomLong || !g_engfuncs.pfnRandomFloat)
        return Unsupported(call, state, "TeddyBear spawn sparks require engine RNG");
    const auto session = runtime->session;
    for (std::size_t index = 0; index != CSOLTeddySpawnSprites.size(); ++index)
    {
        CCSOLScenarioMessages::TempEmit effect;
        effect.sprite = CSOLTeddySpawnSprites[index];
        effect.attached = false;
        effect.count = 3; effect.life = 1.8f; effect.flags = 80;
        // MP10997FF8/10998012/1099802C: draws are B, G, R.
        effect.blue = static_cast<float>(RANDOM_LONG(70, 250));
        if (!Current(call, state)) return false;
        effect.green = static_cast<float>(RANDOM_LONG(70, 250));
        if (!Current(call, state)) return false;
        effect.red = static_cast<float>(RANDOM_LONG(70, 250));
        if (!Current(call, state)) return false;
        effect.byte8 = RANDOM_LONG(1, 5);
        if (!Current(call, state)) return false;
        effect.interval = RANDOM_FLOAT(.1f, .3f);
        auto* monster = Current(call, state);
        if (!monster) return false;
        // The original origin pointer is dereferenced after both RNG calls.
        // Reacquire the host actor after callbacks instead of holding it raw.
        effect.offset = Array(monster->pev->origin);
        effect.offset[2] += 150.0f;
        effect.velocity = {0, 0, 200};
        effect.byte9 = 16 + static_cast<int>(index); effect.byte10 = 5;
        effect.alpha = 240; effect.spread = 30; effect.size = 180;
        effect.gravity = .1f; effect.fade = .1f; effect.growth = 2;
        if (!Visual(call, state, session->Messages().SendTempEmit(effect),
            CSOLScenarioVisual::TeddySparks, "TeddyBear spawn spark message failed"))
            return false;
    }
    return Current(call, state) != nullptr;
}

bool CCSOLTeddyBearBehavior::MeteorBurn(CSOLMonsterSpawnCall& call, const StatePtr& state,
    const std::shared_ptr<CCSOLScenarioRuntime>& runtime)
{
    if (!Current(call, state) || !runtime || m_services->Runtime() != runtime || !runtime->session)
        return false;
    if (!g_engfuncs.pfnRandomFloat || !g_engfuncs.pfnRandomLong || !g_engfuncs.pfnIndexOfEdict)
        return Unsupported(call, state, "TeddyBear Meteor burn requires engine RNG and entity indices");
    const auto session = runtime->session;
    for (int attachment = 0; attachment != 2; ++attachment)
    {
        // MP109968A0/B1/C6: growth, size, spread; resolve the owner only
        // afterwards. The second hand repeats the complete original helper.
        CCSOLScenarioMessages::TempEmit effect;
        effect.sprite = CSOLTeddyMeteorSprite;
        effect.growth = RANDOM_FLOAT(2.0f, 5.0f);
        if (!Current(call, state)) return false;
        effect.size = static_cast<float>(RANDOM_LONG(20, 23));
        if (!Current(call, state)) return false;
        effect.spread = static_cast<float>(RANDOM_LONG(12, 32));
        auto* monster = Current(call, state);
        if (!monster) return false;
        effect.owner = ENTINDEX(monster->edict());
        if (!Current(call, state)) return false;
        effect.attachment = attachment;
        effect.count = -1;
        effect.interval = .01f;
        effect.life = .2f;
        effect.flags = 0x1430;
        effect.group = 2;
        effect.byte9 = 15;
        effect.byte10 = 5;
        effect.alpha = 250;
        effect.red = effect.green = effect.blue = 255;
        if (!Visual(call, state, session->Messages().SendTempEmit(effect),
            CSOLScenarioVisual::TeddyMeteor, "TeddyBear Meteor burn message failed"))
            return false;
    }
    return Current(call, state) != nullptr;
}

bool CCSOLTeddyBearBehavior::BlackholeEffect(CSOLMonsterSpawnCall& call, const StatePtr& state,
    const std::shared_ptr<CCSOLScenarioRuntime>& runtime)
{
    auto* monster = Current(call, state);
    const auto* row = Row(state);
    if (!monster || !row || !runtime || m_services->Runtime() != runtime || !runtime->session) return false;
    const auto session = runtime->session;
    const auto copy = *row;
    const float feet = Feet(*monster).z;
    // MP10997B16..10997BA1: damage precedes the second origin sample.
    if (!Step(call, state, CSOL_BossCylinder(runtime, call, copy, feet - 118.11000061035156f - 36.0f,
        feet + copy.damageHeight + 36.0f, -1, 50, false, state->error),
        "TeddyBear blackhole attack failed")) return false;
    monster = Current(call, state);
    if (!monster) return false;
    // Original host v128=10612440 returns entvars+8 (origin), not bbox Center.
    // Keep this second sample across debris and shake callbacks for the smoke.
    const Vector origin = monster->pev->origin;
    const int model = session->Models().TeddyGroundModelIndices()[0];
    const auto& messages = session->Messages();
    if (!Visual(call, state, messages.SendTeddyBlackholeDebris(origin, model), CSOLScenarioVisual::TeddyBlackhole,
        "TeddyBear blackhole debris message failed")) return false;
    // MP11532710 ignores its origin argument; only free/private/grounded
    // gates apply. Dead, same-team and dormant grounded clients remain eligible.
    if (!gpGlobals || !g_engfuncs.pfnPEntityOfEntIndex)
        return Unsupported(call, state, "TeddyBear blackhole client lookup is unavailable");
    for (int slot = 1; slot <= gpGlobals->maxClients && slot <= 32; ++slot)
    {
        auto* recipient = INDEXENT(slot);
        if (!Current(call, state)) return false;
        if (!recipient || recipient->free || !recipient->pvPrivateData || !(recipient->v.flags & FL_ONGROUND)) continue;
        if (!Visual(call, state, messages.SendTeddyTentacleShake(recipient), CSOLScenarioVisual::TeddyBlackhole,
            "TeddyBear blackhole screen-shake message failed")) return false;
    }
    return Visual(call, state, messages.SendTeddyBlackholeSmoke(origin), CSOLScenarioVisual::TeddyBlackhole,
        "TeddyBear blackhole smoke message failed");
}

bool CCSOLTeddyBearBehavior::SkillEvent(CSOLMonsterSpawnCall& call, StatePtr state,
    const std::shared_ptr<CCSOLScenarioRuntime>& runtime, int id)
{
    if (!Current(call, state) || state->eventing) return false;
    state->eventing = true;
    struct EventScope { bool& busy; ~EventScope() { busy = false; } } eventScope{state->eventing};
    const auto* row = Row(state);
    if (!row) return Current(call, state) != nullptr;
    switch (static_cast<teddy::Skill>(state->skill))
    {
    case teddy::Skill::Attack1: // 10997840: BaseEvent first, then ground only for1000.
        if (!BaseEvent(call, state, runtime, id)) return false;
        return id == teddy::EventSectorDamage ? GroundEffect(call, state, runtime, 150.0f, -5.0f) :
            Current(call, state) != nullptr;
    case teddy::Skill::Attack2: // 10997910: base first; id0 ef_bear_attack seq1.
        if (!BaseEvent(call, state, runtime, id)) return false;
        return id == 0 ? AttackModelEffect(call, state, runtime, false) : Current(call, state) != nullptr;
    case teddy::Skill::SpawnEvent: // 10997FD0: base first, then event0 world spark emitters.
        if (!BaseEvent(call, state, runtime, id)) return false;
        return id == 0 ? SpawnSparks(call, state, runtime) : Current(call, state) != nullptr;
    case teddy::Skill::Meteor: // 10997EF0: BaseEvent first, event2 stops group2.
        if (!BaseEvent(call, state, runtime, id)) return false;
        if (id != 2) return Current(call, state) != nullptr;
        if (!runtime || m_services->Runtime() != runtime || !runtime->session) return false;
        return Visual(call, state, runtime->session->Messages().SendTempEmitStop(2, 0), CSOLScenarioVisual::TeddyMeteor,
            "TeddyBear Meteor stop message failed");
    case teddy::Skill::Sliding:    // 10997F20
        if (id != 0) return BaseEvent(call, state, runtime, id);
        {
            // 10937B00(dir, rushPower, aniTime, fx=1, lift=1); emitter is sent on Push Enter.
            state->pushState = teddy::ConfigurePush(state->slidingDirection, row->rushPower, row->animationTime, true, true);
            state->move.pending = MovePush;
            state->contacts.clear();
            state->contactDamage = row->damage;
            state->contactUntil = row->animationTime + gpGlobals->time;
        }
        return Current(call, state) != nullptr;
    case teddy::Skill::CandyTentacle: // 10997D20: 1000 ignored; 1003 base; 0..5 tentacles
        if (id == teddy::EventEnd) return BaseEvent(call, state, runtime, id);
        if (id >= 0 && id <= 5) return CandyTentacles(call, state, runtime, id);
        return Current(call, state) != nullptr;
    case teddy::Skill::Blackhole: // 10997A90
        if (id == 0)
        {
            const auto session = runtime->session;
            return Step(call, state, CCSOLOberonBlackHole::Create(session, call, row->damageDelay, row->rushPower,
                state->error), "TeddyBear blackhole creation failed");
        }
        if (id == 1) return BlackholeEffect(call, state, runtime);
        if (id == teddy::EventEnd) return BaseEvent(call, state, runtime, id);
        return Current(call, state) != nullptr;
    case teddy::Skill::Blackhole2: // 10997980
        if (id == 0)
        {
            const auto session = runtime->session;
            return Step(call, state, CCSOLOberonBlackHole::Create(session, call, row->damageDelay, row->rushPower,
                state->error), "TeddyBear blackhole creation failed");
        }
        if (id == teddy::EventRoundDamage) return RoundAttack(call, state, runtime);
        if (id == 1) return AttackModelEffect(call, state, runtime, true); // 10997A10..10997A64
        if (id == teddy::EventEnd) return BaseEvent(call, state, runtime, id);
        return Current(call, state) != nullptr;
    case teddy::Skill::Change: // 10997EC0
        if (id != 0) return BaseEvent(call, state, runtime, id);
        if (auto* monster = Current(call, state)) monster->SetBodygroup(1, 1);
        return Current(call, state) != nullptr;
    }
    // NullSkill (117FE878) OnEvent 10937830.
    state->top.pending = TopSelect;
    return Current(call, state) != nullptr;
}

bool CCSOLFsmBossBehavior::Dispatch(CSOLMonsterSpawnCall& call, const StatePtr& state,
    const std::shared_ptr<CCSOLScenarioRuntime>& runtime)
{
    // 10939FF0 global list order: Push, (Jump), Chase, then skill timers.
    const float now = gpGlobals->time;
    for (const int id : state->push.Due(now))
    { (void)id; state->move.pending = MoveStop; } // 10937870
    for (const int id : state->chase.Due(now))
    { (void)id; state->top.pending = TopSkill; } // 10937850
    for (const int id : state->timer.Due(now))
        if (!SkillEvent(call, state, runtime, id)) return false;
    return Current(call, state) != nullptr;
}

bool CCSOLFsmBossBehavior::EnterTop(CSOLMonsterSpawnCall& call, const StatePtr& state, int id)
{
    const float now = gpGlobals->time;
    if (id == TopSelect) { state->move.pending = MoveIdle; return true; } // 10936E80
    if (id == TopChase)
    {
        // 10936C00
        const auto* row = Row(state);
        if (!row) { state->top.pending = TopSelect; return true; }
        state->move.pending = MoveChase;
        teddy::ScheduleChase(*row, state->chase, now);
        return true;
    }
    if (id != TopSkill) return true;
    return EnterSkill(call, state);
}

bool CCSOLTeddyBearBehavior::EnterSkill(CSOLMonsterSpawnCall& call, const StatePtr& state)
{
    const float now = gpGlobals->time;
    const auto* row = Row(state);
    if (!row) return Step(call, state, false, "TeddyBear skill state has no row");
    if (!teddy::KnownSkill(state->skill))
    {
        teddy::ScheduleNullSkill(state->timer, now); // 10936BB0
        state->move.pending = MoveIdle;
        return true;
    }
    const auto skill = static_cast<teddy::Skill>(state->skill);
    teddy::ScheduleSkill(skill, *row, state->timer, now);
    if (!SetRowSequence(call, state)) return false;
    if (skill == teddy::Skill::Blackhole || skill == teddy::Skill::Blackhole2)
        if (!SetRowSequence(call, state)) return false; // second 11383350 after the replacement schedule
    auto* monster = Current(call, state);
    if (!monster) return false;
    auto* target = state->target.Get<CBaseEntity>();
    switch (skill)
    {
    case teddy::Skill::SpawnEvent: monster->pev->takedamage = DAMAGE_NO; break; // 109960B0
    case teddy::Skill::Attack1: // 109959F0 vt24(target origin)
        if (target) { state->position.faceGoal = target->pev->origin; state->position.faceRequested = true; }
        break;
    case teddy::Skill::Sliding: // 10995F10
        if (target)
        {
            state->position.faceGoal = target->pev->origin;
            state->position.faceRequested = true;
            state->slidingDirection = teddy::SlidingDirection(Array(monster->pev->origin), Array(target->pev->origin));
        }
        break;
    case teddy::Skill::Meteor:
    {
        // 10995D62 passes room id0; an omitted boss_room id defaults to0.
        const auto runtime = m_services->Runtime();
        const auto session = runtime ? runtime->session : nullptr;
        if (!MeteorBurn(call, state, runtime) || !Current(call, state)) return false;
        const auto* meteorRow = Row(state);
        if (!meteorRow) return false;
        // 10995D97..DB7 samples these three fields before room/creation callbacks.
        const CSOLTeddyMeteorParameters parameters{meteorRow->damage, meteorRow->kickSide, meteorRow->kickUp};
        Vector minimum, maximum;
        const auto room = session->BossRooms().Bounds(0, minimum, maximum);
        if (!Current(call, state)) return false;
        if (room == CSOLBossRoomResult::Missing) return true; // Original10995DC7 skips creation only on a failed lookup.
        if (room == CSOLBossRoomResult::Unavailable)
            return Unsupported(call, state, "TeddyBear meteor boss_room query was cancelled or unavailable");
        // Human-authorized deviation, 2026-11-12: defer gift weapon rewards.
        // GiftTouch keeps fireworks/removal without calling the grant path;
        // missing reward weapons must not disable this Meteor attack.
        auto effects = CSOL_CreateTeddyMeteorEffects(runtime, state->error);
        if (!Step(call, state, effects != nullptr, "TeddyBear Meteor effects are unavailable")) return false;
        return Step(call, state, CCSOLTeddyMeteor::Create(runtime, call, minimum, maximum, parameters,
            std::move(effects), state->error), "TeddyBear Meteor entity creation failed");
    }
    default: break;
    }
    return Current(call, state) != nullptr;
}

bool CCSOLFsmBossBehavior::ExitTop(CSOLMonsterSpawnCall& call, const StatePtr& state, int id)
{
    if (id == TopChase) { state->chase.Reset(); state->move.pending = MoveStop; return true; } // 10936ED0
    return id != TopSkill || ExitSkill(call, state);
}

bool CCSOLTeddyBearBehavior::ExitSkill(CSOLMonsterSpawnCall& call, const StatePtr& state)
{
    if (!teddy::KnownSkill(state->skill)) { state->timer.Reset(); return true; } // 10936EB0
    switch (static_cast<teddy::Skill>(state->skill))
    {
    case teddy::Skill::SpawnEvent: // 10996190 (timeline left as is)
        if (auto* monster = Current(call, state)) monster->pev->takedamage = DAMAGE_YES;
        break;
    case teddy::Skill::Sliding: // 10996160
        state->contacts.clear();
        state->contactUntil = -1.0f;
        break;
    default: state->timer.Reset(); break; // 1093B460
    }
    return Current(call, state) != nullptr;
}

bool CCSOLFsmBossBehavior::UpdateTop(CSOLMonsterSpawnCall& call, const StatePtr& state)
{
    auto& machine = state->top;
    if (machine.pending != -1)
    {
        // 10A1AF70: Exit(current), Enter(pending), previous=current, then
        // current = the pending slot as it stands after Enter, pending = -1.
        if (machine.current != -1 && !ExitTop(call, state, machine.current)) return false;
        if (!EnterTop(call, state, machine.pending)) return false;
        machine.previous = machine.current;
        machine.current = machine.pending;
        machine.pending = -1;
    }
    if (machine.current == TopSelect)
    {
        // 10939C90
        bool selected{};
        if (!SelectSkill(call, state, selected)) return Step(call, state, false, "TeddyBear skill selection failed");
        if (!selected) return true;
        const auto* row = Row(state);
        if (!row) return Step(call, state, false, "TeddyBear selected no row");
        state->skill = row->type; // map[row.type]; AddState(2) runs TimerState Init
        state->timer.Reset();
        // GameRules v354 permission-directory notification is not rebuilt.
        const auto runtime = m_services->Runtime();
        if (!runtime || !runtime->session) return false;
        runtime->session->Messages().WarnVisualFailure(CSOLScenarioVisual::BossSkillHint,
            "original rules354 permission directory is not yet implemented");
        if (!Current(call, state)) return false;
        if (!(0.0f < row->forceAttackTime)) { machine.pending = TopSkill; state->move.pending = MoveStop; }
        else machine.pending = TopChase;
        return Current(call, state) != nullptr;
    }
    if (machine.current == TopChase)
    {
        // 10939870
        auto* target = state->target.Get<CBaseEntity>();
        bool valid = ValidPlayerEntity(target);
        if (valid) { valid = target->IsAlive() != FALSE; if (!Current(call, state)) return false; }
        target = state->target.Get<CBaseEntity>();
        if (!valid || !target) { machine.pending = TopSelect; return true; }
        const auto* row = Row(state);
        auto* monster = Current(call, state);
        if (!monster || !row) return monster != nullptr;
        const auto host = Array(monster->pev->origin), goal = Array(target->pev->origin);
        if (teddy::ChaseReady(*row, teddy::ChaseDistance(host, goal), monster->pev->angles.y,
            teddy::ChaseDirection(host, goal))) machine.pending = TopSkill;
    }
    return machine.current != TopSkill || TickSkill(call, state);
}

bool CCSOLFsmBossBehavior::EnterMove(CSOLMonsterSpawnCall& call, const StatePtr& state, int id)
{
    if (id == MoveStop) return ResetMotion(call, state); // 10936EA0
    if (id == MovePush)
    {
        // 10936D30 sends the owner emitter before resetting/starting the timer.
        if (state->pushState.effect)
        {
            const auto runtime = m_services ? m_services->Runtime() : nullptr;
            auto* monster = Current(call, state);
            if (!runtime || !monster) return false;
            CCSOLScenarioMessages::TempEmit effect;
            effect.sprite = CSOLTeddySlidingSprite;
            effect.owner = monster->entindex();
            if (!Current(call, state)) return false;
            effect.attached = false;
            effect.count = 3; effect.interval = .1f; effect.life = .5f;
            effect.flags = 0x30; effect.byte9 = 30; effect.byte10 = 5;
            effect.alpha = effect.red = effect.green = effect.blue = 255;
            effect.size = 50; effect.fade = effect.growth = .2f;
            if (!Visual(call, state, runtime->session->Messages().SendTempEmit(effect), CSOLScenarioVisual::TeddySlide,
                "TeddyBear Sliding emitter message failed")) return false;
        }
        state->push.Reset();
        state->push.Add(state->pushState.duration, 0);
        state->push.Start(gpGlobals->time);
    }
    return true;
}

bool CCSOLFsmBossBehavior::ExitMove(CSOLMonsterSpawnCall&, const StatePtr& state, int id)
{
    if (id == MovePush) state->push.Reset(); // 10936EB0
    return true;
}

bool CCSOLFsmBossBehavior::UpdateMove(CSOLMonsterSpawnCall& call, const StatePtr& state,
    CCSOLOrdinaryMonsterServices& ordinary)
{
    auto& machine = state->move;
    if (machine.pending != -1)
    {
        if (machine.current != -1 && !ExitMove(call, state, machine.current)) return false;
        if (!EnterMove(call, state, machine.pending)) return false;
        machine.previous = machine.current;
        machine.current = machine.pending;
        machine.pending = -1;
    }
    auto* monster = Current(call, state);
    if (!monster) return false;
    switch (machine.current)
    {
    case MoveStop: return ResetMotion(call, state);
    case MoveIdle: // 109399C0
        if (monster->Type()->speed != 0 && !ResetMotion(call, state)) return false;
        return UpdateLocomotion(call, state);
    case MoveChase: // 10939BC0
        return ChaseStep(call, state, ordinary) && UpdateLocomotion(call, state);
    case MovePush: // 10939C10
    {
        const auto velocity = teddy::StepPush(state->pushState);
        if (!std::isfinite(velocity[0]) || !std::isfinite(velocity[1]) || !std::isfinite(velocity[2]))
            return Step(call, state, false, "TeddyBear push velocity is not finite");
        monster->pev->velocity = Vector(velocity.data());
        return true;
    }
    default: return true;
    }
}

bool CCSOLFsmBossBehavior::Update140(CSOLMonsterSpawnCall& call, const StatePtr& state,
    CCSOLOrdinaryMonsterServices& ordinary)
{
    // FSMBasedImprov +140 = 10939EA0.
    const auto runtime = m_services->Runtime();
    if (!runtime) return false;
    if (!FallbackTarget(call, state) || !Dispatch(call, state, runtime)) return false;
    return UpdateTop(call, state) && UpdateMove(call, state, ordinary);
}

bool CCSOLFsmBossBehavior::UpdatePosition(CSOLMonsterSpawnCall& call, const StatePtr& state,
    CCSOLOrdinaryMonsterServices& ordinary)
{
    // D4 = 11399DB0: common F4 113F1CE0 (gate +1D84 = -1 after reset), then +140.
    auto* monster = Current(call, state);
    if (!monster) return false;
    const auto* appearance = csol::scenario::FindMonsterAppearance(monster->Type()->appearance);
    const auto navigation = state->navigation;
    if (!appearance || navigation->World().Generation() != state->position.worldGeneration)
        return Step(call, state, false, "TeddyBear position prerequisites changed");
    const auto result = CSOL_UpdateOrdinaryMonsterPosition(call, navigation->World(), ordinary.Occupancy(),
        *appearance, state->position, FrameInterval, monster->HostState().moveAfter, -1.0f,
        navigation->ClimberLadders());
    monster = Current(call, state);
    if (!monster || result == CSOLMonsterPositionResult::Cancelled) return false;
    if (result == CSOLMonsterPositionResult::Failed) return Step(call, state, false, "TeddyBear F4 failed");
    if (result == CSOLMonsterPositionResult::NavigationExpired) monster->HostState().navigationExpired = true;
    return Update140(call, state, ordinary);
}

bool CCSOLFsmBossBehavior::UpdateBehavior(CSOLMonsterSpawnCall& call, const StatePtr& state)
{
    // D0 = 11399D20: deltas, then +13C (FSM: ret 4).
    auto* monster = Current(call, state);
    if (!monster || cv_hostage_stop.value > 0) return monster != nullptr;
    state->deltaX = monster->pev->origin.x - state->previousOrigin.x;
    state->deltaY = monster->pev->origin.y - state->previousOrigin.y;
    state->previousOrigin = monster->pev->origin;
    return true;
}

void CCSOLTeddyBearBehavior::Touch(CCSOLScenarioMonster& entity, CBaseEntity* other)
{
    // vE0 = 109982D0.
    const auto services = m_services ? m_services->Ordinary() : nullptr;
    auto state = m_state;
    if (!services || !state || !other || !gpGlobals || !state->error.message.empty()) return;
    CSOLMonsterSpawnCall call(services->Map(), services->Pool(), services->Deaths(), entity, this, m_services);
    if (!Current(call, state)) return;
    EHANDLE handle(other);
    bool eligible = other->IsPlayer() != FALSE;
    if (!Current(call, state) || !handle.Get<CBaseEntity>()) return;
    if (!eligible) eligible = other->Classify() == 17;
    if (!Current(call, state) || !handle.Get<CBaseEntity>() || !eligible) return;
    if (!(gpGlobals->time <= state->contactUntil)) return;
    if (std::find(state->contacts.begin(), state->contacts.end(), other) == state->contacts.end())
    {
        state->contacts.push_back(other);
        auto* monster = Current(call, state);
        if (!monster) return;
        other->TakeDamage(monster->pev, monster->pev, state->contactDamage, DMG_BULLET);
        if (!Current(call, state)) return;
    }
    const auto* row = Row(state);
    if (!row || row->type != static_cast<std::int16_t>(teddy::Skill::Sliding) || !handle.Get<CBaseEntity>()) return;
    const auto impulse = teddy::SlidingContactImpulse(*row);
    if (!services->ApplyContactImpulse(call, handle, Vector(impulse.data()), state->error) && Current(call, state) &&
        state->error.message.empty()) state->error.message = "TeddyBear sliding knockback failed";
}

bool CCSOLFsmBossBehavior::ValidateTarget(CSOLMonsterSpawnCall& call, const StatePtr& state,
    CCSOLOrdinaryMonsterServices& services)
{
    // Shared CZombiImprov v144 (as in the Oberon owner).
    auto* target = state->target.Get<CBaseEntity>();
    if (!target) return true;
    const bool player = target->IsPlayer() != FALSE;
    if (!Current(call, state)) return false;
    target = state->target.Get<CBaseEntity>();
    if (!target) return true;
    bool excluded{};
    if (player)
    {
        const bool dormant = static_cast<std::uint32_t>(target->pev->flags) == 0x80000000u;
        if (!Step(call, state, services.PlayerTargetExcluded(call, state->target, excluded, state->error),
            "TeddyBear player target feature query failed")) return false;
        excluded = excluded || dormant;
    }
    else excluded = (target->pev->effects & EF_NODRAW) != 0;
    if (excluded) state->target = nullptr;
    return true;
}

bool CCSOLFsmBossBehavior::UpdateStatusTick(CSOLMonsterSpawnCall& call, bool& elapsed)
{
    elapsed = false;
    auto state = m_state;
    auto* monster = Current(call, state);
    if (!monster || !gpGlobals) return false;
    auto& status = monster->HostState();
    if (!(gpGlobals->time >= status.statusUpdateAt)) return true;
    elapsed = true;
    status.statusUpdateAt = gpGlobals->time + 1.0f;
    if (monster->pev->health > 0 && status.damageScaleCount != 0)
    {
        status.damageScaleCount = std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(status.damageScaleCount) - 1u);
        monster->pev->health -= status.nonlethalDamage;
        if (!(monster->pev->health > 0)) monster->pev->health = 1;
    }
    else if (status.damageScaleCount <= 0)
    {
        status.nonlethalDamage = 0;
        status.damageScaleCount = 0;
        status.damageScale = 1.0f;
    }
    return true;
}

bool CCSOLFsmBossBehavior::UpdateAmbientAndEffects(CSOLMonsterSpawnCall& call,
    const StatePtr& state, CCSOLOrdinaryMonsterServices&)
{
    auto* monster = Current(call, state);
    if (!monster || !gpGlobals) return false;
    const auto* appearance = csol::scenario::FindMonsterAppearance(monster->Type()->appearance);
    if (!Step(call, state, appearance != nullptr, "TeddyBear ambient appearance is unavailable")) return false;
    if (!appearance->ambientSound.empty() && gpGlobals->time > state->spawn->ambientAt)
    {
        if (!Step(call, state, g_engfuncs.pfnEmitSound != nullptr, "TeddyBear ambient sound service is unavailable"))
            return false;
        state->spawn->ambientAt = (gpGlobals->time + 7.0f) + static_cast<float>(std::rand() % 15);
        EMIT_SOUND_DYN(monster->edict(), CHAN_BODY, appearance->ambientSound.data(), 1.0f, ATTN_NORM, 0, PITCH_NORM);
        if (!Current(call, state)) return false;
    }
    bool elapsed{};
    if (!Step(call, state, UpdateStatusTick(call, elapsed), "TeddyBear status update failed")) return false;
    struct Capture { CCSOLFsmBossBehavior* owner; CSOLMonsterSpawnCall& call; StatePtr state; };
    const Capture capture{this, call, state};
    const CSOLMonsterEffectGuard guard{[](const void* value)
    {
        const auto& scope = *static_cast<const Capture*>(value);
        return scope.owner->Current(scope.call, scope.state);
    }, &capture};
    monster = Current(call, state);
    if (!monster) return false;
    auto effects = monster->DamageEffects();
    if (!Step(call, state, effects != nullptr, "TeddyBear damage effects are unavailable")) return false;
    if (elapsed && !Step(call, state, effects->Tick(call, guard, state->error), "TeddyBear DOT update failed"))
        return false;
    return Step(call, state, CSOL_UpdateMonsterGait(call, state->error, [](const void* value)
    {
        const auto& scope = *static_cast<const Capture*>(value);
        return scope.owner->Current(scope.call, scope.state) != nullptr;
    }, &capture), "TeddyBear gait update failed");
}

BOOL CCSOLFsmBossBehavior::TakeDamage(CCSOLScenarioMonster& monster,
    entvars_t* inflictor, entvars_t* attacker, float damage, int damageType)
{
    return TakeDamageWithContext(monster, inflictor, attacker, damage, damageType, {});
}

BOOL CCSOLFsmBossBehavior::TakeDamageWithContext(CCSOLScenarioMonster& monster,
    entvars_t* inflictor, entvars_t* attacker, float damage, int damageType,
    const CSOLMonsterDeathContext& damageContext)
{
    // Damage slots v150..v164 equal Oberon's (vtable diff), incl. v154 113E7030.
    auto services = m_services ? m_services->Ordinary() : nullptr;
    auto state = m_state;
    if (!services || !state) return FALSE;
    CSOLMonsterSpawnCall call(services->Map(), services->Pool(), services->Deaths(), monster, this, m_services);
    if (!Current(call, state)) return FALSE;
    auto owner = m_damage;
    if (!owner)
    {
        if (state->error.message.empty()) state->error.message = "TeddyBear damage owner is not installed";
        return FALSE;
    }
    struct DamageContext { CCSOLFsmBossBehavior* owner; CSOLMonsterSpawnCall* call; StatePtr state; };
    const DamageContext context{this, &call, state};
    return owner->Apply(call, inflictor, attacker, damage, damageType, state->error,
        [](const void* pointer)
        {
            const auto& context = *static_cast<const DamageContext*>(pointer);
            return context.owner->Current(*context.call, context.state) != nullptr;
        }, &context, damageContext);
}

void CCSOLFsmBossBehavior::Killed(CCSOLScenarioMonster& monster, entvars_t* attacker, int)
{
    auto services = m_services ? m_services->Ordinary() : nullptr;
    auto state = m_state;
    if (!services || !state) return;
    CSOLMonsterSpawnCall call(services->Map(), services->Pool(), services->Deaths(), monster, this, m_services);
    if (!Current(call, state)) return;
    CSOLMonsterDeathArguments arguments;
    arguments.combatDeath = true;
    if (attacker) arguments.attacker = CBaseEntity::Instance(attacker);
    services->Deaths().Request(monster, arguments);
}

CSOLMonsterDeathParameters CCSOLFsmBossBehavior::DeathParameters() const
{
    if (!m_state || !m_state->spawn) return {};
    return {m_state->spawn->attributes.bonusMoney, m_state->spawn->skill, m_state->spawn->shortDeath};
}

bool CCSOLFsmBossBehavior::BeforeDeath(CSOLMonsterDeathCall& call, csol::scenario::ConfigError& error)
{
    auto services = m_services ? m_services->Ordinary() : nullptr;
    if (!services) return false;
    auto* monster = call.Current();
    if (!monster) return false;
    return !(monster->HostState().frozenRemaining > 0) || services->FrozenDeath(call, error);
}

bool CCSOLFsmBossBehavior::AdjustDeathDuration(CSOLMonsterDeathCall& call, float&, csol::scenario::ConfigError&)
{
    return m_services && m_services->OwnerCurrent() && call.Current() != nullptr;
}

bool CCSOLFsmBossBehavior::PostDeath(CSOLMonsterDeathCall& call, csol::scenario::ConfigError&)
{
    return m_services && m_services->OwnerCurrent() && call.Current() != nullptr;
}

bool CCSOLFsmBossBehavior::SelectDeathSequence(CSOLMonsterDeathCall& call,
    int& sequence, csol::scenario::ConfigError& error)
{
    // Shared v16C = 113E7000: LookupSequence("death"), fallback Gutshot.
    const auto state = m_state;
    auto* monster = call.Current();
    if (!m_services || !m_services->OwnerCurrent() || !state || !state->spawn || !monster || monster->Behavior() != this)
        return false;
    if (!g_engfuncs.pfnGetModelPtr) { error.message = "TeddyBear death model query is unavailable"; return false; }
    void* model = GET_MODEL_PTR(monster->edict());
    if (!m_services->OwnerCurrent() || m_state != state || call.Current() != monster) return false;
    sequence = ::LookupSequence(model, DeathLabel());
    if (sequence == -1) sequence = state->spawn->sequences[csol::scenario::MonsterSequence::Gutshot];
    return true;
}

bool CCSOLTeddyBearBehavior::ResolveHitDamage(CSOLMonsterDamageCall& call, int weapon,
    csol::scenario::ConfigError& error)
{ return CSOL_ResolveOberonHitDamage(call, weapon, error); }

bool CCSOLFsmBossBehavior::DamageFlinch(CSOLMonsterSpawnCall& call, csol::scenario::ConfigError& error)
{
    // v164 common flinch gate excludes type IDs above 29999.
    if (Current(call, m_state)) error.message = "TeddyBear must be excluded by the original normal flinch gate";
    return false;
}

void CCSOLFsmBossBehavior::Think(CCSOLScenarioMonster& entity)
{
    auto services = m_services ? m_services->Ordinary() : nullptr;
    auto state = m_state;
    if (!services || !state || state->thinking || !state->error.message.empty() || !gpGlobals) return;
    CSOLMonsterSpawnCall call(services->Map(), services->Pool(), services->Deaths(), entity, this, m_services);
    auto* monster = Current(call, state);
    if (!monster) return;
    struct Scope { bool& busy; Scope(bool& value) : busy(value) { busy = true; } ~Scope() { busy = false; } } scope(state->thinking);
    try
    {
        monster->pev->nextthink = gpGlobals->time + FrameInterval;
        if (!ValidateTarget(call, state, *services)) return;
        monster = Current(call, state);
        if (!monster || (monster->pev->effects & EF_NODRAW)) return;
        auto& host = monster->HostState();
        if (host.frozenRemaining > 0)
        {
            host.frozenRemaining = std::max(0.0f, host.frozenRemaining - FrameInterval);
            if (host.frozenRemaining <= 0)
            {
                monster->pev->rendercolor = Vector(255, 255, 255);
                struct ResetContext { CCSOLFsmBossBehavior* owner; CSOLMonsterSpawnCall* call; StatePtr state; };
                ResetContext context{this, &call, state};
                const bool reset = CSOL_ResetMonsterSequenceInfo(call, [](const void* pointer)
                {
                    const auto& context = *static_cast<const ResetContext*>(pointer);
                    return context.owner->Current(*context.call, context.state) != nullptr;
                }, &context);
                if (!Step(call, state, reset, "TeddyBear thaw sequence reset failed")) return;
            }
        }
        if (gpGlobals->time > state->spawn->animationAt)
        {
            monster = Current(call, state);
            if (!monster) return;
            if (monster->HostState().frozenRemaining > 0) monster->pev->framerate = 0;
            else monster->StudioFrameAdvance(0);
            struct EventContext { CCSOLFsmBossBehavior* owner; CSOLMonsterSpawnCall* call; StatePtr state; };
            EventContext context{this, &call, state};
            const bool dispatched = CSOL_DispatchMonsterAnimationEvents(call, [](const void* pointer)
            {
                const auto& context = *static_cast<const EventContext*>(pointer);
                return context.owner->Current(*context.call, context.state) != nullptr;
            }, &context);
            if (!Step(call, state, dispatched, "TeddyBear animation events failed")) return;
            state->spawn->animationAt = gpGlobals->time + FrameInterval;
        }
        monster = Current(call, state);
        if (!monster) return;
        if (monster->HostState().frozenRemaining <= 0)
        {
            const auto behavior = services->Deaths().BeginBehavior(*monster);
            if (!Step(call, state, behavior.has_value(), "TeddyBear behavior death scope failed")) return;
            bool moved = true;
            bool cancelled = false;
            try
            {
                if (monster->pev->deadflag != DEAD_DEAD) moved = UpdatePosition(call, state, *services);
                cancelled = Current(call, state) == nullptr;
            }
            catch (...)
            {
                if (Current(call, state)) state->error.message = "TeddyBear position callback threw";
                moved = false;
            }
            const bool ended = services->Deaths().EndBehavior(*behavior);
            if (cancelled) return;
            if (!Step(call, state, ended && moved, "TeddyBear position update failed")) return;
        }
        if (state->spawn->updateAt > gpGlobals->time) return;
        state->spawn->updateAt = gpGlobals->time + 0.1f;
        monster = Current(call, state);
        if (!monster) return;
        if (monster->HostState().frozenRemaining <= 0 && !UpdateBehavior(call, state)) return;
        UpdateAmbientAndEffects(call, state, *services);
    }
    catch (...)
    {
        if (Current(call, state)) state->error.message = "TeddyBear Think callback threw";
    }
}
