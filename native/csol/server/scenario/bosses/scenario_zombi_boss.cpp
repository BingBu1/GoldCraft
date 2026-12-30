// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "scenario_zombi_boss.h"
#include "scenario_oberon_attacks.h"
#include "../../../scenario/bosses/zombi_boss.hpp"
#include "../monsters/scenario_monster_services.h"
#include "../monsters/scenario_monster_damage.h"
#include "../monsters/scenario_monster_effects.h"
#include "../core/scenario_gameplay.h"
#include "../core/scenario_runtime.h"
#include "../core/scenario_session.h"
#include "../core/game_rules_gate.h"
#include "hostage/hostage.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <stdexcept>

#pragma clang fp contract(off)
namespace
{
constexpr float FrameInterval = 1.0f / 30.0f;
void Start(csol::scenario::BossSkillTimer& clock, float duration)
{ clock.duration = duration; clock.deadline = gpGlobals->time + duration; clock.startedAt = gpGlobals->time; }
float Square3(const Vector& v) { return (v.y * v.y + v.x * v.x) + v.z * v.z; }
bool Finite(const Vector& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
Vector Feet(const CCSOLScenarioMonster& monster)
{
    Vector feet = monster.pev->origin;
    if (const auto* appearance = csol::scenario::FindMonsterAppearance(monster.Type()->appearance))
        feet.z += appearance->feetZ;
    return feet;
}
}

CCSOLZombiBossServices::CCSOLZombiBossServices(std::shared_ptr<CCSOLScenarioRuntime> runtime,
    std::shared_ptr<CCSOLScenarioMonsterServices> ordinary)
    : m_runtime(runtime), m_ordinary(ordinary), m_session(runtime->session) {}

std::shared_ptr<CCSOLScenarioRuntime> CCSOLZombiBossServices::Runtime() const
{
    const auto runtime = m_runtime.lock();
    const auto ordinary = m_ordinary.lock();
    return runtime && !runtime->Closing() && runtime->session == m_session && ordinary &&
        runtime->monsterServices == ordinary && ordinary->OwnerCurrent() ? runtime : nullptr;
}
std::shared_ptr<CCSOLScenarioMonsterServices> CCSOLZombiBossServices::Ordinary() const
{ return Runtime() ? m_ordinary.lock() : nullptr; }
csol::scenario::WaveSchedule* CCSOLZombiBossServices::BossWaveSchedule() const
{
    return Runtime() ? &m_session->Map().Round().Schedule() : nullptr;
}
bool CCSOLZombiBossServices::OwnerCurrent() const { return Runtime() != nullptr; }
const CCSOLScenarioMessages& CCSOLZombiBossServices::BossMessages() const { return m_session->Messages(); }
bool CCSOLZombiBossServices::RulesSkillStarted(CSOLMonsterSpawnCall&, csol::scenario::ConfigError& error)
{
    // 113E4F37 calls the same rules v354 as Oberon (no failure return). Its
    // permission-directory producer is not reconstructed: report, never fake.
    error.message = "original rules354 permission directory is not yet implemented";
    return false;
}

CCSOLZombiBossBehavior::CCSOLZombiBossBehavior(std::shared_ptr<CCSOLZombiBossServices> services,
    std::shared_ptr<CCSOLOrdinaryMonsterDamage> damage, std::shared_ptr<csol::scenario::BossSkills> skills)
    : m_services(services), m_damage(std::move(damage)), m_skills(std::move(skills)),
      m_control(std::make_shared<CCSOLMonsterBossControl>(m_skills, services, CSOLBossControlKind::ZombiBoss))
{
    // MP113E4940: every actual base-controller construction resets the shared
    // room selection, including the derived Dione/Revenant/Light controllers.
    const auto runtime = services ? services->Runtime() : nullptr;
    if (!runtime || !runtime->session ||
        !runtime->session->BossRooms().ControllerConstructed(runtime->session->Map().EntityAccess()))
        throw std::runtime_error("ZombiBoss room cache requires its live session");
}

CCSOLScenarioMonster* CCSOLZombiBossBehavior::Current(CSOLMonsterSpawnCall& call, const StatePtr& state) const
{
    const auto services = m_services.lock();
    if (!services || !services->OwnerCurrent() || !state || m_state != state ||
        !state->control || state->control != m_control->State()) return nullptr;
    auto* monster = call.Current();
    return monster && monster->pev->deadflag != DEAD_DEAD &&
        monster->Behavior() == this && state->control->spawn &&
        monster->Pool()->Borrowed(*monster) && monster->Pool()->Lease(*monster) == state->control->lease &&
        state->control->spawn->lease == state->control->lease ? monster : nullptr;
}
bool CCSOLZombiBossBehavior::Step(CSOLMonsterSpawnCall& call, const StatePtr& state, bool result, const char* failure)
{
    if (!Current(call, state)) return false;
    if (!result && state->error.message.empty()) state->error.message = failure;
    return result && state->error.message.empty();
}
bool CCSOLZombiBossBehavior::ResetForSpawn(CSOLMonsterSpawnCall& input,
    CSOLMonsterSpawnState& spawn, csol::scenario::ConfigError& error)
{
    const auto services = m_services.lock();
    const auto ordinary = services ? services->Ordinary() : nullptr;
    auto* monster = input.Current();
    if (!ordinary || !monster || monster->Behavior() != this || !input.BelongsTo(ordinary->Map())) return false;
    CSOLMonsterSpawnCall call(ordinary->Map(), ordinary->Pool(), ordinary->Deaths(), *monster, this, services);
    auto navigation = ordinary->PinNavigation();
    if (!services->OwnerCurrent() || !call.Current()) return false;
    if (!navigation || !navigation->World().Ready())
    { error.message = "ZombiBoss requires the actual loaded navigation world"; return false; }
    if (!m_control->Reset(call, spawn, error)) return false;
    auto state = std::make_shared<State>();
    state->control = m_control->State();
    state->navigation = std::move(navigation);
    state->control->position.worldGeneration = state->navigation->World().Generation();
    m_state = state;
    return Current(call, state) != nullptr;
}
bool CCSOLZombiBossBehavior::MoveTo(CSOLMonsterSpawnCall& call, const StatePtr& state, const Vector& goal)
{
    auto* monster = Current(call, state);
    if (!monster || !Finite(goal) || state->control->position.startingJump) return false;
    auto& control = *state->control;
    auto& position = control.position;
    const Vector change = goal - position.destination;
    if (change.z < 36 && Square3(change) < 90000 &&
        Square3(monster->pev->origin - position.destination) > 202500) return true;
    position.destination = goal;
    position.follower.Reset();
    ++position.updateSerial;
    if (!control.knownGoodValid)
    {
        control.knownGoodValid = true;
        if (!(gpGlobals->time <= position.jumpUntil) && !position.motion.crouching)
        {
            if (gpGlobals->time > control.knownGoodClock.deadline)
            {
                Start(control.knownGoodClock, 1);
                control.previousKnownGood = control.knownGood;
                control.previousKnownGoodValid = true;
            }
            control.knownGood = Feet(*monster);
        }
    }
    return true;
}
bool CCSOLZombiBossBehavior::Stop(CSOLMonsterSpawnCall& call, const StatePtr& state)
{
    auto* monster = Current(call, state);
    if (!monster || !MoveTo(call, state, Feet(*monster))) return false;
    monster->pev->velocity = g_vecZero;
    state->control->position.motion.moveType = std::min(0, state->control->position.motion.maxMoveType);
    return true;
}
bool CCSOLZombiBossBehavior::SetSequence(CSOLMonsterSpawnCall& call, const StatePtr& state, int sequence, bool resetFrame)
{
    // 11383350(host, sequence, resetFrame).
    auto* monster = Current(call, state);
    if (!monster) return false;
    struct Context { CCSOLZombiBossBehavior* owner; CSOLMonsterSpawnCall* call; StatePtr state; } context{this, &call, state};
    const bool set = monster->Animation().SetSequenceGuarded(*monster, sequence, resetFrame, [](void* value)
        {
            const auto& c = *static_cast<Context*>(value);
            return CSOL_ResetMonsterSequenceInfo(*c.call, [](const void* value)
            { const auto& c = *static_cast<const Context*>(value); return c.owner->Current(*c.call, c.state) != nullptr; }, &c);
        }, &context);
    return Step(call, state, set, "Boss sequence change failed");
}

bool CCSOLZombiBossBehavior::Shake(CSOLMonsterSpawnCall& call, const StatePtr& state,
    float amplitude, float frequency, float duration)
{
    // 11532710(origin, amplitude, frequency, duration): every valid client
    // with FL_ONGROUND (no distance test) gets MSG_ONE ScreenShake.
    const auto clamp = [](float value)
    {
        int result = static_cast<int>(value);
        if (result < 0) result = 0;
        if (result > 0xffff) result = 0xffff;
        return result;
    };
    const int durationShort = clamp(duration * 4096.0f);
    const int frequencyShort = clamp(frequency * 256.0f);
    if (!gpGlobals || gmsgShake <= 0) return Step(call, state, false, "Boss shake message is unavailable");
    for (int slot = 1; slot <= gpGlobals->maxClients && slot <= 32; ++slot)
    {
        auto* edict = INDEXENT(slot);
        if (!Current(call, state)) return false;
        if (!edict || edict->free || !edict->pvPrivateData) continue;
        if (!(edict->v.flags & FL_ONGROUND) || amplitude == 0.0f) continue;
        MESSAGE_BEGIN(MSG_ONE, gmsgShake, nullptr, edict);
        WRITE_SHORT(clamp(amplitude * 4096.0f));
        WRITE_SHORT(durationShort);
        WRITE_SHORT(frequencyShort);
        MESSAGE_END();
        if (!Current(call, state)) return false;
    }
    return true;
}

bool CCSOLZombiBossBehavior::Dust(CSOLMonsterSpawnCall& call, const StatePtr& state, const Vector& origin,
    const Vector& size, const Vector& velocity, int random, int model, int flags, int count, float life)
{
    // 113E7810: MSG_PVS TE_BREAKMODEL with the caller's model global.
    if (model <= 0) return Step(call, state, false, "Boss dust model is not precached");
    MESSAGE_BEGIN(MSG_PVS, SVC_TEMPENTITY, origin);
    WRITE_BYTE(TE_BREAKMODEL);
    WRITE_COORD(origin.x); WRITE_COORD(origin.y); WRITE_COORD(origin.z);
    WRITE_COORD(size.x); WRITE_COORD(size.y); WRITE_COORD(size.z);
    WRITE_COORD(velocity.x); WRITE_COORD(velocity.y); WRITE_COORD(velocity.z);
    WRITE_BYTE(random);
    WRITE_SHORT(model);
    WRITE_BYTE(count);
    WRITE_BYTE(static_cast<int>(life * 10.0f));
    WRITE_BYTE(flags);
    MESSAGE_END();
    return Current(call, state) != nullptr;
}

bool CCSOLZombiBossBehavior::ResetSkillMotion(CSOLMonsterSpawnCall& call, const StatePtr& state)
{
    // 11399B00: v78 Stop, destination.x = -99999, +2AC..+2BC = 0.
    if (!Stop(call, state)) return false;
    auto& control = *state->control;
    control.position.destination.x = -99999.0f;
    control.position.motion.velocity = Vector2D(0, 0);
    control.deltaX = control.deltaY = control.motionRemainder = 0;
    return Current(call, state) != nullptr;
}

bool CCSOLZombiBossBehavior::FindPath(CSOLMonsterSpawnCall& call, const StatePtr& state)
{
    auto& control = *state->control;
    if (!control.path.Elapsed(gpGlobals->time)) return true;
    Start(control.path, 0.6f);
    auto* target = control.target.Get<CBaseEntity>();
    if (!target) return true;
    const bool player = target->IsPlayer() != FALSE;
    auto* monster = Current(call, state);
    if (!monster) return false;
    target = control.target.Get<CBaseEntity>();
    if (!target) return true;
    Vector goal = target->pev->origin;
    if (player && monster->pev->maxspeed >= 300 && monster->HostState().activeSkill != 1)
    {
        const float scale = (monster->pev->maxspeed - 300) * std::bit_cast<float>(std::uint32_t{0x3c360b61});
        goal += target->pev->velocity * (scale * 0.2f + 0.3f);
    }
    return MoveTo(call, state, goal);
}
bool CCSOLZombiBossBehavior::Effects(CSOLMonsterSpawnCall& call, const StatePtr& state,
    const std::shared_ptr<CCSOLScenarioRuntime>& runtime)
{
    // v1B8 113E8300: row and now > +1DFC, then effect clock = 99999 before
    // the byte switch 113E8704/113E86F0 (0,1,2 and 0xA6; others return).
    auto& control = *state->control;
    if (!control.row || !control.effect.Elapsed(gpGlobals->time)) return true;
    Start(control.effect, 99999);
    const auto row = m_skills->Table().rows[*control.row];
    auto* monster = Current(call, state);
    if (!monster) return false;
    switch (row.type)
    {
    case 0:
    {
        // 113E8390: 113E8A30(feet-118.11-36, feet+height+36, origin,
        // radio sprite word 122BBD6C, drop chance 50, suppress 0).
        const auto* appearance = csol::scenario::FindMonsterAppearance(monster->Type()->appearance);
        if (!Step(call, state, appearance != nullptr, "ZombiBoss shockwave appearance is unavailable")) return false;
        const float feet = monster->pev->origin.z + appearance->feetZ;
        const float minimum = (feet - 118.11000061035156f) - 36.0f;
        const float maximum = (feet + row.damageHeight) + 36.0f;
        // MP 11551CBF stores PRECACHE_MODEL("sprites/radio.spr"); ReGameDLL
        // W_Precache stores the same model in g_sModelIndexRadio.
        return Step(call, state, CSOL_BossCylinder(runtime, call, row, minimum, maximum,
            g_sModelIndexRadio, 50, false, state->error), "ZombiBoss shockwave failed");
    }
    case 1:
        // 113E83BF: 113E6670(0,0,0,0.0f,0,-1.0f), identical to Oberon type3/4.
        return Step(call, state, CSOL_OberonSector(runtime, call, row, state->error),
            "ZombiBoss forward attack failed");
    case 2:
    {
        // 113E83EE: pev.velocity += +1E28..+1E30 (stored by begin), then
        // movement +1D80 = 1s, contact +1E10 = 1s and damage +1E1C = row+10.
        if (!Step(call, state, std::isfinite(control.launchVelocity.x) && std::isfinite(control.launchVelocity.y) &&
            std::isfinite(control.launchVelocity.z), "ZombiBoss rush velocity is not finite")) return false;
        monster->pev->velocity.x = control.launchVelocity.x + monster->pev->velocity.x;
        monster->pev->velocity.y = control.launchVelocity.y + monster->pev->velocity.y;
        monster->pev->velocity.z = control.launchVelocity.z + monster->pev->velocity.z;
        Start(control.movement, 1.0f);
        Start(control.contact, 1.0f);
        control.contactDamage = row.damage;
        return true;
    }
    case 0xA6:
        return Step(call, state, false, "ZombiBoss effect branch 0xA6 is not implemented");
    default:
        return true;
    }
}
bool CCSOLZombiBossBehavior::UpdatePosition(CSOLMonsterSpawnCall& call, const StatePtr& state,
    CCSOLOrdinaryMonsterServices& ordinary)
{
    const auto services = m_services.lock();
    const auto runtime = services ? services->Runtime() : nullptr;
    auto* monster = Current(call, state);
    if (!runtime || !monster) return false;
    auto& control = *state->control;
    if (control.movement.Elapsed(gpGlobals->time))
    {
        const auto* appearance = csol::scenario::FindMonsterAppearance(monster->Type()->appearance);
        const auto navigation = state->navigation;
        if (!appearance || navigation->World().Generation() != control.position.worldGeneration) return false;
        // Neighbor avoidance reads +1DB8 (113F227A). CZombiBossImprov paths
        // never write it after the ctor's -1; this timer stays expired too.
        const auto result = CSOL_UpdateOrdinaryMonsterPosition(call, navigation->World(), ordinary.Occupancy(),
            *appearance, control.position, FrameInterval, monster->HostState().moveAfter,
            control.avoidance.deadline, navigation->ClimberLadders());
        monster = Current(call, state);
        if (!monster || result == CSOLMonsterPositionResult::Cancelled) return false;
        if (result == CSOLMonsterPositionResult::Failed) return false;
        if (result == CSOLMonsterPositionResult::NavigationExpired) monster->HostState().navigationExpired = true;
        // COberonImprov 113D7690 adds a transformed maxspeed write here;
        // the shared F4 113F1CE0 has no such tail (derived classes may).
        if (!PositionTail(call, state)) return false;
    }
    // v140 113EA440 acts only for SK row type 0xA6, which CZombiBossImprov
    // begin rejects as unimplemented. No landing check (that is Oberon v140).
    return PhaseStep(call, state);
}
bool CCSOLZombiBossBehavior::UpdateBehavior(CSOLMonsterSpawnCall& call, const StatePtr& state,
    CCSOLOrdinaryMonsterServices& ordinary)
{
    auto* monster = Current(call, state);
    if (!monster || monster->pev->deadflag == DEAD_DEAD || cv_hostage_stop.value > 0) return monster != nullptr;
    const auto services = m_services.lock();
    const auto runtime = services ? services->Runtime() : nullptr;
    if (!runtime || !runtime->gameplay) return false;
    if (ordinary.LogicStopped()) return Current(call, state) != nullptr;
    auto& control = *state->control;
    control.deltaX = monster->pev->origin.x - state->previousOrigin.x;
    control.deltaY = monster->pev->origin.y - state->previousOrigin.y;
    state->previousOrigin = monster->pev->origin;
    if (control.clocks.target.Elapsed(gpGlobals->time))
    {
        state->jitter = float(std::rand() % 30) * FrameInterval;
        Start(control.clocks.target, 3.0f + state->jitter);
        if (!SelectTarget(call, state, ordinary)) return false;
    }
    if (control.clocks.selection.Elapsed(gpGlobals->time))
    {
        Start(control.clocks.selection, 2);
        Start(control.clocks.end, 99999);
        const auto allowed = [](const void* owner, const csol::scenario::BossSkillRow& row)
        { return static_cast<const CCSOLZombiBossBehavior*>(owner)->SkillRowAllowed(row); };
        if (!Step(call, state, m_control->Select(call, state->error, allowed, this),
            "ZombiBoss skill selection failed") || !AfterSelection(call, state)) return false;
    }
    if (state->interrupt && !Step(call, state, InterruptSkill(call, state),
        "ZombiBoss interruption failed")) return false;
    const auto begin = BeginSkill(call, state); // v1B4
    if (begin == CSOLBossBeginResult::Cancelled) return false;
    if (!Step(call, state, begin != CSOLBossBeginResult::Failed, "ZombiBoss skill begin failed") ||
        !SkillEffects(call, state, runtime) ||
        !FinishSkill(call, state) ||
        !FindPath(call, state)) return false;
    monster = Current(call, state);
    if (!monster) return false;
    if (Square3(control.position.destination - Feet(*monster)) < 400.0f) return Stop(call, state);
    control.position.motion.moveType = control.position.motion.maxMoveType;
    if (!Locomotion(call, state)) return false;
    const bool alive = Current(call, state)->IsAlive() != FALSE;
    monster = Current(call, state);
    if (!monster) return false;
    if (alive && gpGlobals->time > control.solidAfter) monster->pev->solid = SOLID_SLIDEBOX;
    return true;
}
CSOLBossBeginResult CCSOLZombiBossBehavior::BeginSkill(CSOLMonsterSpawnCall& call, const StatePtr& state)
{
    return m_control->TryBegin(call, state->error); // 113E4A40
}
bool CCSOLZombiBossBehavior::FinishSkill(CSOLMonsterSpawnCall& call, const StatePtr& state)
{
    return Step(call, state, m_control->Finish(call, state->error), "ZombiBoss skill finish failed");
}
bool CCSOLZombiBossBehavior::Locomotion(CSOLMonsterSpawnCall& call, const StatePtr& state)
{
    auto* monster = Current(call, state);
    if (!monster) return false;
    auto& control = *state->control;
    struct Reset { CCSOLZombiBossBehavior* owner; CSOLMonsterSpawnCall* call; StatePtr state; } reset{this, &call, state};
    const bool animated = monster->Animation().UpdateLocomotionGuarded(*monster, control.spawn->sequences,
        control.spawn->skill, control.deltaX, control.deltaY, gpGlobals->time,
        control.position.motion.climbSequence, [](void* value)
        {
            const auto& c = *static_cast<Reset*>(value);
            return CSOL_ResetMonsterSequenceInfo(*c.call, [](const void* value)
            { const auto& c = *static_cast<const Reset*>(value); return c.owner->Current(*c.call, c.state) != nullptr; }, &c);
        }, &reset);
    if (!Step(call, state, animated, "ZombiBoss locomotion animation failed")) return false;
    return true;
}
bool CCSOLZombiBossBehavior::ResolveHitDamage(CSOLMonsterDamageCall& call, int weapon,
    csol::scenario::ConfigError& error)
{ return CSOL_ResolveOberonHitDamage(call, weapon, error); }
bool CCSOLZombiBossBehavior::DamageFlinch(CSOLMonsterSpawnCall& call, csol::scenario::ConfigError& error)
{
    // The common flinch caller excludes health-summary appearances and type
    // IDs above 29999. A CZombiBossImprov reaching here is a gate defect.
    if (Current(call, m_state)) error.message = "ZombiBoss must be excluded by the original normal flinch gate";
    return false;
}


bool CCSOLZombiBossBehavior::ValidateTarget(CSOLMonsterSpawnCall& call, const StatePtr& state,
    CCSOLOrdinaryMonsterServices& services)
{
    auto* target = state->control->target.Get<CBaseEntity>();
    if (!target) return true;
    const bool player = target->IsPlayer() != FALSE;
    if (!Current(call, state)) return false;
    target = state->control->target.Get<CBaseEntity>();
    if (!target) return true;
    bool excluded{};
    if (player)
    {
        // Capture flags before the feature callback, matching the original.
        const bool dormant = static_cast<std::uint32_t>(target->pev->flags) == 0x80000000u;
        if (!Step(call, state, services.PlayerTargetExcluded(call, state->control->target,
            excluded, state->error), "ZombiBoss player target feature query failed")) return false;
        excluded = excluded || dormant;
    }
    else excluded = (target->pev->effects & EF_NODRAW) != 0;
    if (excluded)
    {
        state->control->target = nullptr;
        state->distantTarget = nullptr; // shared v144 113EEEA0
    }
    return true;
}


bool CCSOLZombiBossBehavior::SelectTarget(CSOLMonsterSpawnCall& call, const StatePtr& state,
    CCSOLOrdinaryMonsterServices& services)
{
    if (!gpGlobals || gpGlobals->maxClients < 0 || gpGlobals->maxClients > 32 ||
        !g_engfuncs.pfnPEntityOfEntIndex || !g_engfuncs.pfnRandomLong ||
        !g_engfuncs.pfnFindEntityByString || !g_engfuncs.pfnTraceLine)
        return Step(call, state, false, "ZombiBoss target engine services are unavailable");
    std::array<EHANDLE, 32> candidates, nearby;
    std::size_t count{}, closeCount{};
    float closestDistance = 9000000.0f;
    EHANDLE closest;
    const int clientCount = gpGlobals->maxClients;
    for (int index = 1; index <= clientCount; ++index)
    {
        auto* edict = INDEXENT(index);
        auto* monster = Current(call, state);
        if (!monster) return false;
        if (!edict || edict->free) continue;
        auto* player = dynamic_cast<CBasePlayer*>(CBaseEntity::Instance(edict));
        if (!player || static_cast<int>(player->m_iTeam) == monster->pev->team ||
            static_cast<std::uint32_t>(player->pev->flags) == 0x80000000u) continue;
        EHANDLE handle(player);
        const bool alive = player->IsAlive() != FALSE;
        if (!Current(call, state)) return false;
        if (!alive || !handle.Get<CBaseEntity>()) continue;
        bool excluded{};
        if (!Step(call, state, services.PlayerTargetExcluded(call, handle, excluded, state->error),
            "ZombiBoss candidate feature query failed")) return false;
        if (excluded) continue;
        auto* candidate = handle.Get<CBaseEntity>();
        monster = Current(call, state);
        if (!monster) return false;
        if (!candidate) continue;
        const float squared = Square3(monster->pev->origin - candidate->pev->origin);
        if (!std::isfinite(squared))
            return Step(call, state, false, "ZombiBoss target position is not finite");
        candidates[count++] = handle;
        if (squared < closestDistance) { closestDistance = squared; closest = handle; }
        if (squared < 55799.88671875f) nearby[closeCount++] = handle;
    }
    // The engine RNG stream is separate from the CRT stream below. This
    // check happens even when the player candidate list is empty.
    const auto roll = RANDOM_LONG(0, 100);
    if (!Current(call, state)) return false;
    if (roll <= 15)
    {
        auto* follower = UTIL_FindEntityByClassname(nullptr, "zs_follower");
        if (!Current(call, state)) return false;
        if (follower && UTIL_IsValidEntity(follower->edict()))
        {
            EHANDLE handle(follower);
            const bool alive = follower->IsAlive() != FALSE;
            auto* monster = Current(call, state);
            if (!monster) return false;
            follower = handle.Get<CBaseEntity>();
            if (alive && follower)
            {
                const Vector start = monster->pev->origin, end = follower->pev->origin;
                TraceResult trace{};
                UTIL_TraceLine(start, end, dont_ignore_monsters, monster->edict(), &trace);
                if (!Current(call, state)) return false;
                // MP 113ECCFC takes the follower branch for a non-unit
                // fraction (including unordered), not a clear trace.
                if (trace.flFraction != 1.0f && handle.Get<CBaseEntity>())
                { state->control->target = handle; return true; }
            }
        }
    }
    if (count && static_cast<double>(closestDistance) > 619998.73046875)
    {
        // EHANDLE replaces the original raw cache; a removed cached edict
        // cannot become a dangling pointer or refer to a new occupant.
        if (!state->distantTarget.Get<CBaseEntity>())
            state->distantTarget = candidates[static_cast<std::size_t>(std::rand()) % count];
        state->control->target = state->distantTarget;
        return true;
    }
    state->distantTarget = nullptr;
    if (closestDistance > 6199.9873046875f && closeCount >= 3)
    {
        state->control->target = nearby[static_cast<std::size_t>(std::rand()) % closeCount];
        return true;
    }
    auto* monster = Current(call, state);
    if (!monster) return false;
    const auto policy = monster->HostState().targetPolicy;
    const auto type = monster->TypeId();
    auto* previous = state->control->target.Get<CBaseEntity>();
    if (previous && (policy == 100 || (policy == 200 && (type < 500 || type > 29999))))
    {
        const EHANDLE handle(previous);
        bool eligible = true;
        if (policy == 200)
        {
            eligible = previous->IsPlayer() != FALSE;
            if (!Current(call, state)) return false;
            previous = handle.Get<CBaseEntity>();
        }
        if (previous && eligible)
        {
            const bool alive = previous->IsAlive() != FALSE;
            if (!Current(call, state)) return false;
            previous = handle.Get<CBaseEntity>();
            if (alive && previous)
            {
                if (policy == 200)
                {
                    const bool stillPlayer = previous->IsPlayer() != FALSE;
                    if (!Current(call, state)) return false;
                    previous = handle.Get<CBaseEntity>();
                    if (!previous) { state->control->target = nullptr; return true; }
                    if (stillPlayer && previous->pev->rendermode == kRenderTransAlpha && previous->pev->renderamt < 1.0f)
                        state->control->target = nullptr;
                }
                return true;
            }
        }
    }
    state->control->target = closest;
    return true;
}


bool CCSOLZombiBossBehavior::UpdateStatusTick(CSOLMonsterSpawnCall& call, bool& elapsed)
{
    elapsed = false;
    const auto provider = m_services.lock();
    auto services = provider ? provider->Ordinary() : nullptr;
    if (!services || !services->OwnerCurrent()) return false;
    auto state = m_state;
    auto* monster = Current(call, state);
    if (!monster || !gpGlobals) return false;
    auto& status = monster->HostState();
    if (!(gpGlobals->time >= status.statusUpdateAt)) return true;
    elapsed = true;
    status.statusUpdateAt = gpGlobals->time + 1.0f;
    if (monster->pev->health > 0 && status.damageScaleCount != 0)
    {
        status.damageScaleCount = std::bit_cast<std::int32_t>(
            static_cast<std::uint32_t>(status.damageScaleCount) - 1u);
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


bool CCSOLZombiBossBehavior::UpdateAmbientAndEffects(CSOLMonsterSpawnCall& call,
    const StatePtr& state, CCSOLOrdinaryMonsterServices& services)
{
    #pragma clang fp contract(off)
    auto* monster = Current(call, state);
    if (!monster || !gpGlobals) return false;
    const auto* appearance = csol::scenario::FindMonsterAppearance(monster->Type()->appearance);
    if (!Step(call, state, appearance != nullptr, "ZombiBoss ambient appearance is unavailable")) return false;
    if (!appearance->ambientSound.empty() && gpGlobals->time > state->control->spawn->ambientAt)
    {
        if (!Step(call, state, g_engfuncs.pfnEmitSound != nullptr, "ZombiBoss ambient sound service is unavailable"))
            return false;
        state->control->spawn->ambientAt = (gpGlobals->time + 7.0f) + static_cast<float>(std::rand() % 15);
        EMIT_SOUND_DYN(monster->edict(), CHAN_BODY, appearance->ambientSound.data(),
            1.0f, ATTN_NORM, 0, PITCH_NORM);
        if (!Current(call, state)) return false;
    }
    bool elapsed{};
    if (!Step(call, state, UpdateStatusTick(call, elapsed), "ZombiBoss status update failed")) return false;
    struct Capture { CCSOLZombiBossBehavior* owner; CSOLMonsterSpawnCall& call; StatePtr state; };
    const Capture capture{this, call, state};
    const CSOLMonsterEffectGuard guard{[](const void* value)
    {
        const auto& scope = *static_cast<const Capture*>(value);
        return scope.owner->Current(scope.call, scope.state);
    }, &capture};
    monster = Current(call, state);
    if (!monster) return false;
    auto effects = monster->DamageEffects();
    if (!Step(call, state, effects != nullptr, "ZombiBoss damage effects are unavailable")) return false;
    if (elapsed && !Step(call, state, effects->Tick(call, guard, state->error), "ZombiBoss DOT update failed"))
        return false;
    return Step(call, state, CSOL_UpdateMonsterGait(call, state->error, [](const void* value)
    {
        const auto& scope = *static_cast<const Capture*>(value);
        return scope.owner->Current(scope.call, scope.state) != nullptr;
    }, &capture), "ZombiBoss gait update failed");
}


BOOL CCSOLZombiBossBehavior::TakeDamage(CCSOLScenarioMonster& monster,
    entvars_t* inflictor, entvars_t* attacker, float damage, int damageType)
{
    return TakeDamageWithContext(monster, inflictor, attacker, damage, damageType, {});
}


BOOL CCSOLZombiBossBehavior::TakeDamageWithContext(CCSOLScenarioMonster& monster,
    entvars_t* inflictor, entvars_t* attacker, float damage, int damageType,
    const CSOLMonsterDeathContext& damageContext)
{
    const auto provider = m_services.lock();
    auto services = provider ? provider->Ordinary() : nullptr;
    auto state = m_state;
    if (!services || !services->OwnerCurrent() || !state) return FALSE;
    CSOLMonsterSpawnCall call(services->Map(), services->Pool(), services->Deaths(), monster, this, services);
    if (!Current(call, state)) return FALSE;
    auto owner = m_damage;
    if (!owner)
    {
        if (state->error.message.empty()) state->error.message = "ZombiBoss damage owner is not installed";
        return FALSE;
    }
    struct DamageContext { CCSOLZombiBossBehavior* owner; CSOLMonsterSpawnCall* call; StatePtr state; };
    const DamageContext context{this, &call, state};
    return owner->Apply(call, inflictor, attacker, damage, damageType, state->error,
        [](const void* pointer)
        {
            const auto& context = *static_cast<const DamageContext*>(pointer);
            return context.owner->Current(*context.call, context.state) != nullptr;
        }, &context, damageContext);
}


void CCSOLZombiBossBehavior::Killed(CCSOLScenarioMonster& monster, entvars_t* attacker, int)
{
    const auto provider = m_services.lock();
    auto services = provider ? provider->Ordinary() : nullptr;
    auto state = m_state;
    if (!services || !services->OwnerCurrent() || !state) return;
    CSOLMonsterSpawnCall call(services->Map(), services->Pool(), services->Deaths(), monster, this, services);
    if (!Current(call, state)) return;
    CSOLMonsterDeathArguments arguments;
    arguments.combatDeath = true;
    if (attacker) arguments.attacker = CBaseEntity::Instance(attacker);
    services->Deaths().Request(monster, arguments);
}


CSOLMonsterDeathParameters CCSOLZombiBossBehavior::DeathParameters() const
{
    if (!m_state || !m_state->control->spawn) return {};
    return {m_state->control->spawn->attributes.bonusMoney, m_state->control->spawn->skill, m_state->control->spawn->shortDeath};
}


bool CCSOLZombiBossBehavior::BeforeDeath(CSOLMonsterDeathCall& call, csol::scenario::ConfigError& error)
{
    const auto provider = m_services.lock();
    auto services = provider ? provider->Ordinary() : nullptr;
    if (!services || !services->OwnerCurrent()) return false;
    auto* monster = call.Current();
    if (!monster) return false;
    return !(monster->HostState().frozenRemaining > 0) || services->FrozenDeath(call, error);
}


bool CCSOLZombiBossBehavior::AdjustDeathDuration(CSOLMonsterDeathCall& call,
    float&, csol::scenario::ConfigError&)
{
    const auto provider = m_services.lock();
    auto services = provider ? provider->Ordinary() : nullptr;
    if (!services || !services->OwnerCurrent()) return false;
    return call.Current() != nullptr; // Ordinary override returns the input unchanged.
}


bool CCSOLZombiBossBehavior::PostDeath(CSOLMonsterDeathCall& call, csol::scenario::ConfigError&)
{
    const auto provider = m_services.lock();
    auto services = provider ? provider->Ordinary() : nullptr;
    if (!services || !services->OwnerCurrent()) return false;
    return call.Current() != nullptr;
}

bool CCSOLZombiBossBehavior::SelectDeathSequence(CSOLMonsterDeathCall& call,
    int& sequence, csol::scenario::ConfigError& error)
{
    const auto services = m_services.lock();
    const auto state = m_state;
    auto* monster = call.Current();
    if (!services || !services->OwnerCurrent() || !state || !monster || monster->Behavior() != this) return false;
    if (!g_engfuncs.pfnGetModelPtr)
    { error.message = "ZombiBoss death model query is unavailable"; return false; }
    void* model = GET_MODEL_PTR(monster->edict());
    if (!services->OwnerCurrent() || m_state != state || call.Current() != monster) return false;
    sequence = ::LookupSequence(model, DeathSequenceName());
    if (sequence == -1 && DeathSequenceFallback())
        sequence = state->control->spawn->sequences[csol::scenario::MonsterSequence::Gutshot];
    return true;
}


void CCSOLZombiBossBehavior::Think(CCSOLScenarioMonster& entity)
{
    const auto provider = m_services.lock();
    auto services = provider ? provider->Ordinary() : nullptr;
    auto state = m_state;
    if (!services || !services->OwnerCurrent() || !state || state->thinking || !state->error.message.empty() || !gpGlobals) return;
    CSOLMonsterSpawnCall call(services->Map(), services->Pool(), services->Deaths(), entity, this, services);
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
                struct ResetContext { CCSOLZombiBossBehavior* owner; CSOLMonsterSpawnCall* call; StatePtr state; };
                ResetContext context{this, &call, state};
                const bool reset = CSOL_ResetMonsterSequenceInfo(call, [](const void* pointer)
                {
                    const auto& context = *static_cast<const ResetContext*>(pointer);
                    return context.owner->Current(*context.call, context.state) != nullptr;
                }, &context);
                if (!Step(call, state, reset, "ZombiBoss thaw sequence reset failed")) return;
            }
        }
        if (gpGlobals->time > state->control->spawn->animationAt)
        {
            monster = Current(call, state);
            if (monster->HostState().frozenRemaining > 0) monster->pev->framerate = 0;
            else monster->StudioFrameAdvance(0);
            // CSO and the stock SDK both use a fixed .1 event window, even
            // while frozen. CMonster's default event handler is empty.
            struct EventContext { CCSOLZombiBossBehavior* owner; CSOLMonsterSpawnCall* call; StatePtr state; };
            EventContext context{this, &call, state};
            const bool dispatched = CSOL_DispatchMonsterAnimationEvents(call, [](const void* pointer)
            {
                const auto& context = *static_cast<const EventContext*>(pointer);
                return context.owner->Current(*context.call, context.state) != nullptr;
            }, &context);
            if (!Step(call, state, dispatched,
                "ZombiBoss animation events failed")) return;
            state->control->spawn->animationAt = gpGlobals->time + FrameInterval;
        }
        monster = Current(call, state);
        if (!monster) return;
        if (monster->HostState().frozenRemaining <= 0)
        {
            const auto behavior = services->Deaths().BeginBehavior(*monster);
            if (!Step(call, state, behavior.has_value(), "ZombiBoss behavior death scope failed")) return;
            bool moved = true;
            bool cancelled = false;
            try
            {
                if (monster->pev->deadflag != DEAD_DEAD)
                    moved = UpdatePosition(call, state, *services);
                cancelled = Current(call, state) == nullptr;
            }
            catch (...)
            {
                if (Current(call, state)) state->error.message = "ZombiBoss position callback threw";
                moved = false;
            }
            const bool ended = services->Deaths().EndBehavior(*behavior);
            if (cancelled) return;
            if (!Step(call, state, ended && moved, "ZombiBoss position update failed")) return;
        }
        if (state->control->spawn->updateAt > gpGlobals->time) return;
        state->control->spawn->updateAt = gpGlobals->time + 0.1f;
        monster = Current(call, state);
        if (!monster) return;
        if (monster->HostState().frozenRemaining <= 0 && !UpdateBehavior(call, state, *services)) return;
        UpdateAmbientAndEffects(call, state, *services);
    }
    catch (...)
    {
        if (Current(call, state)) state->error.message = "ZombiBoss Think callback threw";
    }
}


void CCSOLZombiBossBehavior::Touch(CCSOLScenarioMonster& entity, CBaseEntity* other)
{
    #pragma clang fp contract(off)
    // vE0 113E7910, reached from CMonster vEC 11387890 before its components.
    const auto provider = m_services.lock();
    auto services = provider ? provider->Ordinary() : nullptr;
    auto state = m_state;
    if (!other || !services || !services->OwnerCurrent() || !state || !gpGlobals ||
        !state->error.message.empty()) return;
    CSOLMonsterSpawnCall call(services->Map(), services->Pool(), services->Deaths(), entity, this, services);
    const EHANDLE target(other);
    const auto current = [&]() -> CCSOLScenarioMonster*
    {
        auto* monster = Current(call, state);
        return monster && target.Get<CBaseEntity>() ? monster : nullptr;
    };
    auto* monster = current();
    if (!monster) return;
    // 11380720(other, false, false): Boss (skill>=1000) and event (class>149)
    // rows are immune; a Golden member returns without dying because the
    // second argument is false. Otherwise 107F2130 requests a sounded death.
    const auto crush = [&]() -> bool
    {
        auto* victim = dynamic_cast<CCSOLScenarioMonster*>(target.Get<CBaseEntity>());
        if (!victim || victim == current() || victim->pev->deadflag == DEAD_DEAD ||
            victim->Pool() != &services->Pool() || !victim->Pool()->Borrowed(*victim)) return true;
        const auto* type = victim->Type();
        if (type && (type->skill >= 1000 || type->eventClass > 149)) return true;
        const auto runtime = provider->Runtime();
        if (!runtime || !runtime->gameplay) return false;
        // Host adaptation: rules+1384 membership is the factory lease's
        // active Golden replacement (released by the common death tail).
        if (const auto* spawn = runtime->gameplay->Factory().State(*victim); spawn && spawn->goldenType) return true;
        CSOLMonsterDeathArguments arguments;
        const auto result = services->Deaths().Request(*victim, arguments);
        if (result == CSOLDeathRequestResult::Failed && current())
        { state->error.message = "ZombiBoss contact death request failed"; return false; }
        return true;
    };
    try
    {
        const bool player = other->IsPlayer() != FALSE;
        if (!current()) return;
        bool classified17{};
        if (!player)
        {
            classified17 = target.Get<CBaseEntity>()->Classify() == 17;
            if (!current()) return;
        }
        if (player || classified17)
        {
            const auto* appearance = csol::scenario::FindMonsterAppearance(monster->Type()->appearance);
            if (!appearance) { state->error.message = "ZombiBoss Touch appearance is unavailable"; return; }
            monster = current();
            if (!monster) return;
            other = target.Get<CBaseEntity>();
            const float feet = monster->pev->origin.z + appearance->feetZ; // v84 + 8
            if (csol::scenario::zombi_boss::StandsOn(feet, other->pev->origin.z, other->pev->maxs.z))
            {
                const bool nowPlayer = other->IsPlayer() != FALSE;
                monster = current();
                if (!monster) return;
                if (nowPlayer)
                {
                    // 113E7984: 1072D580(host pev, host pev, 99999.0, bits 0).
                    target.Get<CBaseEntity>()->TakeDamage(monster->pev, monster->pev, 99999.0f, 0);
                    if (!current()) return;
                }
                else if (!crush()) return;
            }
            else
            {
                const int classification = other->Classify();
                monster = current();
                if (!monster) return;
                // 113E79AB: COMISS/JB proceeds only for now >= +1DD0.
                if (classification == 17 && gpGlobals->time >= monster->Animation().LockedUntil() && !crush())
                    return;
            }
            monster = current();
            if (!monster) return;
            monster->pev->flags &= ~FL_ONGROUND; // 113E79C7 clears host 0x200
        }
        // 113E79D1: only while an SK row is active (+1328).
        auto& control = *state->control;
        if (!control.row) return;
        // Non-player, non-Classify17 contact continues only for classname
        // "zsht_resource" (shelter mode); that target is not reconstructed.
        if (!player && !classified17) return;
        if (gpGlobals->time > control.contact.deadline) return; // COMISS/JA
        // 113E7A37 keeps the row pointer before the damage callback.
        const auto rowIndex = *control.row;
        const bool nowPlayer = target.Get<CBaseEntity>()->IsPlayer() != FALSE;
        monster = current();
        if (!monster) return;
        if (nowPlayer)
        {
            auto* receiver = dynamic_cast<CBasePlayer*>(target.Get<CBaseEntity>());
            if (receiver && static_cast<int>(receiver->m_iTeam) != monster->pev->team)
            {
                // 113E7A66: 1072D580(host pev, host pev, +1E1C, DMG_BULLET).
                receiver->TakeDamage(monster->pev, monster->pev, control.contactDamage, DMG_BULLET);
                monster = current();
                if (!monster) return;
            }
        }
        const auto& row = m_skills->Table().rows[rowIndex];
        if (row.type != 2) return;
        const auto& facing = control.position.motion.facingDirection; // +1D10/+1D14
        const auto kick = csol::scenario::zombi_boss::ContactKick(facing.x, facing.y, row.kickSide, row.kickUp);
        if (!Step(call, state, services->ApplyContactImpulse(call, target, Vector(kick[0], kick[1], kick[2]),
            state->error), "ZombiBoss contact impulse failed")) return;
        monster = current();
        if (!monster) return;
        // 113E7AAE: re-read +1D10/+1D14 after 114ECF00, then host XY = rushPower * facing.
        monster->pev->velocity.x = row.rushPower * control.position.motion.facingDirection.x;
        monster->pev->velocity.y = control.position.motion.facingDirection.y * row.rushPower;
    }
    catch (...)
    {
        if (Current(call, state)) state->error.message = "ZombiBoss Touch callback threw";
    }
}
