// SPDX-License-Identifier: GPL-3.0-or-later
// CSO CLightZombieBoss (ZT31500 / SK1003). Evidence and gaps:
// docs/2026-11-08_分析-僵尸少女31500原版取证-report.md and
// docs/2026-11-08_实现-僵尸少女服务端行为类-report.md (MP SHA256 39f962f3...).
#include "precompiled.h"
#include "scenario_light_zombie.h"
#include "scenario_light_zombie_bomb.h"
#include "scenario_oberon_attacks.h"
#include "../../../scenario/bosses/teddy_bear.hpp"
#include "../../../scenario/bosses/zombi_boss.hpp"
#include "../monsters/scenario_monster_services.h"
#include "../monsters/scenario_monster_damage.h"
#include "../monsters/scenario_monster_effects.h"
#include "../monsters/scenario_monster_heading.h"
#include "../core/scenario_navigation.h"
#include "../core/scenario_gameplay.h"
#include "../core/scenario_runtime.h"
#include "../core/scenario_session.h"
#include "hostage/hostage.h"
#include "../../../scenario/monsters/monster_appearances.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <cstring>

#pragma clang fp contract(off)
namespace bt = csol::scenario::behavior_tree;
namespace lz = csol::scenario::light_zombie;

namespace
{
constexpr float FrameInterval = 1.0f / 30.0f;
void Start(csol::scenario::BossSkillTimer& clock, float duration)
{ clock.duration = duration; clock.deadline = gpGlobals->time + duration; clock.startedAt = gpGlobals->time; }
float Square3(const Vector& v) { return (v.y * v.y + v.x * v.x) + v.z * v.z; }
bool Finite(const Vector& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
lz::Vec3 Array(const Vector& v) { return {v.x, v.y, v.z}; }
Vector Feet(const CCSOLScenarioMonster& monster)
{
    // 11399CB0 (v84): origin + the appearance feet offset.
    Vector feet = monster.pev->origin;
    if (const auto* appearance = csol::scenario::FindMonsterAppearance(monster.Type()->appearance))
        feet.z += appearance->feetZ;
    return feet;
}
// 1152C520: null, edict-less and the dormant flag bit are invalid.
bool ValidEntity(CBaseEntity* entity)
{
    return entity && entity->pev && entity->edict() && !entity->edict()->free &&
        !(static_cast<std::uint32_t>(entity->pev->flags) & 0x80000000u);
}
std::int16_t Narrow(int sequence) { return std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(sequence)); }
}

// ---------------------------------------------------------------------------
// Tree context: owner (CBaseZombieBossImprov) + the "Basic" blackboard.
struct CSOLLightZombieContext
{
    CCSOLLightZombieBehavior* owner{};
    CSOLMonsterSpawnCall* call{};
    CCSOLLightZombieBehavior::StatePtr state;
    std::shared_ptr<CCSOLLightZombieBehavior::Light> light;
    bt::SkillTiming timing{};
    bool ok{true};

    bool Live() const { return ok && owner->Current(*call, state) && state->error.message.empty(); }
    bool Check(bool result) { if (!result || !owner->Current(*call, state) || !state->error.message.empty()) ok = false; return ok; }
    CCSOLScenarioMonster* Monster() const { return owner->Current(*call, state); }
    const csol::scenario::BossSkillRow* Row() const { return owner->Row(state); }

    // behavior_tree.hpp Context API.
    bt::Blackboard& Board() { return light->board; }
    float Now() const { return gpGlobals->time; }
    bt::EventTimeline& Timeline() { return light->timeline; }
    const bt::SkillTiming* CurrentSkill()
    {
        const auto* row = Row();
        if (!row) return nullptr;
        timing = {row->animationTime, row->damageDelay};
        return &timing;
    }
    bool OwnerIsBossImprov() const { return true; } // RTTI 12228E60 / 11F0A554 hold for this owner
    void EndSkill() { Check(owner->EndSkill(*call, state)); }
    void SkillSectorDamage() { Check(owner->SectorDamage(*call, state)); }
    void Fail(const char* reason) { owner->Unsupported(*call, state, reason); ok = false; }

    // Owner stages used by the leaves and skill states.
    bool FindTarget(bool& r) { return Check(owner->FindTarget(*call, state, r)); }
    bool SelectSkill(bool& r) { return Check(owner->SelectSkill(*call, state, r)); }
    bool UseSkill(bool& r) { return Check(owner->UseSkill(*call, state, r)); }
    bool FindPath(bool& r) { return Check(owner->FindPath(*call, state, r)); }
    bool Halt() { return Check(owner->Halt(*call, state)); }
    bool Chase(const Vector& goal) { return Check(owner->Chase(*call, state, goal)); }
    bool Sequence(int sequence, float lock) { return Check(owner->SetSequence(*call, state, sequence, lock, true)); }
    bool Skin(int skin) { return Check(owner->SetSkin(*call, state, skin)); }
    bool Body(int value)
    {
        // 113F8A00(1, value, 0, 0): GET_MODEL_PTR then SetBodygroup(1, value).
        auto* monster = Monster();
        if (!monster) return ok = false;
        monster->SetBodygroup(1, value);
        return Check(true);
    }
    bool TakeDamage(float value)
    {
        auto* monster = Monster();
        if (!monster) return ok = false;
        monster->pev->takedamage = value;
        return Check(true);
    }
    bool Jump(const Vector& destination)
    {
        const auto* row = Row();
        if (!row) return Check(owner->Unsupported(*call, state, "LightZombie jump without an SK row"));
        // 10A284E0(destination, row+3C kickSide, row+40 kickUp, 20.0, 0, 1).
        return Check(owner->StartJump(*call, state, destination, row->kickSide, row->kickUp, 20.0f));
    }
    bool Landing() { return Check(owner->LandingShock(*call, state)); }
    bool Buyzone(Vector& destination)
    {
        // 109858F0: first func_buyzone's vt280 point, else (464, 0, 336).
        CBaseEntity* zone = UTIL_FindEntityByClassname(nullptr, "func_buyzone");
        if (!Check(true)) return false;
        if (zone) destination = zone->Center(); // CBaseEntity +118 10611E70
        else destination = Vector(lz::NoBuyzoneDestination.data());
        return Check(true);
    }
    bool Relocation(Vector& point) { return Check(owner->Relocation(*call, state, point)); }
    bool Attach(int index, Vector& origin) { return Check(owner->Attachment(*call, state, index, origin)); }
    bool Throw(const Vector& origin, const Vector& direction, float speed)
    { return Check(owner->ThrowBomb(*call, state, origin, direction, speed)); }
    bool Blast(const Vector& point) { return Check(owner->Explode(*call, state, point)); }
    bool Drop(int& index) { return Check(owner->DropNuke(*call, state, index)); }
    bool Unsupported(const char* what) { owner->Unsupported(*call, state, what); return ok = false; }
};

namespace
{
using Context = CSOLLightZombieContext;
using SkillState = bt::SkillState<Context>;

// ZombieBoss_* leaves (10A21150/10A21250/10A21440/10A210D0/10A211D0 call
// owner vt1C4/1C8/1CC/1D0/1D4).
template <bool (Context::*Stage)(bool&)>
class LzOwnerLeaf final : public bt::Node<Context>
{
public:
    bool Tick(Context& c) override { bool r{}; return (c.*Stage)(r) && r; }
};
class LzIdleLeaf final : public bt::Node<Context>
{
public:
    bool Tick(Context& c) override { return c.Halt(); } // 10A281D0: 11399B00, return 1
};

// SpawnEvent (321): vtables 11806B50 / 11806B74.
class LzSpawnEventState final : public SkillState
{
public:
    LzSpawnEventState() : SkillState(lz::SpawnEvent) {}
    void Start(Context& c) override
    {
        // 109857B0: takedamage 0, chase the destination, then (damageDelay, 0).
        Vector destination;
        if (!c.TakeDamage(0.0f) || !c.Buyzone(destination) || !c.Chase(destination)) return;
        const auto* row = c.Row();
        if (!row) { c.Unsupported("LightZombie SpawnEvent without an SK row"); return; }
        c.Timeline().Clear();
        c.Timeline().Push(row->damageDelay, 0);
        c.Timeline().Begin(c.Now());
    }
    void End(Context& c) override
    {
        c.Timeline().Clear(); // 109858C0, then takedamage 1.0
        c.TakeDamage(DAMAGE_YES);
    }
    void OnEvent(Context& c, int id) override
    {
        // 10986F30
        if (id == 0)
        {
            Vector destination;
            if (c.Sequence(1, 99999.0f) && c.Buyzone(destination)) c.Jump(destination);
        }
        else if (id == 1) c.Landing();
        else SkillState::OnEvent(c, id);
    }
    void OnJumpEnd(Context& c) override
    {
        // 10986370: sequence 2 locked 0.93, events (0.2, 1), (0.93, 1001).
        if (!c.Sequence(2, 0.9300000071525574f)) return;
        c.Timeline().Clear();
        c.Timeline().Push(0.20000000298023224f, 1);
        c.Timeline().Push(0.9300000071525574f, FinishEvent);
        c.Timeline().Begin(c.Now());
    }
};

// Attack1/2/3 (322/323/324): the ZombieBoss_TimerSkill defaults.
class LzAttackState final : public SkillState
{
public:
    explicit LzAttackState(std::int16_t type) : SkillState(type) {}
};

// Hide (330): vtables 11806C10 / 11806C34.
class LzHideState final : public SkillState
{
public:
    LzHideState() : SkillState(lz::Hide) {}
    void Start(Context& c) override
    {
        // 109856D0: (damageDelay, 0), hide_value = -1.
        const auto* row = c.Row();
        if (!row) { c.Unsupported("LightZombie Hide without an SK row"); return; }
        c.Timeline().Clear();
        c.Timeline().Push(row->damageDelay, 0);
        c.Timeline().Begin(c.Now());
        c.Board().SetFloat("hide_value", -1.0f);
    }
    void OnEvent(Context& c, int id) override
    {
        // 10986760: rendermode 4, renderamt 255, per-tick step from row+10.
        if (id != 0) { SkillState::OnEvent(c, id); return; }
        auto* monster = c.Monster();
        const auto* row = c.Row();
        if (!monster || !row) { c.ok = false; return; }
        monster->pev->rendermode = 4;
        monster->pev->renderamt = 255.0f;
        c.Board().SetFloat("hide_value", lz::HideStep(row->damage));
    }
    bool Tick(Context& c) override
    {
        // 10987940 (runs while Update reports the skill unfinished).
        auto* monster = c.Monster();
        if (!monster) { c.ok = false; return true; }
        if (monster->pev->rendermode != 4) return true;
        const auto fade = lz::HideFadeOut(monster->pev->renderamt, c.Board().GetFloat("hide_value", 0.0f));
        monster->pev->renderamt = fade.amount;
        if (!fade.finished) return true;
        monster->pev->renderfx = 0;
        const auto* row = c.Row();
        if (!row) { c.ok = false; return true; }
        c.light->reappear = lz::ReappearTime(row->rushPower, c.Now()); // RTTI 11EF6BA0 holds
        c.Timeline().Clear();
        c.Timeline().Push(0.0f, FinishEvent);
        c.Timeline().Begin(c.Now());
        c.Board().SetFloat("hide_value", -1.0f);
        return true;
    }
};

// NormalBomb1/2 (326/327): vtables 11806F8C / 11806FBC.
class LzNormalBombState final : public SkillState
{
public:
    explicit LzNormalBombState(std::int16_t type)
        : SkillState(type), lift_(type == lz::NormalBomb1 ? lz::NormalBomb1Lift : lz::NormalBomb2Lift) {}
    void Start(Context& c) override { SkillState::Start(c); if (c.ok) c.Body(1); } // 10985610
    void End(Context& c) override { SkillState::End(c); c.Body(0); }              // 10985830
    void OnEvent(Context& c, int id) override
    {
        // 10986850/10986990 event 1000: attachment 7, v_forward + (0,0,0.5),
        // then 10987BB0 throws lightzb_bomb at row+44 rushPower.
        if (id != DamageEvent) { SkillState::OnEvent(c, id); return; }
        const auto* row = c.Row();
        if (!row) { c.Unsupported("LightZombie NormalBomb without an SK row"); return; }
        const float speed = row->rushPower;
        Vector origin;
        if (!c.Attach(7, origin)) return;
        auto* monster = c.Monster();
        if (!monster) { c.ok = false; return; }
        UTIL_MakeVectors(monster->pev->angles); // 11530000
        if (!c.Live()) return;
        const auto direction = lz::NormalThrowDirection(Array(gpGlobals->v_forward), lift_); // 11EF69C0 / 11EF6480
        c.Throw(origin, Vector(direction[0], direction[1], direction[2]), speed);
    }
private:
    float lift_;
};

// CrazyBomb (328): vtables 11806FEC / 11807010.
class LzCrazyBombState final : public SkillState
{
public:
    LzCrazyBombState() : SkillState(lz::CrazyBomb) {}
    void Start(Context& c) override
    {
        // 10985640: (aniTime, 0), skin 0, fire_interval -1, fire_rhand 1.
        const auto* row = c.Row();
        if (!row) { c.Unsupported("LightZombie CrazyBomb without an SK row"); return; }
        c.Timeline().Clear();
        c.Timeline().Push(row->animationTime, 0);
        c.Timeline().Begin(c.Now());
        if (!c.Skin(0)) return;
        c.Board().SetFloat("fire_interval", -1.0f);
        c.Board().SetInt("fire_rhand", 1);
    }
    void End(Context& c) override
    {
        // 10985860: skin 3, timeline clear, bodygroup (1, 0).
        if (!c.Skin(3)) return;
        SkillState::End(c);
        c.Body(0);
    }
    void OnEvent(Context& c, int id) override
    {
        // 109865B0
        const auto chain = [&](int sequence, float lock, int next)
        {
            if (!c.Sequence(sequence, lock)) return;
            c.Timeline().Clear();
            c.Timeline().Push(lock, next);
            c.Timeline().Begin(c.Now());
        };
        switch (id)
        {
        case 0: chain(22, 4.0f * 0.4000000059604645f, 1); break;           // 11EF6708 = 4
        case 1: chain(23, 0.8299999833106995f, 2); break;
        case 2: if (c.Skin(2)) chain(24, 1.0f * 5.329999923706055f, 3); break; // 11EF66C0 = 1
        case 3: chain(25, 1.2599999904632568f, FinishEvent); break;
        default: SkillState::OnEvent(c, id); break;
        }
    }
    bool Tick(Context& c) override
    {
        // 10987630: throws only during sequence 22 once fire_interval passes.
        auto* monster = c.Monster();
        if (!monster) { c.ok = false; return true; }
        if (monster->pev->sequence != 22) return true;
        if (!(c.Now() > c.Board().GetFloat("fire_interval", 0.0f))) return true;
        const int rightHand = c.Board().GetInt("fire_rhand", 0);
        Vector origin;
        if (!c.Attach(lz::CrazyAttachment(rightHand != 0), origin)) return true;
        if (!g_engfuncs.pfnRandomFloat) { c.Unsupported("LightZombie CrazyBomb random service is unavailable"); return true; }
        monster = c.Monster();
        if (!monster) { c.ok = false; return true; }
        const float yaw = monster->pev->angles.y; // read before the call (1098774A)
        const float offset = RANDOM_FLOAT(0.0f, lz::CrazyFanHigh(rightHand != 0));
        if (!c.Live()) return true;
        const auto direction = lz::CrazyThrowDirection(offset, yaw);
        const float speed = RANDOM_FLOAT(lz::CrazySpeedLow, lz::CrazySpeedHigh); // 11EF6B30 / 11EF6930
        if (!c.Live()) return true;
        if (!c.Throw(origin, Vector(direction[0], direction[1], direction[2]), speed)) return true;
        const auto* row = c.Row();
        if (!row) { c.Unsupported("LightZombie CrazyBomb lost its SK row"); return true; }
        c.Board().SetFloat("fire_interval", lz::CrazyNextFire(row->damageDelay, c.Now()));
        c.Board().SetInt("fire_rhand", rightHand == 0 ? 1 : 0);
        return true;
    }
};

// BombJump (329): vtables 11807038 / 1180705C.
class LzBombJumpState final : public SkillState
{
public:
    LzBombJumpState() : SkillState(lz::BombJump) {}
    void Start(Context& c) override
    {
        // 10985580: (1.13, 0), (aniTime, 1), bodygroup (1, 1), turn_interval -1.
        const auto* row = c.Row();
        if (!row) { c.Unsupported("LightZombie BombJump without an SK row"); return; }
        c.Timeline().Clear();
        c.Timeline().Push(1.1299999952316284f, 0);
        c.Timeline().Push(row->animationTime, 1);
        c.Timeline().Begin(c.Now());
        if (!c.Body(1)) return;
        c.Board().SetFloat("turn_interval", -1.0f);
    }
    void End(Context& c) override { SkillState::End(c); c.Body(0); } // 10985830
    void OnEvent(Context& c, int id) override
    {
        // 109863D0
        if (id == 0)
        {
            Vector origin;
            if (c.Attach(7, origin)) c.Blast(origin);
            return;
        }
        if (id == 1)
        {
            Vector destination;
            if (c.Body(0) && c.Sequence(19, 99999.0f) && c.Relocation(destination)) c.Jump(destination);
            return;
        }
        if (id == 2) { c.Landing(); return; }
        SkillState::OnEvent(c, id);
    }
    void OnJumpEnd(Context& c) override
    {
        // 10986310: sequence 20 locked 1.0, events (0.33, 2), (1.0, 1001).
        if (!c.Sequence(20, 1.0f)) return;
        c.Timeline().Clear();
        c.Timeline().Push(0.33000001311302185f, 2);
        c.Timeline().Push(1.0f, FinishEvent);
        c.Timeline().Begin(c.Now());
    }
    bool Tick(Context& c) override
    {
        // 109872F0: during sequence 19, every 0.5 s a 75% chance to re-aim.
        auto* monster = c.Monster();
        if (!monster) { c.ok = false; return true; }
        if (monster->pev->sequence != 19) return true;
        if (!(c.Now() > c.Board().GetFloat("turn_interval", 0.0f))) return true;
        if (!g_engfuncs.pfnRandomLong) { c.Unsupported("LightZombie BombJump random service is unavailable"); return true; }
        const float chance = lz::JumpChancePercent;
        if (chance >= static_cast<float>(RANDOM_LONG(0, 100)))
        {
            Vector point;
            if (!c.Relocation(point)) return true;
            c.light->jumpDestination = point;
            // improv vt24 11358640 on the new destination: face goal + request.
            auto& position = c.state->control->position;
            position.faceGoal = point;
            position.faceRequested = true;
        }
        c.Board().SetFloat("turn_interval", lz::JumpTurnInterval + c.Now());
        return true;
    }
};

// NukeBomb (325): vtables 11807294 / 118072B8.
class LzNukeBombState final : public SkillState
{
public:
    LzNukeBombState() : SkillState(lz::NukeBomb) {}
    void Start(Context& c) override
    {
        // 10985740: skin 0, (aniTime, 0), nukebomb_idx 0.
        const auto* row = c.Row();
        if (!row) { c.Unsupported("LightZombie NukeBomb without an SK row"); return; }
        if (!c.Skin(0)) return;
        c.Timeline().Clear();
        c.Timeline().Push(row->animationTime, 0);
        c.Timeline().Begin(c.Now());
        c.Board().SetInt("nukebomb_idx", 0);
    }
    void End(Context& c) override { if (c.Skin(3)) SkillState::End(c); } // 109858A0
    void OnEvent(Context& c, int id) override
    {
        // 10986AD0
        const auto* row = c.Row();
        if (!row) { c.ok = false; return; }
        const auto chain = [&](int sequence, float lock, int next)
        {
            if (!c.Sequence(sequence, lock)) return;
            c.Timeline().Clear();
            c.Timeline().Push(lock, next);
            c.Timeline().Begin(c.Now());
        };
        switch (id)
        {
        case 0:
        {
            // Sequence 12 for 100000 (0x47C35000), then the nuke; 11408E50
            // creating nothing schedules event 1 at once.
            if (!c.Sequence(12, 100000.0f)) break;
            int index{};
            if (!c.Drop(index)) break;
            if (index) { c.Board().SetInt("nukebomb_idx", index); break; }
            c.Timeline().Clear();
            c.Timeline().Push(0.0f, 1);
            c.Timeline().Begin(c.Now());
            break;
        }
        case 1: chain(13, 0.8299999833106995f, 2); break;
        case 2: if (c.Skin(2)) chain(14, row->damageDelay, 3); break;
        case 3: chain(15, 1.5f, FinishEvent); break;
        default: SkillState::OnEvent(c, id); break;
        }
    }
    bool Tick(Context& c) override
    {
        // 10987B10: during sequence 12, a vanished nuke schedules event 1.
        auto* monster = c.Monster();
        if (!monster) { c.ok = false; return true; }
        if (monster->pev->sequence != 12) return true;
        const int index = c.Board().GetInt("nukebomb_idx", 0);
        if (index != 0 && !CCSOLLightZombieNuke::Present(index))
        {
            c.Timeline().Clear();
            c.Timeline().Push(0.0f, 1);
            c.Timeline().Begin(c.Now());
            c.Board().SetInt("nukebomb_idx", 0);
        }
        return true;
    }
};
}

// ---------------------------------------------------------------------------
CCSOLLightZombieBehavior::CCSOLLightZombieBehavior(std::shared_ptr<CCSOLZombiBossServices> services,
    std::shared_ptr<CCSOLOrdinaryMonsterDamage> damage, std::shared_ptr<csol::scenario::BossSkills> skills)
    : CCSOLZombiBossBehavior(std::move(services), std::move(damage), std::move(skills)) {}
CCSOLLightZombieBehavior::~CCSOLLightZombieBehavior() = default;

const csol::scenario::BossSkillRow* CCSOLLightZombieBehavior::Row(const StatePtr& state) const
{
    const auto& row = state->control->row;
    return row && *row < m_skills->Table().rows.size() ? &m_skills->Table().rows[*row] : nullptr;
}

bool CCSOLLightZombieBehavior::Unsupported(CSOLMonsterSpawnCall& call, const StatePtr& state, const char* stage)
{
    // Host safety: an unreconstructed stage must not be reported as success.
    if (!Current(call, state)) return false;
    if (state->error.message.empty()) state->error.message = stage;
    if (g_engfuncs.pfnAlertMessage) ALERT(at_console, "CSOL: %s\n", stage);
    return false;
}

bool CCSOLLightZombieBehavior::BuildTree(csol::scenario::ConfigError& error)
{
    // 10983E90 builder chain ([esi+14] parents, ctor-full.asm):
    // Selector{ Selector{SelectSkill, Sequence{UseSkill, SkillSelector{...}}},
    //           Sequence{FindTarget, FindPath}, Idle }.
    auto root = std::make_unique<bt::Selector<Context>>();
    auto skill = std::make_unique<bt::Selector<Context>>();
    skill->Add(std::make_unique<LzOwnerLeaf<&Context::SelectSkill>>());
    auto use = std::make_unique<bt::Sequence<Context>>();
    use->Add(std::make_unique<LzOwnerLeaf<&Context::UseSkill>>());
    auto selector = std::make_unique<bt::SkillSelector<Context>>();
    bool added = selector->Add(std::make_unique<LzSpawnEventState>()) &&
        selector->Add(std::make_unique<LzAttackState>(lz::Attack1)) &&
        selector->Add(std::make_unique<LzAttackState>(lz::Attack2)) &&
        selector->Add(std::make_unique<LzAttackState>(lz::Attack3)) &&
        selector->Add(std::make_unique<LzHideState>()) &&
        selector->Add(std::make_unique<LzNormalBombState>(lz::NormalBomb1)) &&
        selector->Add(std::make_unique<LzNormalBombState>(lz::NormalBomb2)) &&
        selector->Add(std::make_unique<LzCrazyBombState>()) &&
        selector->Add(std::make_unique<LzBombJumpState>()) &&
        selector->Add(std::make_unique<LzNukeBombState>());
    if (!added) { error.message = "LightZombie skill selector rejected a state"; return false; }
    use->Add(std::move(selector));
    skill->Add(std::move(use));
    root->Add(std::move(skill));
    auto chase = std::make_unique<bt::Sequence<Context>>();
    chase->Add(std::make_unique<LzOwnerLeaf<&Context::FindTarget>>());
    chase->Add(std::make_unique<LzOwnerLeaf<&Context::FindPath>>());
    root->Add(std::move(chase));
    root->Add(std::make_unique<LzIdleLeaf>());
    m_light->tree = std::move(root);
    return true;
}

bool CCSOLLightZombieBehavior::ResetForSpawn(CSOLMonsterSpawnCall& call, CSOLMonsterSpawnState& spawn,
    csol::scenario::ConfigError& error)
{
    auto* monster = call.Current();
    if (!monster || monster->TypeId() != lz::TypeId || !monster->Type() || monster->Type()->skill != lz::SkillKey)
    { error.message = "LightZombie requires its type31500/skill1003 spawn"; return false; }
    if (!CCSOLZombiBossBehavior::ResetForSpawn(call, spawn, error)) return false;
    const auto state = m_state;
    m_light = std::make_shared<Light>();
    if (!BuildTree(error)) return false;
    monster = Current(call, state);
    if (!monster) return false;
    // 10983E90: 10A28CF0(0 "idle"), (2 "walk"), (3 "run") overwrite the type's
    // +0x76/+0x7A/+0x7C sequence slots by LookupSequence on this model.
    if (!g_engfuncs.pfnGetModelPtr) { error.message = "LightZombie sequence model query is unavailable"; return false; }
    void* model = GET_MODEL_PTR(monster->edict());
    if (!Current(call, state)) return false;
    using csol::scenario::MonsterSequence;
    auto& sequences = state->control->spawn->sequences;
    sequences[MonsterSequence::Idle] = Narrow(::LookupSequence(model, "idle"));
    sequences[MonsterSequence::Walk] = Narrow(::LookupSequence(model, "walk"));
    sequences[MonsterSequence::Run] = Narrow(::LookupSequence(model, "run"));
    // 134 109872C0 -> 10A285C0: shared 113E87B0 (control reset above, +1DD0 = 0),
    // +1BE4 = -99999, context reset with cur/next_skill -1 and IsJumpEnd 0;
    // then +1E88 = -1 and skin 3.
    monster->Animation().LockUntil(0);
    m_light->board.SetInt("cur_skill", -1);
    m_light->board.SetInt("next_skill", -1);
    m_light->board.SetInt("IsJumpEnd", 0);
    monster->pev->skin = 3;
    return Current(call, state) != nullptr;
}

bool CCSOLLightZombieBehavior::Halt(CSOLMonsterSpawnCall& call, const StatePtr& state)
{
    // 11399B00: vt78 1135C230 (MoveTo(feet), zero velocity, moveType=min(0,max)),
    // then destination.x = -99999 and +2AC..+2BC zero.
    if (!Stop(call, state)) return false;
    auto& control = *state->control;
    control.position.destination.x = -99999.0f;
    control.position.motion.velocity = Vector2D(0, 0);
    control.deltaX = control.deltaY = 0;
    return Current(call, state) != nullptr;
}

bool CCSOLLightZombieBehavior::Chase(CSOLMonsterSpawnCall& call, const StatePtr& state, const Vector& goal)
{
    // 11399AD0: clear the face request, vt18 MoveTo, moveType = max.
    state->control->position.faceRequested = false;
    if (!MoveTo(call, state, goal)) return Current(call, state) ? Unsupported(call, state, "LightZombie MoveTo failed") : false;
    state->control->position.motion.moveType = state->control->position.motion.maxMoveType;
    return Current(call, state) != nullptr;
}

bool CCSOLLightZombieBehavior::Retarget(CSOLMonsterSpawnCall& call, const StatePtr& state)
{
    // 188 113EC760: target clock (+1D8C) = 3 + jitter (+1E44), then selection.
    const auto services = m_services.lock();
    auto ordinary = services ? services->Ordinary() : nullptr;
    if (!ordinary) return false;
    Start(state->control->clocks.target, m_light->jitter + 3.0f);
    return SelectTarget(call, state, *ordinary);
}

bool CCSOLLightZombieBehavior::SetSequence(CSOLMonsterSpawnCall& call, const StatePtr& state, int sequence,
    float lock, bool force)
{
    // 1D8 10A28CB0: 11383350(sequence, force), +1DD0 = lock + now.
    auto* monster = Current(call, state);
    if (!monster) return false;
    struct Reset { CCSOLLightZombieBehavior* owner; CSOLMonsterSpawnCall* call; StatePtr state; } reset{this, &call, state};
    const bool set = monster->Animation().SetSequenceGuarded(*monster, sequence, force, [](void* value)
    {
        const auto& c = *static_cast<Reset*>(value);
        return CSOL_ResetMonsterSequenceInfo(*c.call, [](const void* value)
        { const auto& c = *static_cast<const Reset*>(value); return c.owner->Current(*c.call, c.state) != nullptr; }, &c);
    }, &reset);
    if (!Step(call, state, set, "LightZombie sequence could not be set")) return false;
    monster = Current(call, state);
    if (!monster) return false;
    monster->Animation().LockUntil(lock + gpGlobals->time);
    return true;
}

bool CCSOLLightZombieBehavior::SetSkin(CSOLMonsterSpawnCall& call, const StatePtr& state, int skin)
{
    auto* monster = Current(call, state);
    if (!monster) return false;
    monster->pev->skin = skin; // CSOL pev+0x120 (stock skin)
    return true;
}

bool CCSOLLightZombieBehavior::RestoreRender(CSOLMonsterSpawnCall& call, const StatePtr& state)
{
    // 130 10987220: final writes equal the factory's type render (color, then
    // mode/fx/amount from type+100/+104/+108).
    auto* monster = Current(call, state);
    if (!monster || !monster->Type()) return false;
    const auto& type = *monster->Type();
    monster->pev->rendercolor = Vector(type.color.data());
    monster->pev->rendermode = static_cast<int>(type.column21[0]);
    monster->pev->renderfx = static_cast<int>(type.column21[1]);
    monster->pev->renderamt = type.column21[2];
    return true;
}

bool CCSOLLightZombieBehavior::Jumping(const StatePtr&) const
{
    // A0 10A28220: +1BE4 != -99999 or IsJumpEnd != 0.
    return m_light->jumpDestination.x != -99999.0f || m_light->board.GetInt("IsJumpEnd", 0) != 0;
}

bool CCSOLLightZombieBehavior::StartJump(CSOLMonsterSpawnCall& call, const StatePtr& state, Vector destination,
    float speed, float step, float threshold)
{
    // 10A284E0(destination, speed, step, threshold, 0, 1).
    if (Jumping(state)) return Current(call, state) != nullptr;
    auto& light = *m_light;
    light.jumpDestination = destination;
    auto& position = state->control->position;
    position.faceGoal = destination; // vt24 11358640
    position.faceRequested = true;
    // vt6C 11358FB0 (GetSimpleGroundHeightWithFloor) into the destination z.
    const auto& world = state->navigation->World();
    if (world.Generation() != position.worldGeneration) return Unsupported(call, state, "LightZombie navigation changed");
    float height = light.jumpDestination.z;
    if (world.SimpleGroundHeight(light.jumpDestination, height))
    {
        if (position.lastArea && position.lastArea->IsOverlapping(&light.jumpDestination))
            height = std::max(height, position.lastArea->GetZ(&light.jumpDestination));
        light.jumpDestination.z = height;
    }
    if (!Current(call, state)) return false;
    light.jumpSpeed = speed;
    light.jumpStep = step < 1.0f ? step : 1.0f;
    light.jumpProgress = 0.0f;
    light.jumpThreshold = threshold;
    return true;
}

bool CCSOLLightZombieBehavior::LandingShock(CSOLMonsterSpawnCall& call, const StatePtr& state)
{
    // 10985EC0(600, 600): concrete_gibs dust, 8 smoke_ia rings, then the
    // cylinder hit (dist/height of the row) with 113E77C0(dir, 1, 600, 600).
    const auto services = m_services.lock();
    auto ordinary = services ? services->Ordinary() : nullptr;
    auto* monster = Current(call, state);
    const auto* rowPointer = Row(state);
    if (!ordinary || !monster || !rowPointer) return Current(call, state) ? Unsupported(call, state, "LightZombie landing prerequisites") : false;
    const auto row = *rowPointer;
    const Vector origin = monster->pev->origin; // vt128 point
    const float baseZ = origin.z + monster->pev->mins.z;
    const float high = (baseZ + row.damageHeight) + 36.0f;
    const float low = (baseZ - 118.11000061035156f) - 36.0f;
    const int dust = MODEL_INDEX("models/concrete_gibs.mdl"); // 122BBDB0 (11551DFC)
    if (dust <= 0) return Unsupported(call, state, "LightZombie landing dust model is not precached");
    MESSAGE_BEGIN(MSG_PVS, SVC_TEMPENTITY, origin);
    WRITE_BYTE(TE_BREAKMODEL);
    WRITE_COORD(origin.x); WRITE_COORD(origin.y); WRITE_COORD(origin.z);
    WRITE_COORD(row.damageDistance); WRITE_COORD(row.damageDistance); WRITE_COORD(row.damageHeight);
    WRITE_COORD(0.0f); WRITE_COORD(0.0f); WRITE_COORD(150.0f);
    WRITE_BYTE(10); WRITE_SHORT(dust); WRITE_BYTE(20); WRITE_BYTE(25); WRITE_BYTE(64);
    MESSAGE_END();
    if (!Current(call, state)) return false;
    // Smoke rings use engine MAKE_VECTORS (115305A0) per 45 degrees and
    // RANDOM_LONG for size/spread: sent with SendTempEmit (11493800 layout).
    if (!g_engfuncs.pfnRandomLong || !g_engfuncs.pfnMakeVectors)
        return Unsupported(call, state, "LightZombie landing smoke services are unavailable");
    bool odd{};
    for (int degrees = 0; degrees < 360; degrees += 45)
    {
        Vector angles(0.0f, static_cast<float>(degrees), 0.0f);
        MAKE_VECTORS(angles);
        const float radius = (odd ? 0.8999999761581421f : 0.30000001192092896f) * row.damageDistance;
        const Vector point(origin.x + radius * gpGlobals->v_forward.x, origin.y + radius * gpGlobals->v_forward.y,
            radius * gpGlobals->v_forward.z + origin.z);
        const float size = static_cast<float>(RANDOM_LONG(350, 500));
        const float spread = static_cast<float>(RANDOM_LONG(12, 32));
        CCSOLScenarioMessages::TempEmit smoke;
        smoke.sprite = "sprites/smoke_ia.spr";
        smoke.count = 2;
        smoke.interval = 0.029999999329447746f;
        smoke.life = 1.100000023841858f;
        smoke.flags = 48;
        smoke.byte8 = RANDOM_LONG(1, 5); smoke.byte9 = 10; smoke.byte10 = 4;
        smoke.alpha = 110.0f; smoke.red = smoke.green = smoke.blue = 150.0f;
        smoke.offset = {point.x, point.y, point.z};
        smoke.spread = spread;
        smoke.size = size;
        smoke.attached = false;
        if (!Current(call, state)) return false;
        if (!ordinary->Messages().SendTempEmit(smoke)) return Unsupported(call, state, "LightZombie landing smoke message failed");
        odd = !odd;
    }
    for (int slot = 1; slot <= gpGlobals->maxClients && slot <= 32; ++slot)
    {
        monster = Current(call, state);
        if (!monster) return false;
        auto* edict = INDEXENT(slot);
        if (!edict || edict->free) continue;
        auto* player = CBaseEntity::Instance(edict);
        if (!ValidEntity(player)) continue;
        EHANDLE handle(player);
        const bool alive = player->IsAlive() != FALSE;
        if (!Current(call, state)) return false;
        player = handle.Get<CBaseEntity>();
        if (!alive || !player || player->pev->takedamage == 0.0f) continue;
        const Vector delta = player->pev->origin - origin;
        const float square = delta.y * delta.y + delta.x * delta.x;
        if (!(row.damageDistance * row.damageDistance >= square && square > 0.0f)) continue;
        if (!(high >= player->pev->origin.z && player->pev->origin.z >= low)) continue;
        monster = Current(call, state);
        if (!monster) return false;
        player->TakeDamage(monster->pev, monster->pev, row.damage, DMG_BULLET);
        if (!Current(call, state)) return false;
        if (!handle.Get<CBaseEntity>()) continue;
        const auto direction = csol::scenario::zombi_boss::FastNormalize(Array(delta));
        const auto kick = csol::scenario::zombi_boss::ContactKick(direction[0], direction[1],
            lz::LandingKickSide, lz::LandingKickUp);
        if (!Step(call, state, ordinary->ApplyContactImpulse(call, handle, Vector(kick[0], kick[1], kick[2]), state->error),
            "LightZombie landing knockback failed")) return false;
    }
    return Current(call, state) != nullptr;
}

namespace
{
CSOLLightZombieBombResources BombResources(const std::shared_ptr<CCSOLScenarioRuntime>& runtime)
{
    const auto indices = runtime->session->Models().LightZombieBombModelIndices();
    return {indices[0], indices[1], indices[2]};
}
}

bool CCSOLLightZombieBehavior::ThrowBomb(CSOLMonsterSpawnCall& call, const StatePtr& state,
    const Vector& origin, const Vector& direction, float speed)
{
    // 10987BB0: CBomb::Create, then 113F8A00(1, 0, 0, 0) on the boss.
    const auto provider = m_services.lock();
    const auto runtime = provider ? provider->Runtime() : nullptr;
    const auto* row = Row(state);
    if (!runtime || !runtime->session || !row)
        return Current(call, state) ? Unsupported(call, state, "LightZombie bomb throw prerequisites") : false;
    const auto copy = *row;
    const bool thrown = CCSOLLightZombieBomb::Throw(runtime, call, origin, direction, speed, copy,
        BombResources(runtime), state->error);
    if (!Step(call, state, thrown, "LightZombie bomb throw failed")) return false;
    auto* monster = Current(call, state);
    if (!monster) return false;
    monster->SetBodygroup(1, 0);
    return Current(call, state) != nullptr;
}

bool CCSOLLightZombieBehavior::Explode(CSOLMonsterSpawnCall& call, const StatePtr& state, const Vector& point)
{
    // 109863D0 event 0: 10988C70(boss pev, boss pev, attachment 7).
    const auto provider = m_services.lock();
    const auto runtime = provider ? provider->Runtime() : nullptr;
    auto* monster = Current(call, state);
    if (!runtime || !monster) return monster ? Unsupported(call, state, "LightZombie explosion prerequisites") : false;
    const EHANDLE boss(monster);
    struct BossLive
    {
        CCSOLLightZombieBehavior* owner;
        CSOLMonsterSpawnCall* call;
        const StatePtr* state;
    } live{this, &call, &state};
    const bool exploded = CSOL_LightZombieExplosion(runtime, boss, boss, point, [](const void* context)
    {
        const auto& value = *static_cast<const BossLive*>(context);
        return value.owner->Current(*value.call, *value.state) != nullptr;
    }, &live, state->error);
    return Step(call, state, exploded || state->error.message.empty(), "LightZombie explosion failed");
}

bool CCSOLLightZombieBehavior::DropNuke(CSOLMonsterSpawnCall& call, const StatePtr& state, int& index)
{
    const auto provider = m_services.lock();
    const auto runtime = provider ? provider->Runtime() : nullptr;
    const auto* row = Row(state);
    index = 0;
    if (!runtime || !runtime->session || !row)
        return Current(call, state) ? Unsupported(call, state, "LightZombie nuke prerequisites") : false;
    const auto copy = *row;
    const bool dropped = CCSOLLightZombieNuke::Drop(runtime, call, copy, BombResources(runtime), index, state->error);
    return Step(call, state, dropped, "LightZombie nuke drop failed");
}

bool CCSOLLightZombieBehavior::Attachment(CSOLMonsterSpawnCall& call, const StatePtr& state, int index, Vector& origin)
{
    auto* monster = Current(call, state);
    if (!monster) return false;
    Vector angles;
    monster->GetAttachment(index, origin, angles); // 113F8490(index, &origin, &angles, 0)
    return Current(call, state) != nullptr;
}

bool CCSOLLightZombieBehavior::Relocation(CSOLMonsterSpawnCall& call, const StatePtr& state, Vector& point)
{
    // 109859A0
    auto* monster = Current(call, state);
    if (!monster || !g_engfuncs.pfnRandomFloat) return monster ? Unsupported(call, state, "LightZombie relocation random is unavailable") : false;
    auto& position = state->control->position;
    auto* target = state->control->target.Get<CBaseEntity>();
    Vector aim = target ? target->pev->origin : monster->pev->origin; // handle valid -> target, else self (vt128)
    // owner vt6C 11358FB0 adjusts aim.z.
    const auto& world = state->navigation->World();
    if (world.Generation() != position.worldGeneration) return Unsupported(call, state, "LightZombie navigation changed");
    float height = aim.z;
    if (world.SimpleGroundHeight(aim, height))
    {
        if (position.lastArea && position.lastArea->IsOverlapping(&aim))
            height = std::max(height, position.lastArea->GetZ(&aim));
        aim.z = height;
    }
    monster = Current(call, state);
    if (!monster) return false;
    const auto origin = Array(monster->pev->origin);
    const float distance = lz::RelocationDistance(Jumping(state), origin, Array(m_light->jumpDestination), Array(aim));
    const float high = lz::JumpRelocateFan * 0.5f;
    const float offset = RANDOM_FLOAT(-high, high);
    if (!Current(call, state)) return false;
    std::optional<lz::NavExtent> extent;
    if (auto* area = world.AreaAt(aim, 120.0f)) // 11348AB0(target, 120)
    {
        const auto& box = *area->GetExtent();
        const Vector* center = area->GetCenter();
        extent = lz::NavExtent{Array(box.lo), Array(box.hi), Array(*center)};
    }
    const auto result = lz::RelocationPoint(origin, Array(aim), distance, offset, monster->pev->angles.y, extent);
    point = Vector(result[0], result[1], result[2]);
    return Current(call, state) != nullptr;
}

bool CCSOLLightZombieBehavior::EndSkill(CSOLMonsterSpawnCall& call, const StatePtr& state)
{
    // 10A27670: with a row, 113E8190 under a temporarily zero host+1322, then
    // +1DD0 = now, +1DD8/+1DDC and +1DE4/+1DE8 = -1, type 0, row cleared.
    auto& control = *state->control;
    if (!control.row) return Current(call, state) != nullptr;
    const auto saved = state->interrupt;
    std::int16_t zero = 0;
    if (!Step(call, state, m_control->Interrupt(call, zero, state->error), "LightZombie skill end failed")) return false;
    state->interrupt = saved;
    auto* monster = Current(call, state);
    if (!monster) return false;
    monster->Animation().LockUntil(gpGlobals->time);
    control.clocks.selection.deadline = control.clocks.selection.startedAt = -1.0f;
    control.clocks.end.deadline = control.clocks.end.startedAt = -1.0f;
    monster->HostState().activeSkill = 0;
    monster->HostState().hasSkillRow = false;
    control.row.reset();
    return true;
}

bool CCSOLLightZombieBehavior::SectorDamage(CSOLMonsterSpawnCall& call, const StatePtr& state)
{
    // 10A21080 event 1000: 113E6670(1, 0, 0, 0, 0, -1.0).
    const auto services = m_services.lock();
    const auto runtime = services ? services->Runtime() : nullptr;
    const auto* row = Row(state);
    if (!runtime || !row) return Current(call, state) != nullptr;
    const auto copy = *row;
    return Step(call, state, CSOL_BossSector(runtime, call, copy, true, state->error), "LightZombie sector attack failed");
}

bool CCSOLLightZombieBehavior::FindTarget(CSOLMonsterSpawnCall& call, const StatePtr& state, bool& found)
{
    // 10A280D0: after the target clock, re-select only an invalid/dead target.
    found = false;
    auto& control = *state->control;
    if (gpGlobals->time > control.clocks.target.deadline)
    {
        auto* target = control.target.Get<CBaseEntity>();
        bool keep = ValidEntity(target);
        if (keep)
        {
            keep = target->IsAlive() != FALSE;
            if (!Current(call, state)) return false;
        }
        if (!keep && !Retarget(call, state)) return false;
    }
    found = control.target.Get<CBaseEntity>() != nullptr;
    return Current(call, state) != nullptr;
}

bool CCSOLLightZombieBehavior::SelectSkill(CSOLMonsterSpawnCall& call, const StatePtr& state, bool& selected)
{
    // 10A28760 (forced queue +1E5C and +1E70 have no writer: always empty).
    selected = false;
    auto* monster = Current(call, state);
    if (!monster) return false;
    auto& control = *state->control;
    if (monster->HostState().activeSkill != 0 || !(gpGlobals->time > control.clocks.selection.deadline)) return true;
    Start(control.clocks.selection, lz::SelectionInterval);
    const auto group = m_skills->Table().groups.find(monster->Type()->skill);
    if (group == m_skills->Table().groups.end()) return true;
    const float health = (monster->pev->health / monster->pev->max_health) * 100.0f;
    csol::scenario::BossSkillCandidates candidates;
    std::vector<EHANDLE> targets;
    for (const auto rowIndex : group->second)
    {
        const auto& row = m_skills->Table().rows[rowIndex];
        monster = Current(call, state);
        if (!monster) return false;
        if (!lz::RowAllowed(row.type, monster->pev->rendermode)) continue; // vt1E0 10985420
        if (!(gpGlobals->time > m_skills->State(rowIndex)->cooldownDeadline) ||
            !(health >= row.startHealthMin && health <= row.startHealthMax)) continue;
        for (int slot = 1; slot <= gpGlobals->maxClients; ++slot)
        {
            if (slot > 32) return Unsupported(call, state, "LightZombie client-slot limit changed during selection");
            auto* edict = INDEXENT(slot);
            monster = Current(call, state);
            if (!monster) return false;
            if (!edict || edict->free) continue;
            auto* player = dynamic_cast<CBasePlayer*>(CBaseEntity::Instance(edict));
            if (!player || static_cast<int>(player->m_iTeam) == monster->pev->team ||
                static_cast<std::uint32_t>(player->pev->flags) == 0x80000000u) continue;
            const EHANDLE handle(player);
            const bool alive = player->IsAlive() != FALSE;
            monster = Current(call, state);
            if (!monster) return false;
            auto* candidate = handle.Get<CBaseEntity>();
            if (!alive || !candidate) continue;
            const float distance = Square3(candidate->pev->origin - monster->pev->origin);
            if (!(distance >= row.startDistanceMinSquared && distance <= row.startDistanceMaxSquared)) continue;
            candidates.entries.push_back({rowIndex, slot});
            targets.push_back(handle);
            if (!candidates.priority)
            {
                candidates.total = std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(candidates.total) +
                    static_cast<std::uint32_t>(static_cast<std::int32_t>(row.ratio)));
                if (row.ratio == 255) candidates.priority = candidates.entries.size() - 1;
            }
        }
    }
    const auto random = candidates.NeedsRandom() ? std::optional<std::int32_t>(std::rand()) : std::nullopt;
    std::optional<csol::scenario::BossSkillCandidate> chosen;
    if (!m_skills->Choose(candidates, random, chosen, state->error)) return false;
    if (!chosen) return true;
    const auto entry = std::find_if(candidates.entries.begin(), candidates.entries.end(), [&](const auto& e)
        { return e.row == chosen->row && e.playerSlot == chosen->playerSlot; });
    const auto& target = targets[static_cast<std::size_t>(entry - candidates.entries.begin())];
    monster = Current(call, state);
    if (!monster || !target.Get<CBaseEntity>()) return monster != nullptr;
    // Commit: target, host+12B4 type, row cooldown/clocks, host+1328 row, startMsg.
    control.target = target;
    const auto& row = m_skills->Table().rows[chosen->row];
    monster->HostState().activeSkill = row.type;
    if (!m_skills->CommitSelection(chosen->row, gpGlobals->time, control.clocks)) return false;
    control.row = chosen->row;
    monster->HostState().hasSkillRow = true;
    if (row.startMessage != -1)
    {
        const auto services = m_services.lock();
        auto ordinary = services ? services->Ordinary() : nullptr;
        if (!ordinary) return false;
        const bool sent = ordinary->Messages().SendBossSkillStart(row.startMessage);
        if (!Current(call, state)) return false;
        if (!sent) return Unsupported(call, state, "LightZombie skill-start message failed");
    }
    selected = true;
    return Current(call, state) != nullptr;
}

bool CCSOLLightZombieBehavior::UseSkill(CSOLMonsterSpawnCall& call, const StatePtr& state, bool& used)
{
    // 10A29600
    used = false;
    auto& control = *state->control;
    if (!control.row) return Current(call, state) != nullptr;
    auto* target = control.target.Get<CBaseEntity>();
    bool live = ValidEntity(target);
    if (live)
    {
        live = target->IsAlive() != FALSE;
        if (!Current(call, state)) return false;
    }
    if (!live)
    {
        if (gpGlobals->time > control.clocks.startCheck.deadline)
        {
            state->interrupt = -1; // host+1322, then v1BC 113E8190
            return Step(call, state, InterruptSkill(call, state), "LightZombie interruption failed");
        }
        if (!Retarget(call, state)) return false;
        used = true;
        return Current(call, state) != nullptr;
    }
    const auto begin = BeginSkill(call, state); // v1B4 113E4A40
    if (begin == CSOLBossBeginResult::Cancelled) return false;
    if (!Step(call, state, begin != CSOLBossBeginResult::Failed, "LightZombie skill begin failed")) return false;
    auto* monster = Current(call, state);
    if (!monster) return false;
    if (begin == CSOLBossBeginResult::Started) m_light->board.SetInt("next_skill", monster->HostState().activeSkill);
    used = true;
    return true;
}

bool CCSOLLightZombieBehavior::FindPath(CSOLMonsterSpawnCall& call, const StatePtr& state, bool& found)
{
    // 10A278C0
    found = false;
    auto& control = *state->control;
    auto* target = control.target.Get<CBaseEntity>();
    if (!ValidEntity(target)) return Current(call, state) != nullptr;
    const bool alive = target->IsAlive() != FALSE;
    if (!Current(call, state)) return false;
    target = control.target.Get<CBaseEntity>();
    if (!alive || !target) return true;
    const bool player = target->IsPlayer() != FALSE;
    auto* monster = Current(call, state);
    target = control.target.Get<CBaseEntity>();
    if (!monster || !target) return monster != nullptr;
    Vector goal = target->pev->origin;
    if (player && !(monster->pev->maxspeed < 300.0f) && monster->HostState().activeSkill != 1)
    {
        const float lead = (((monster->pev->maxspeed - 300.0f) * 0.011111111380159855f) * 0.2f) + 0.30000001192092896f;
        goal = Vector(lead * target->pev->velocity.x + target->pev->origin.x,
            lead * target->pev->velocity.y + target->pev->origin.y,
            lead * target->pev->velocity.z + target->pev->origin.z);
    }
    if (!Chase(call, state, goal)) return false;
    found = true;
    return true;
}

bool CCSOLLightZombieBehavior::UpdateFlight(CSOLMonsterSpawnCall& call, const StatePtr& state,
    CCSOLOrdinaryMonsterServices& ordinary)
{
    // F4 10A29160
    auto* monster = Current(call, state);
    if (!monster) return false;
    auto& control = *state->control;
    auto& position = control.position;
    if (!(gpGlobals->time > control.movement.deadline)) return true; // +1D84
    const auto* appearance = csol::scenario::FindMonsterAppearance(monster->Type()->appearance);
    if (!appearance) return Unsupported(call, state, "LightZombie appearance is unknown");
    const auto& world = state->navigation->World();
    if (world.Generation() != position.worldGeneration) return Unsupported(call, state, "LightZombie navigation changed");
    // vt34 / vtFC 11358670 (feet, 300 deg/s, 0.05 dead zone) / vt28.
    if (position.faceRequested)
    {
        const Vector feet = Feet(*monster);
        Vector delta = position.faceGoal - feet;
        const float length = static_cast<float>(std::sqrt(static_cast<double>(delta.y * delta.y + delta.x * delta.x)));
        if (!std::isfinite(length)) return Unsupported(call, state, "LightZombie face goal is not finite");
        const Vector2D direction = length > 0 ? Vector2D(delta.x / length, delta.y / length) : Vector2D(1, 0);
        position.motion.facingDirection = direction;
        // 1133C2F0/1133C3F0 via vt7C (moveYaw); vt104 107B60C0 returns 1.0.
        float cosine{}, sine{};
        if (!CSOL_MonsterHeading(position.motion.moveYaw, cosine, sine))
            return Unsupported(call, state, "LightZombie face heading failed");
        float side = direction.x * -sine + direction.y * cosine;
        const float along = direction.x * cosine + direction.y * sine;
        bool done{};
        if (along < 0.0f) side = side >= 0.0f ? 1.0f : -1.0f;
        else if (std::fabs(side) < 0.05f) done = true;
        if (done) position.faceRequested = false;
        else
        {
            const float yaw = static_cast<float>(static_cast<double>(FrameInterval * 300.0f * side) + position.motion.moveYaw);
            if (!std::isfinite(yaw)) return Unsupported(call, state, "LightZombie face yaw is not finite");
            monster->pev->angles.y = position.motion.moveYaw = yaw;
            position.motion.turnSide = side;
        }
    }
    monster->pev->angles.x = 0;
    monster->pev->angles.z = 0;
    auto& light = *m_light;
    if (Jumping(state))
    {
        // 10A291F7..10A292F4 / 10A292FA: flight toward +1BE4, then land.
        const auto flight = lz::JumpStep(Array(light.jumpDestination), Array(Feet(*monster)), light.jumpProgress,
            light.jumpStep, light.jumpSpeed, light.jumpThreshold);
        if (!Finite(Vector(flight.velocity.data()))) return Unsupported(call, state, "LightZombie jump velocity is not finite");
        monster->pev->velocity = Vector(flight.velocity.data());
        light.jumpProgress = flight.progress;
        if (flight.landed)
        {
            light.jumpDestination.x = -99999.0f;
            if (!Halt(call, state)) return false;
            light.board.SetInt("IsJumpEnd", 1);
        }
        return Current(call, state) != nullptr;
    }
    // 10A29328: area lookup (no overlap shortcut, no 10 s expiry), route, chase velocity.
    if (auto* area = world.AreaAt(monster->pev->origin, 120.0f)) position.lastArea = area;
    const Vector feet = Feet(*monster);
    if (!(Square3(feet - position.destination) < 400.0f) || position.follower.HasRoute()) // vt2C(20) / +1B1C
    {
        const auto tick = position.routeTick++;
        const Vector base = monster->pev->basevelocity;
        if ((tick & 1) && !position.follower.HasRoute() && position.destination.x != -99999.0f &&
            base.y * base.y + base.x * base.x < 100.0f)
        {
            position.follower.Build(call, world, feet, position.destination, false, state->navigation->ClimberLadders());
            if (!Current(call, state)) return false;
        }
        if (position.destination.x != -99999.0f)
        {
            const auto follow = position.follower.Advance(call, world, *appearance, position.lastArea,
                position.motion, FrameInterval, monster->Type()->skill, true);
            if (!Current(call, state) || follow == CSOLMonsterFollowResult::Cancelled) return false;
            if (follow == CSOLMonsterFollowResult::Failed) return Unsupported(call, state, "LightZombie route advance failed");
        }
        if (position.motion.moveType == 0) position.follower.ResetStuck();
    }
    monster = Current(call, state);
    if (!monster) return false;
    const auto planar = csol::scenario::teddy::ChaseVelocity({position.motion.velocity.x, position.motion.velocity.y},
        monster->pev->maxspeed);
    if (!std::isfinite(planar[0]) || !std::isfinite(planar[1])) return Unsupported(call, state, "LightZombie chase velocity is not finite");
    position.motion.velocity = Vector2D(planar[0], planar[1]);
    monster->pev->velocity.x = planar[0];
    monster->pev->velocity.y = planar[1];
    position.moveFlags = 0; // +2A8
    (void)ordinary;
    return true;
}

bool CCSOLLightZombieBehavior::UpdateTree(CSOLMonsterSpawnCall& call, const StatePtr& state)
{
    // 140 109887B0 -> 10A29100: 194 10A28D60 (1DC jitter 10A28E60, tree tick),
    // 18C 10A28F40; then the Hide fade-in tail.
    auto& light = *m_light;
    if (light.ticking) return Unsupported(call, state, "LightZombie tree re-entered");
    struct Busy { bool& flag; explicit Busy(bool& f) : flag(f) { flag = true; } ~Busy() { flag = false; } } busy(light.ticking);
    light.jitter = static_cast<float>(std::rand() % 30) * 0.033333335071802139f;
    CSOLLightZombieContext context{this, &call, state, m_light};
    light.tree->Tick(context);
    if (!context.ok || !Current(call, state) || !state->error.message.empty()) return false;
    if (!light.board.Consistent()) return Unsupported(call, state, "LightZombie blackboard key used with two types");
    return UpdateAnimation(call, state) && UpdateFadeIn(call, state);
}

bool CCSOLLightZombieBehavior::UpdateAnimation(CSOLMonsterSpawnCall& call, const StatePtr& state)
{
    // 18C 10A28F40 (D0 deltaX/deltaY at +2B4/+2B8).
    auto* monster = Current(call, state);
    if (!monster) return false;
    if (!(gpGlobals->time >= monster->Animation().LockedUntil())) return true; // +1DD0
    using csol::scenario::MonsterSequence;
    const auto& sequences = state->control->spawn->sequences;
    const auto& control = *state->control;
    const float square = control.deltaX * control.deltaX + control.deltaY * control.deltaY;
    struct Reset { CCSOLLightZombieBehavior* owner; CSOLMonsterSpawnCall* call; StatePtr state; } reset{this, &call, state};
    const auto plain = [&](int sequence, bool force)
    {
        auto* current = Current(call, state);
        if (!current) return false;
        return Step(call, state, current->Animation().SetSequenceGuarded(*current, sequence, force, [](void* value)
        {
            const auto& c = *static_cast<Reset*>(value);
            return CSOL_ResetMonsterSequenceInfo(*c.call, [](const void* value)
            { const auto& c = *static_cast<const Reset*>(value); return c.owner->Current(*c.call, c.state) != nullptr; }, &c);
        }, &reset), "LightZombie locomotion sequence could not be set");
    };
    if (square > 400.0f)
    {
        if (!plain(sequences[MonsterSequence::Run], false)) return false;
        const float rate = static_cast<float>(std::sqrt(static_cast<double>(square))) * 0.029999999329447746f + 0.4000000059604645f;
        monster = Current(call, state);
        if (!monster) return false;
        monster->pev->framerate = rate < 1.0f ? rate : 1.0f;
        return true;
    }
    if (square > 0.0f)
    {
        if (!plain(sequences[MonsterSequence::Walk], false)) return false;
        monster = Current(call, state);
        if (!monster) return false;
        monster->pev->framerate = static_cast<float>(std::sqrt(static_cast<double>(square))) * 0.0996000021696091f + 0.4000000059604645f;
        return true;
    }
    const float side = control.position.motion.turnSide; // +1BA8
    if (control.position.faceRequested && side != 0.0f)
        return plain(0.0f > side ? sequences[MonsterSequence::TurnRight] : sequences[MonsterSequence::TurnLeft], false);
    const auto cached = monster->Animation().CachedSequence(); // host+1324
    const bool force = (cached == sequences[MonsterSequence::TurnRight] || cached == sequences[MonsterSequence::TurnLeft]) &&
        cached != sequences[MonsterSequence::Idle];
    return plain(sequences[MonsterSequence::Idle], force);
}

bool CCSOLLightZombieBehavior::UpdateFadeIn(CSOLMonsterSpawnCall& call, const StatePtr& state)
{
    // 109887B0 tail: rendermode 4, +1E88 != -1 and passed.
    auto* monster = Current(call, state);
    if (!monster) return false;
    auto& light = *m_light;
    if (monster->pev->rendermode != 4 || !lz::FadeInDue(light.reappear, gpGlobals->time)) return true;
    const auto fade = lz::HideFadeIn(monster->pev->renderamt);
    monster->pev->renderamt = fade.amount;
    monster->pev->renderfx = 22;
    if (!fade.finished) return true;
    if (!RestoreRender(call, state)) return false;
    light.reappear = -1.0f;
    return true;
}

void CCSOLLightZombieBehavior::Think(CCSOLScenarioMonster& entity)
{
    // CMonster think: shared frozen/animation stages, then D4 (F4 + 140) and
    // the 0.1 s D0 deltas (13C is ret 4), then ambient/status/gait.
    const auto provider = m_services.lock();
    auto services = provider ? provider->Ordinary() : nullptr;
    auto state = m_state;
    if (!services || !services->OwnerCurrent() || !state || state->thinking || !state->error.message.empty() ||
        !gpGlobals || !m_light || !m_light->tree) return;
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
                struct ResetContext { CCSOLLightZombieBehavior* owner; CSOLMonsterSpawnCall* call; StatePtr state; };
                ResetContext context{this, &call, state};
                const bool reset = CSOL_ResetMonsterSequenceInfo(call, [](const void* pointer)
                {
                    const auto& context = *static_cast<const ResetContext*>(pointer);
                    return context.owner->Current(*context.call, context.state) != nullptr;
                }, &context);
                if (!Step(call, state, reset, "LightZombie thaw sequence reset failed")) return;
            }
        }
        if (gpGlobals->time > state->control->spawn->animationAt)
        {
            monster = Current(call, state);
            if (monster->HostState().frozenRemaining > 0) monster->pev->framerate = 0;
            else monster->StudioFrameAdvance(0);
            struct EventContext { CCSOLLightZombieBehavior* owner; CSOLMonsterSpawnCall* call; StatePtr state; };
            EventContext context{this, &call, state};
            const bool dispatched = CSOL_DispatchMonsterAnimationEvents(call, [](const void* pointer)
            {
                const auto& context = *static_cast<const EventContext*>(pointer);
                return context.owner->Current(*context.call, context.state) != nullptr;
            }, &context);
            if (!Step(call, state, dispatched, "LightZombie animation events failed")) return;
            state->control->spawn->animationAt = gpGlobals->time + FrameInterval;
        }
        monster = Current(call, state);
        if (!monster) return;
        if (monster->HostState().frozenRemaining <= 0)
        {
            const auto behavior = services->Deaths().BeginBehavior(*monster);
            if (!Step(call, state, behavior.has_value(), "LightZombie behavior death scope failed")) return;
            bool moved = true;
            bool cancelled = false;
            try
            {
                if (monster->pev->deadflag != DEAD_DEAD)
                    moved = UpdateFlight(call, state, *services) && UpdateTree(call, state);
                cancelled = Current(call, state) == nullptr;
            }
            catch (...)
            {
                if (Current(call, state)) state->error.message = "LightZombie position callback threw";
                moved = false;
            }
            const bool ended = services->Deaths().EndBehavior(*behavior);
            if (cancelled) return;
            if (!Step(call, state, ended && moved, "LightZombie position update failed")) return;
        }
        if (state->control->spawn->updateAt > gpGlobals->time) return;
        state->control->spawn->updateAt = gpGlobals->time + 0.1f;
        monster = Current(call, state);
        if (!monster) return;
        if (monster->HostState().frozenRemaining <= 0 && cv_hostage_stop.value <= 0)
        {
            // D0 11399D20: deltas only; 13C 10611F70 returns immediately.
            auto& control = *state->control;
            control.deltaX = monster->pev->origin.x - state->previousOrigin.x;
            control.deltaY = monster->pev->origin.y - state->previousOrigin.y;
            state->previousOrigin = monster->pev->origin;
        }
        UpdateAmbientAndEffects(call, state, *services);
    }
    catch (...)
    {
        if (Current(call, state)) state->error.message = "LightZombie Think callback threw";
    }
}

void CCSOLLightZombieBehavior::Touch(CCSOLScenarioMonster& entity, CBaseEntity* other)
{
    // E0 10987080, falling back to the base2 10A28260 for non-players.
    const auto provider = m_services.lock();
    auto services = provider ? provider->Ordinary() : nullptr;
    auto state = m_state;
    if (!other || !services || !services->OwnerCurrent() || !state || !gpGlobals || !state->error.message.empty()) return;
    CSOLMonsterSpawnCall call(services->Map(), services->Pool(), services->Deaths(), entity, this, services);
    const EHANDLE target(other);
    const auto current = [&]() -> CCSOLScenarioMonster*
    {
        auto* monster = Current(call, state);
        return monster && target.Get<CBaseEntity>() ? monster : nullptr;
    };
    auto* monster = current();
    if (!monster) return;
    try
    {
        if (auto* player = dynamic_cast<CBasePlayer*>(other)) // RTTI 11EF69FC
        {
            const float feet = Feet(*monster).z; // v84 + 8
            const float top = (player->pev->origin.z + player->pev->maxs.z) + 10.0f;
            const float bottom = (player->pev->origin.z + player->pev->mins.z) + 10.0f;
            if (top > feet && feet > bottom)
            {
                // vt17 TakeDamage(host pev, host pev, 99999, 0, info); the CSO
                // info argument has no ReGameDLL counterpart.
                player->TakeDamage(monster->pev, monster->pev, 99999.0f, 0);
                monster = current();
                if (!monster) return;
            }
            monster->pev->flags &= ~FL_ONGROUND; // 10987160
            return;
        }
        // 10A28260 (touch-10a28260.asm): IsPlayer non-CBasePlayer is not reachable here.
        if (other->IsPlayer() != FALSE)
        {
            Unsupported(call, state, "LightZombie base touch for a non-CBasePlayer player is not reconstructed");
            return;
        }
        if (!current()) return;
        const int classification = target.Get<CBaseEntity>()->Classify();
        monster = current();
        if (!monster) return;
        if (classification == 17)
        {
            auto* victim = dynamic_cast<CCSOLScenarioMonster*>(target.Get<CBaseEntity>());
            // 113800F0: a Boss (type skill >= 1000) is not crushed; 11380720 otherwise.
            if (victim && victim != monster && victim->pev->deadflag != DEAD_DEAD &&
                victim->Pool() == &services->Pool() && victim->Pool()->Borrowed(*victim) &&
                victim->Type() && victim->Type()->skill < 1000 && victim->Type()->eventClass <= 149)
            {
                const auto runtime = provider->Runtime();
                if (!runtime || !runtime->gameplay) return;
                const auto* spawn = runtime->gameplay->Factory().State(*victim);
                if (!(spawn && spawn->goldenType))
                {
                    CSOLMonsterDeathArguments arguments;
                    const auto result = services->Deaths().Request(*victim, arguments);
                    if (result == CSOLDeathRequestResult::Failed && current())
                    { state->error.message = "LightZombie contact death request failed"; return; }
                }
            }
            monster = current();
            if (!monster) return;
        }
        // 10A2835F: host+12B0 (type id) == 0x8084 keeps FL_ONGROUND; 31500 does not.
        monster->pev->flags &= ~FL_ONGROUND;
        // 10A2837E: contact damage only while +12B4 type, +1328 row, Classify 17
        // and now <= +1E14. Non-player contact damages nobody; the type-2 kick
        // has no 31500 row.
    }
    catch (...)
    {
        if (Current(call, state)) state->error.message = "LightZombie Touch callback threw";
    }
}

bool CCSOLLightZombieBehavior::BeforeDeath(CSOLMonsterDeathCall& call, csol::scenario::ConfigError& error)
{
    if (!CCSOLZombiBossBehavior::BeforeDeath(call, error)) return false; // 113EC740
    auto* monster = call.Current();
    if (!monster || !monster->Type()) return false;
    // 10985510 tail: skin 1, vt130 render restore, every lightzb_bomb Killed(0, 0).
    monster->pev->skin = 1;
    const auto& type = *monster->Type();
    monster->pev->rendercolor = Vector(type.color.data());
    monster->pev->rendermode = static_cast<int>(type.column21[0]);
    monster->pev->renderfx = static_cast<int>(type.column21[1]);
    monster->pev->renderamt = type.column21[2];
    // 1152E590 walks from each killed bomb; Killed only marks FL_KILLME, so the
    // edict stays valid as the search start.
    for (edict_t* found = FIND_ENTITY_BY_STRING(nullptr, "classname", "lightzb_bomb"); !FNullEnt(found);
         found = FIND_ENTITY_BY_STRING(found, "classname", "lightzb_bomb"))
    {
        if (auto* bomb = CBaseEntity::Instance(found)) bomb->Killed(nullptr, GIB_NORMAL); // vt84(0, 0)
        if (!call.Current()) return false;
    }
    return call.Current() != nullptr;
}
