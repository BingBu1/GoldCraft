// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "scenario_angra.h"
#include "../core/scenario_runtime.h"
#include "../core/scenario_session.h"
#include "../core/scenario_death_owner.h"
#include "../core/scenario_death_requests.h"
#include "../core/scenario_death_services.h"
#include "../core/game_rules_gate.h"
#include "../monsters/scenario_monster_damage.h"
#include "../monsters/scenario_monster_services.h"

#include <cmath>
#include <cstring>

#pragma clang fp contract(off)
namespace angra = csol::scenario::angra;
namespace
{
using Timer = csol::scenario::BossSkillTimer;
void Start(Timer& t, float seconds) { t.Start(seconds, gpGlobals->time); }
void Expire(Timer& t) { t.deadline = t.startedAt = -1.0f; }
void Hold(CSOLBossControlState& c, float end, float selection)
{
    Start(c.clocks.end, end);
    Start(c.clocks.selection, selection);
}
void Face(CSOLBossControlState& c, const Vector& goal)
{
    c.position.faceRequested = true;
    c.position.faceGoal = goal;
}
}

LINK_ENTITY_TO_CLASS(angra_detect, CCSOLAngraDetect, CCSEntity)

void CCSOLAngraDetect::Spawn()
{
    CSOLScenarioSdkScope scope;
    if (scope.Current() && scope.Scenario()) SetUse(&CCSOLAngraDetect::Detect);
}

void CCSOLAngraDetect::Detect(CBaseEntity*, CBaseEntity* caller, USE_TYPE, float)
{
    if (!caller || !caller->pev->targetname) return;
    auto* monster = dynamic_cast<CCSOLScenarioMonster*>(boss.Get<CBaseEntity>());
    if (!monster || !monster->Pool() || !monster->Pool()->Borrowed(*monster) ||
        lease != monster->Pool()->Lease(*monster)) return;
    auto behavior = std::dynamic_pointer_cast<CCSOLAngraBehavior>(monster->RetainBehavior());
    if (!behavior) return;
    const char* name = STRING(caller->pev->targetname);
    if (!std::strcmp(name, "boss_button1")) behavior->Press(*monster, lease, 1);
    else if (!std::strcmp(name, "boss_button2")) behavior->Press(*monster, lease, 2);
}

CCSOLAngraBehavior::CCSOLAngraBehavior(std::shared_ptr<CCSOLZombiBossServices> services,
    std::shared_ptr<CCSOLOrdinaryMonsterDamage> damage, std::shared_ptr<csol::scenario::BossSkills> skills,
    std::shared_ptr<CCSOLSessionTentacleEffects> effects, const CSOLTeddyTentacleResources& tentacles)
    : CCSOLZombiBossBehavior(std::move(services), std::move(damage), std::move(skills)),
      m_effects(std::move(effects)), m_tentacles(tentacles) {}

const CCSOLAngraBehavior::Row* CCSOLAngraBehavior::Skill(StateRef state) const
{
    const auto index = state->control->row;
    return index && *index < m_skills->Table().rows.size() ? &m_skills->Table().rows[*index] : nullptr;
}

bool CCSOLAngraBehavior::Hull(Call& call, StateRef state, bool flying)
{
    auto* monster = Current(call, state);
    if (!monster) return false;
    m_flying = flying;
    monster->pev->movetype = flying ? MOVETYPE_NOCLIP : MOVETYPE_STEP;
    UTIL_SetSize(monster->pev, Vector(-55, -55, flying ? 180 : -32), Vector(55, 55, flying ? 280 : 160));
    return Current(call, state) != nullptr;
}

bool CCSOLAngraBehavior::ResetForSpawn(Call& input, CSOLMonsterSpawnState& spawn,
    csol::scenario::ConfigError& error)
{
    if (!CCSOLZombiBossBehavior::ResetForSpawn(input, spawn, error)) return false;
    const auto services = m_services.lock();
    const auto runtime = services ? services->Runtime() : nullptr;
    const auto ordinary = services ? services->Ordinary() : nullptr;
    const auto state = m_state;
    auto* monster = input.Current();
    if (!runtime || !ordinary || !monster || !state) return false;
    Call call(ordinary->Map(), ordinary->Pool(), ordinary->Deaths(), *monster, this, services);
    if (runtime->session->BossRooms().Bounds(0, m_min, m_max) != CSOLBossRoomResult::Found ||
        !(m_max.x - m_min.x > 400 && m_max.y - m_min.y > 400))
    { error.message = "Angra requires boss_room 0"; return false; }
    m_center = Vector((m_min.x + m_max.x) * 0.5f, (m_min.y + m_max.y) * 0.5f, m_min.z);
    m_goal = m_center;
    m_action = 0;
    m_open = false;
    m_buttons = {};
    if (!Hull(call, state, false)) return false;
    Current(call, state)->pev->origin.z = m_min.z + 32.0f;
    m_detector = UTIL_FindEntityByClassname(nullptr, "angra_detect");
    if (!Current(call, state)) return false;
    m_indicators[0] = UTIL_FindEntityByTargetname(nullptr, "boss_use1");
    if (!Current(call, state)) return false;
    m_indicators[1] = UTIL_FindEntityByTargetname(nullptr, "boss_use2");
    if (!Current(call, state) || !dynamic_cast<CCSOLAngraDetect*>(m_detector.Get<CBaseEntity>()) ||
        !m_indicators[0].Get<CBaseEntity>() || !m_indicators[1].Get<CBaseEntity>())
    { error.message = "Angra requires the original detector and both switch indicators"; return false; }
    return ClearZones(call, state);
}

bool CCSOLAngraBehavior::ResolveHitDamage(CSOLMonsterDamageCall& call, int weapon,
    csol::scenario::ConfigError& error)
{
    // MP 113B4FE0, original mode 15. The base retains the ordinary weapon and hitgroup path.
    if (!CCSOLZombiBossBehavior::ResolveHitDamage(call, weapon, error)) return false;
    if (m_flying && call.Current()) call.damage = static_cast<float>(double(call.damage) * 0.8);
    return true;
}

bool CCSOLAngraBehavior::Hint(Call& call, StateRef state, int id)
{
    const auto services = m_services.lock();
    if (!services || !Current(call, state)) return false;
    const auto& messages = services->BossMessages();
    if (!messages.SendBossSkillStart(static_cast<std::int16_t>(id)) && Current(call, state))
        messages.WarnVisualFailure(CSOLScenarioVisual::BossSkillStart);
    return Current(call, state) != nullptr;
}

void CCSOLAngraBehavior::Press(CCSOLScenarioMonster& monster, std::uint64_t lease, int button)
{
    const auto services = m_services.lock();
    const auto ordinary = services ? services->Ordinary() : nullptr;
    const auto state = m_state;
    if (!ordinary || !state || !m_open || lease != state->control->lease || button < 1 || button > 2) return;
    const auto runtime = services->Runtime();
    if (!runtime) return;
    CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(runtime->session.get()));
    Call call(ordinary->Map(), ordinary->Pool(), ordinary->Deaths(), monster, this, services);
    const Row* row = Skill(state);
    if (!sdk.Current() || !Current(call, state) || !row || row->type != 59 ||
        (m_action != 30 && m_action != 33)) return;
    if (auto* indicator = m_indicators[button - 1].Get<CBaseEntity>()) indicator->pev->renderamt = 0;
    if (const int result = m_buttons.Press(m_action, button)) Hint(call, state, result);
}

bool CCSOLAngraBehavior::Switches(Call& call, StateRef state, bool open)
{
    auto* monster = Current(call, state);
    auto* detector = dynamic_cast<CCSOLAngraDetect*>(m_detector.Get<CBaseEntity>());
    if (!monster || !detector) return Step(call, state, false, "Angra detector expired");
    if (!open && !m_buttons.Complete() && !Hint(call, state, 396)) return false;
    detector = dynamic_cast<CCSOLAngraDetect*>(m_detector.Get<CBaseEntity>());
    monster = Current(call, state);
    if (!monster || !detector) return false;
    m_open = open;
    m_buttons = {};
    detector->boss = open ? monster : nullptr;
    detector->lease = open ? state->control->lease : 0;
    for (auto& handle : m_indicators)
    {
        auto* entity = handle.Get<CBaseEntity>();
        if (!entity) return Step(call, state, false, "Angra switch expired");
        if (open) entity->pev->rendermode = kRenderTransAlpha;
        entity->pev->renderamt = open ? 255.0f : 0.0f;
    }
    return !open || Hint(call, state, 410);
}

bool CCSOLAngraBehavior::Sequence(Call& call, StateRef state, int index, float rate)
{
    if (!SetSequence(call, state, index, true)) return false;
    Current(call, state)->pev->framerate = rate;
    return true;
}

bool CCSOLAngraBehavior::Locomotion(Call& call, StateRef state)
{
    auto* monster = Current(call, state);
    if (!monster) return false;
    if (gpGlobals->time < monster->Animation().LockedUntil()) return true;
    const auto& c = *state->control;
    const float distance = c.deltaX * c.deltaX + c.deltaY * c.deltaY;
    using Seq = csol::scenario::MonsterSequence;
    const auto slot = distance > 900.0f ? Seq::Run : distance > 36.0f ? Seq::Walk : Seq::Idle;
    if (!SetSequence(call, state, c.spawn->sequences[slot], false)) return false;
    if (distance > 36.0f) Current(call, state)->pev->framerate = distance > 900.0f ? 0.75f : 1.2f;
    return true;
}

bool CCSOLAngraBehavior::AfterSelection(Call& call, StateRef state)
{
    auto* monster = Current(call, state);
    if (!monster) return false;
    const auto* row = Skill(state);
    if (!row || row->type == 46) return true;
    const auto p = monster->pev->origin;
    if (p.x >= m_min.x && p.x <= m_max.x && p.y >= m_min.y && p.y <= m_max.y) return true;
    if (!Hull(call, state, false)) return false;
    UTIL_SetOrigin(Current(call, state)->pev, m_center + Vector(0, 0, 32));
    return Current(call, state) != nullptr;
}

bool CCSOLAngraBehavior::Travel(Call& call, StateRef state, int action, const Vector& goal)
{
    if (!Current(call, state)) return false;
    m_action = action;
    m_goal = goal;
    auto& c = *state->control;
    c.position.destination = goal;
    c.position.follower.Reset();
    ++c.position.updateSerial;
    Face(c, goal);
    return true;
}

bool CCSOLAngraBehavior::Marker(Call& call, StateRef state, int id, bool snap)
{
    const auto services = m_services.lock();
    const auto runtime = services ? services->Runtime() : nullptr;
    Vector goal, angles;
    if (!runtime || !Step(call, state,
        runtime->session->BossRooms().Action(id, goal, angles) == CSOLBossRoomResult::Found,
        "Angra route requires the original boss_action")) return false;
    if (!snap) return Travel(call, state, id, goal);
    if (id != 1000 && !Travel(call, state, id, goal)) return false;
    auto* monster = Current(call, state);
    monster->pev->angles = angles;
    state->control->position.motion.moveYaw = angles.y;
    UTIL_SetOrigin(monster->pev, goal);
    return Current(call, state) != nullptr;
}

CSOLBossBeginResult CCSOLAngraBehavior::BeginSkill(Call& call, StateRef state)
{
    using Result = CSOLBossBeginResult;
    const auto result = CCSOLZombiBossBehavior::BeginSkill(call, state);
    if (result != Result::Started) return result;
    const auto* row = Skill(state);
    auto* monster = Current(call, state);
    if (!monster || !row) return Result::Cancelled;
    auto& c = *state->control;
    c.repeatCount = angra::Repetitions(row->type);
    switch (row->type)
    {
    case 46: monster->pev->takedamage = DAMAGE_NO; [[fallthrough]];
    case 48: Start(c.movement, row->animationTime); break;
    case 50: case 51: case 52: case 55:
        if (!Stop(call, state)) return Result::Cancelled;
        if (row->type == 55) Current(call, state)->pev->takedamage = DAMAGE_NO;
        break;
    case 56: case 58:
    {
        const int side = RANDOM_LONG(1, 4);
        if (!Current(call, state)) return Result::Cancelled;
        const Vector goal(side < 3 ? (side == 1 ? m_min.x + 200 : m_max.x - 200) :
                RANDOM_FLOAT(m_min.x + 200.0f, m_max.x - 200.0f),
            side > 2 ? (side == 3 ? m_min.y + 200 : m_max.y - 200) :
                RANDOM_FLOAT(m_min.y + 200.0f, m_max.y - 200.0f),
            m_min.z + (row->type == 56 ? 300 : 800));
        if (!Travel(call, state, 1, goal)) return Result::Cancelled;
        Hold(c, 99999, 99999);
        Start(c.effect, 99999);
        if (row->type == 58) Start(c.path, 99999);
        break;
    }
    case 59:
        if (!Marker(call, state, 10)) return Current(call, state) ? Result::Failed : Result::Cancelled;
        Start(c.path, 99999);
        Hold(c, 99999, 99999);
        Start(c.effect, 99999);
        if (!Current(call, state)->Animation().LockUntil(gpGlobals->time + 99999.0f)) return Result::Failed;
        break;
    case 60:
        monster->pev->takedamage = DAMAGE_NO;
        if (!Travel(call, state, 1, m_center + Vector(0, 0, 500))) return Result::Cancelled;
        Hold(c, 99999, 99999);
        Start(c.path, 99999);
        break;
    default: break;
    }
    return Result::Started;
}

bool CCSOLAngraBehavior::UpdatePosition(Call& call, StateRef state, CCSOLOrdinaryMonsterServices& ordinary)
{
    if (!m_flying) return CCSOLZombiBossBehavior::UpdatePosition(call, state, ordinary);
    auto* monster = Current(call, state);
    if (!monster) return false;
    auto& c = *state->control;
    const auto* row = Skill(state);
    if (c.movement.Elapsed(gpGlobals->time) && row)
    {
        const auto* appearance = csol::scenario::FindMonsterAppearance(monster->Type()->appearance);
        if (!appearance) return Step(call, state, false, "Angra appearance expired");
        const Vector feet = monster->pev->origin + Vector(0, 0, appearance->feetZ);
        if (c.position.faceRequested && !CSOL_FaceMonsterPoint(*monster, feet, c.position, 1.0f / 30.0f))
            return false;
        if (m_action != 0)
        {
            const Vector delta = m_goal - feet;
            if ((delta.y * delta.y + delta.x * delta.x) + delta.z * delta.z < 75.0f * 75.0f)
            {
                if (!Arrived(call, state, *row)) return false;
            }
            else
            {
                const bool pending = c.position.faceRequested;
                const Vector old = c.position.faceGoal;
                c.position.faceGoal = m_goal;
                if (!CSOL_FaceMonsterPoint(*monster, feet, c.position, 1.0f / 30.0f)) return false;
                c.position.faceRequested = pending;
                c.position.faceGoal = old;
                monster->pev->velocity = ((m_goal - monster->pev->origin).Normalize() * monster->pev->maxspeed) *
                    angra::FlightScale(row->type);
            }
        }
    }
    return PhaseStep(call, state);
}

bool CCSOLAngraBehavior::Arrived(Call& call, StateRef state, const Row& row)
{
    // MP 113BA485. At the switch opening the boss stays at action 22
    // until the skill clock moves it to the selected side of the room.
    auto& c = *state->control;
    if (row.type == 59)
    {
        if (m_action >= 10 && m_action < 22)
        {
            if (!Marker(call, state, m_action + 1)) return false;
            if (m_action == 17)
            {
                if (!Sequence(call, state, 17, 0.6f)) return false;
                c.repeatCount = 18;
                Start(c.effect, 1.0f);
            }
            return true;
        }
        if (m_action == 22)
        {
            if (!Sequence(call, state, 4) || !Stop(call, state)) return false;
            m_action = RANDOM_LONG(0, 1) ? 30 : 33;
            if (!Switches(call, state, true)) return false;
            c.repeatCount = 8;
            Start(c.effect, 9.0f);
            return true;
        }
        if (m_action >= 30 && m_action <= 35)
        {
            if (m_action != 32 && m_action != 35)
            {
                if (c.repeatCount == 8) return true;
                return Marker(call, state, m_action + 1);
            }
            m_action = 0;
            if (!Stop(call, state)) return false;
            c.repeatCount = 7;
            Expire(c.effect);
            return true;
        }
    }
    m_action = 0;
    if (!Stop(call, state)) return false;
    Face(c, m_center);
    switch (row.type)
    {
    case 56: c.repeatCount = 17; Expire(c.effect); break;
    case 58: c.repeatCount = 3; Start(c.effect, 1.5f); break;
    case 59: c.repeatCount = 1; Start(c.effect, 1.5f); return ClearZones(call, state);
    case 60: c.repeatCount = 2; Start(c.effect, 1.0f); break;
    default: return Step(call, state, false, "Angra reached a goal without a flight skill");
    }
    return true;
}

bool CCSOLAngraBehavior::Dive(Call& call, StateRef state, int type)
{
    const bool dying = type == 60;
    if (!Sequence(call, state, dying ? 27 : 20)) return false;
    auto& c = *state->control;
    Start(c.movement, 99999);
    if (type != 59)
    {
        Start(c.path, 99999);
        Hold(c, 99999, 99999);
        if (!Current(call, state)->Animation().LockUntil(gpGlobals->time + 99999.0f)) return false;
    }
    if (type == 59) c.launchOriginZ = m_center.z - 157.48f;
    else if (auto* target = c.target.Get<CBaseEntity>()) c.launchOriginZ = target->pev->origin.z - 157.48f;
    if (!Hull(call, state, false) || !ResetSkillMotion(call, state)) return false;
    auto* monster = Current(call, state);
    monster->pev->velocity = dying ? g_vecZero : m_center - monster->pev->origin;
    monster->pev->velocity.z = dying ? -200.0f : 196.85f;
    monster->pev->gravity = 3.5f;
    return !dying || Hint(call, state, 398);
}

bool CCSOLAngraBehavior::PhaseStep(Call& call, StateRef state)
{
    // MP 113B9AF0. Sequence completion is sampled even when movement is held.
    const auto* row = Skill(state);
    auto* monster = Current(call, state);
    if (!monster || !row) return monster != nullptr;
    auto& c = *state->control;
    monster->StudioFrameAdvance(0);
    monster = Current(call, state);
    if (!monster) return false;
    if (monster->m_fSequenceFinished)
    {
        const int sequence = monster->pev->sequence;
        const int next = angra::NextSequence(sequence);
        if (next >= 0 && !Sequence(call, state, next)) return false;
        monster = Current(call, state);
        if (!monster) return false;
        if (sequence == 1)
        {
            Start(c.movement, 8.7f);
            if (!monster->Animation().LockUntil(gpGlobals->time + 8.7f)) return false;
            Hold(c, 8.7f, 9.2f);
            monster->pev->velocity = m_center - monster->pev->origin;
            monster->pev->velocity.z = 393.7f;
            monster->pev->gravity = 3.5f;
            monster->pev->takedamage = DAMAGE_YES;
            c.launchOriginZ = m_center.z;
        }
        else if (sequence == 29)
        {
            c.repeatCount = 1;
            Expire(c.effect);
        }
    }
    if (!angra::Landing(c.launchOriginZ, monster->pev->origin.z, monster->pev->velocity.z)) return true;
    c.launchOriginZ = -999999.0f;
    Expire(c.clocks.end);
    if (row->type == 46)
    {
        EMIT_SOUND_DYN(monster->edict(), CHAN_BODY, CSOLAngraLandSound, 1.0f, ATTN_NORM, 0, PITCH_NORM);
        if (!Sequence(call, state, 3)) return false;
        monster = Current(call, state);
        monster->pev->velocity.x = monster->pev->velocity.y = 0;
        monster->pev->takedamage = DAMAGE_YES;
        Start(c.movement, 5.0f);
        Hold(c, 5.0f, 5.0f);
        if (!monster->Animation().LockUntil(gpGlobals->time + 5.0f) || !Shake(call, state, 6, 6, 6)) return false;
        const int model = MODEL_INDEX("models/concrete_gibs.mdl");
        monster = Current(call, state);
        return monster && Dust(call, state, monster->pev->origin, monster->pev->size,
            Vector(10, 10, 70), 10, model, 64, 30, 2.5f);
    }
    if (row->type != 58 && row->type != 59 && row->type != 60) return true;
    const bool dying = row->type == 60;
    const auto services = m_services.lock();
    const auto runtime = services ? services->Runtime() : nullptr;
    if (!runtime || !Sequence(call, state, dying ? 29 : 22) || !Quake(call, state, runtime, *row, !dying))
        return false;
    if (dying) Start(c.clocks.end, 99999);
    else
    {
        Start(c.movement, 5.5f);
        Hold(c, 5.5f, 5.5f);
        if (!Current(call, state)->Animation().LockUntil(gpGlobals->time + 5.5f)) return false;
    }
    return true;
}

bool CCSOLAngraBehavior::SkillEffects(Call& call, StateRef state, const Runtime& runtime)
{
    auto& c = *state->control;
    const auto* row = Skill(state);
    if (!row || !c.effect.Elapsed(gpGlobals->time)) return Current(call, state) != nullptr;
    Start(c.effect, 99999);
    switch (row->type)
    {
    case 46: return Marker(call, state, 1000, true);
    case 47: return Quake(call, state, runtime, *row, false);
    case 48: case 49: return Attack(call, state, runtime, *row);
    case 50: case 51: case 52: return Spines(call, state, runtime, *row);
    case 53: case 54: case 56: return Breath(call, state, runtime, *row);
    case 55:
        if (!Hull(call, state, true)) return false;
        Current(call, state)->pev->takedamage = DAMAGE_YES;
        Expire(c.clocks.end);
        Expire(c.clocks.selection);
        Expire(c.path);
        return true;
    case 58: return Dive(call, state, 58);
    case 59: return Roar(call, state, runtime, *row);
    case 60:
        if (c.repeatCount == 3) return DeathStrike(call, state, runtime);
        if (c.repeatCount == 2) return Dive(call, state, 60);
        if (c.repeatCount == 1) return Complete(call, state, runtime);
        return true;
    case 250: case 251: return true; // Already applied by the common begin branch.
    default: return Step(call, state, false, "Unexpected skill in the original Angra table");
    }
}

bool CCSOLAngraBehavior::Complete(Call& call, StateRef state, const Runtime& runtime)
{
    // 113B83CB..113B849D. Unlike Dione, leave removal to the normal death timer.
    const auto services = m_services.lock();
    const auto ordinary = services ? services->Ordinary() : nullptr;
    if (!ordinary || !runtime->deathServices || !Hint(call, state, 399)) return false;
    auto* monster = Current(call, state);
    if (!monster) return false;
    CSOLMonsterDeathCall clear(ordinary->Map(), ordinary->Deaths(), *monster, {});
    CSOLMonsterDeathArguments creditArgs;
    creditArgs.attacker = dynamic_cast<CBasePlayer*>(state->control->target.Get<CBaseEntity>());
    CSOLMonsterDeathCall credit(ordinary->Map(), ordinary->Deaths(), *monster, creditArgs);
    CSOLMonsterDeathArguments death;
    death.suppressSound = true;
    if (ordinary->Deaths().Request(*monster, death) != CSOLDeathRequestResult::Executed)
    {
        if (clear.Current()) state->error.message = "Angra final death did not execute synchronously";
        return false;
    }
    if (!clear.Current() || !CSOL_CompleteScenarioMonsterClearPoint(clear, state->error)) return false;
    if (credit.Attacker() && !runtime->deathServices->BossRetreatKillCredit(credit, state->error)) return false;
    if (services->OwnerCurrent() && !services->BossMessages().SendBossRetreat(angra::Record) && clear.Current())
        state->error.message = "Angra completion message failed";
    return false;
}
