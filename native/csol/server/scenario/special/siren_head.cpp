// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "../../ammo_enchant_combat.h"
#include "siren_head.h"
#include "../../ammo_enchant_player.h"
#include "siren_terrain.h"
#include "special_combat.h"
#include "../../../scenario/custom/siren_wave.hpp"
#include "../../../scenario/custom/siren_shock.hpp"
#include "../core/game_rules_gate.h"
#include "../core/scenario_drops.h"
#include "../core/scenario_entity_lookup.h"
#include "../core/scenario_gameplay.h"
#include "../core/scenario_runtime.h"
#include "../core/scenario_player_runtime.h"
#include "../../scenario_character_skills/elite_manager.hpp"
#include "../monsters/scenario_monster_follow.h"
#include <algorithm>
#include <bit>
#include <cmath>

namespace
{
using namespace csol::siren;
namespace wave = csol::siren_wave;
using csol::special::Survivor;
constexpr float ThinkInterval = .075f;
constexpr float GrabRange = 145.f;
constexpr float GrabWindup = .55f;
constexpr float GrabLock = .2f;
constexpr float GrabTravel = 120.f;

float PostureRate(const Clip& clip, bool rising)
{
    return (rising ? -1.f / 1.1f : 1.f / .8f) * clip.last / clip.fps;
}

bool CanGrasp(const CBasePlayer& player)
{
    return player.pev->movetype == MOVETYPE_WALK && player.pev->takedamage != DAMAGE_NO &&
        !(player.pev->flags & (FL_GODMODE | FL_FROZEN));
}

const csol::scenario::MonsterType SirenType{.id = -683, .appearance = "siren_head",
    .attackDamage = 48, .health = 12000, .bonusMoney = 6500, .priority = 3, .propensity = 1};
// NAV areas describe human passages. The lower-body hull follows the route,
// then the terrain query decides which posture can take the next step.
constexpr csol::scenario::MonsterAppearance RouteHull{.name = "siren_head", .model = Model,
    .mins = {-16,-16,0}, .maxs = {16,16,36}, .centroidZ = 18, .eyesZ = 24};

bool Visible(CSOLMonsterSpawnCall& call, CCSOLScenarioMonster& self, CBasePlayer& player,
             const Vector& from, const Vector& to)
{
    TraceResult tr{};
    UTIL_TraceLine(from,to,dont_ignore_monsters,dont_ignore_glass,self.edict(),&tr);
    return call.Current() && !tr.fStartSolid && !tr.fAllSolid &&
        (tr.flFraction >= 1 || tr.pHit == player.edict());
}

// Sample the two authored attachments at the actual release frame, even if
// the AI tick advanced past it. All occlusion work is done once per cast.
void EmitWave(CSOLMonsterSpawnCall& call, CCSOLScenarioMonster& self, const ModelData& model, const csol::raid::Horns& state)
{
    if (!model.waveMessage) return;
    const auto& clip = model.clips[Shockwave];
    const auto current = [&] { return call.Current() && self.pev->deadflag == DEAD_NO &&
        self.pev->sequence == clip.sequence; };
    const float originalFrame = self.pev->frame;
    const float yaw = self.pev->angles.y;
    const Vector center = self.pev->origin + Vector(0,0,wave::SourceHeight);
    const auto targets = wave::WorldOutline({center.x,center.y,center.z}, yaw);
    std::array<Vector, wave::Horns> horns;
    self.pev->frame = float(clip.strike) * 256.f / clip.last;
    for (int h = 0; h < wave::Horns; ++h)
    {
        GET_ATTACHMENT(self.edict(), h, horns[h], nullptr);
        if (!current()) return;
    }
    self.pev->frame = originalFrame;
    std::array<std::array<int, wave::Samples>, wave::Horns> reach{};
    for (int h = 0; h < wave::Horns; ++h)
    {
        if (!std::isfinite(horns[h].LengthSquared())) return;
        if (!state.Intact(h)) continue;
        TraceResult throat{};
        UTIL_TraceLine(center, horns[h], dont_ignore_monsters, dont_ignore_glass, self.edict(), &throat);
        if (!current()) return;
        if (throat.fStartSolid || throat.fAllSolid || throat.flFraction < 1) continue;
        for (int i = 0; i < wave::Samples; ++i)
        {
            TraceResult tr{};
            UTIL_TraceLine(horns[h], Vector(targets[i].data()), dont_ignore_monsters,
                           dont_ignore_glass, self.edict(), &tr);
            if (!current()) return;
            if (!tr.fAllSolid && !tr.fStartSolid)
                reach[h][i] = int(255.f * std::clamp(tr.flFraction,0.f,state.Range(1.f)));
        }
    }
    MESSAGE_BEGIN(MSG_PAS, model.waveMessage, center);
    for (const Vector& p : {center, horns[0], horns[1]})
        for (int axis = 0; axis < 3; ++axis) WRITE_LONG(std::bit_cast<std::int32_t>(p[axis]));
    WRITE_LONG(std::bit_cast<std::int32_t>(yaw));
    for (const auto& limits : reach)
        for (int limit : limits) WRITE_BYTE(limit);
    MESSAGE_END();
}

bool TouchArm(const Vector& a, const Vector& b, const Vector& lo, const Vector& hi, Vector& at)
{
    const Vector delta = b-a;
    float enter = 0, leave = 1;
    for (int axis = 0; axis < 3; ++axis)
    {
        const float low = lo[axis]-8-a[axis], high = hi[axis]+8-a[axis];
        if (std::abs(delta[axis]) < .0001f)
        {
            if (low > 0 || high < 0) return false;
            continue;
        }
        const float t0 = low/delta[axis], t1 = high/delta[axis];
        enter = std::max(enter, std::min(t0,t1));
        leave = std::min(leave, std::max(t0,t1));
        if (enter > leave) return false;
    }
    for (int axis = 0; axis < 3; ++axis) at[axis] = std::clamp(a[axis]+enter*delta[axis], lo[axis], hi[axis]);
    return true;
}

bool InSweep(CSOLMonsterSpawnCall& call, CCSOLScenarioMonster& self, const ModelData& model,
             CBasePlayer& player, int first, int past)
{
    const Vector p = self.pev->origin, f = Facing(self.pev->angles.y), offset = player.pev->origin-p;
    const Vector lo = player.pev->mins, hi = player.pev->maxs;
    const float margin = 8 + std::max({-lo.x,-lo.y,hi.x,hi.y}) * (std::abs(f.x)+std::abs(f.y));
    const float x = DotProduct(offset, f), y = -offset.x*f.y + offset.y*f.x;
    if (x < model.armMin.x-margin || x > model.armMax.x+margin || y < model.armMin.y-margin ||
        y > model.armMax.y+margin || offset.z+hi.z < model.armMin.z-8 || offset.z+lo.z > model.armMax.z+8)
        return false;
    const Vector worldLo = player.pev->origin+lo, worldHi = player.pev->origin+hi;
    for (int i = first; i < past; ++i)
    {
        Vector a = FromLocal(p, f, model.arm[i][0]);
        for (int part = 1; part <= 2; ++part)
        {
            const Vector b = FromLocal(p, f, model.arm[i][part]);
            Vector contact;
            if (TouchArm(a,b,worldLo,worldHi,contact))
            {
                if (Visible(call,self,player,Vector(p.x,p.y,contact.z),contact) &&
                    Visible(call,self,player,a,contact)) return true;
                if (!call.Current()) return false;
            }
            a = b;
        }
    }
    return false;
}

class SirenBehavior final : public csol::special::Combat
{
public:
    SirenBehavior(const std::shared_ptr<CCSOLScenarioRuntime>& runtime, const ModelData& model)
        : Combat(runtime), model_(model) {}
    ~SirenBehavior() override { ReleaseGrip(); }
    bool Charging() const
    { return pose_ == Shockwave && !struck_ && frame_ < model_.clips[Shockwave].strike; }
    void Interrupt(CCSOLScenarioMonster& self)
    {
        if (Charging() && gpGlobals && self.pev->deadflag == DEAD_NO && self.pev->health > 0)
            Begin(self, Flinch, gpGlobals->time);
    }
    void MarkHorn(entvars_t* actor,const Vector& point,const Vector& direction,float weight,float prior);
    void Think(CCSOLScenarioMonster& self) override;
    bool Start(CSOLMonsterSpawnCall& call, CCSOLScenarioMonster& self);
private:
    void Counter(CCSOLScenarioMonster&,CBasePlayer*,float&,float,csol::raid::Type,bool,bool,bool) override;
    struct Pellets
    {
        entvars_t* actor{};
        float time{},total{},horn[2]{};
    } pellets_;
    csol::raid::Horns horns_;
    Vector mouth_[2]{};
    bool markers_{},pendingDrop_{};
    float nextMarker_{};
    void Injured(CCSOLScenarioMonster& self, CBasePlayer*, float now, float) override;
    void Die(CCSOLScenarioMonster& self, const std::shared_ptr<CCSOLScenarioRuntime>& runtime,
             const CSOLMonsterDeathArguments& args) override;
    void Begin(CCSOLScenarioMonster& self, Pose pose, float now, float frame = 0, bool rise = false);
    void RenderFrame(CCSOLScenarioMonster& self, float now, float rate) const;
    void Resize(CCSOLScenarioMonster& self, float standing) const;
    bool Cues(CSOLMonsterSpawnCall& call, CCSOLScenarioMonster& self, float until);
    void Attack(CSOLMonsterSpawnCall& call, CCSOLScenarioMonster& self, int first = 0, int past = 0);
    CBasePlayer* Select(CSOLMonsterSpawnCall& call, const CCSOLScenarioNavWorld& world, float now);
    void Move(CSOLMonsterSpawnCall& call, CCSOLScenarioMonster& self, const CCSOLScenarioNavigation& nav,
              CBasePlayer& target, float now, float dt);
    bool FollowBrushEnd(CSOLMonsterSpawnCall&, CCSOLScenarioMonster&, CBasePlayer&, float stride, float now, float dt);
    bool TryRise(CSOLMonsterSpawnCall& call, CCSOLScenarioMonster& self, float now, float travel = 0);
    bool RecoverySiteFits(CSOLMonsterSpawnCall&, const Vector& from, Vector& to) const override;
    float RecoveryWalk(CSOLMonsterSpawnCall&, const Vector& direction, float stride) override;
    void WalkFrame(CSOLMonsterSpawnCall&, CCSOLScenarioMonster&, Pose gait, float now, float distance, float dt);
    void Blocked(const CCSOLScenarioNavWorld& world, const Vector& feet, float now,
                 const CSOLNavBlockedEdge* failed = nullptr);
    bool HandPath(CSOLMonsterSpawnCall&, CCSOLScenarioMonster&, CBasePlayer&) const;
    void Reach(CSOLMonsterSpawnCall&, CCSOLScenarioMonster&, CBasePlayer&, float dt, float steering);
    bool TouchesPalm(const CCSOLScenarioMonster& self, const CBasePlayer& player) const;
    void GrabTick(CSOLMonsterSpawnCall& call, CCSOLScenarioMonster& self, float now, float elapsed);
    void ReleaseGrip();
    EHANDLE graspTarget_;
    Vector holdOffset_{};
    int graspLife_{};
    float nextGrab_{}, grabTravel_{};
    bool held_{}, missedGrab_{};

    const ModelData& model_;
    CCSOLMonsterPathFollower path_;
    Vector routeEnd_{};
    std::optional<Vector> portal_;
    struct BrushPath { EHANDLE brush; Vector lo, hi, entry, exit; int axis; float sign; bool pastEnd; };
    std::optional<BrushPath> brushPath_;
    float nextBrushCheck_{}, nextCorridorCheck_{};
    Vector corridorGoal_{};
    std::optional<Vector> corner_, stance_;
    bool directPursuit_{};
    std::array<CSOLNavBlockedEdge, 4> excluded_{};
    std::size_t excludeCount_{}, nextEdge_{};
    Pose pose_{Walk};
    struct LowPassage { Vector position, facing; };
    std::optional<LowPassage> lowPassage_;
    bool rising_{}, struck_{};
    int nextCue_{}, armSample_{};
    std::uint32_t swingHits_{};
    float frame_{}, clock_{}, nextTarget_{}, nextRoute_{}, nextShock_{}, nextFlinch_{}, removeAt_{}, forgetEdges_{};
};

void SirenBehavior::RenderFrame(CCSOLScenarioMonster& self, float now, float rate) const
{
    self.pev->frame = std::clamp(frame_ * 256.f / model_.clips[pose_].last, 0.f, 255.f);
    self.pev->animtime = now;
    self.pev->framerate = rate;
}

void SirenBehavior::Begin(CCSOLScenarioMonster& self, Pose pose, float now, float frame, bool rise)
{
    markers_=false;
    pellets_={};
    pose_ = pose;
    frame_ = frame;
    clock_ = now;
    rising_ = rise;
    nextCue_ = armSample_ = 0;
    swingHits_ = 0;
    struck_ = false;
    self.pev->sequence = model_.clips[pose].sequence;
    const bool gait = pose == Walk || pose == Crouch;
    if (!gait)
    {
        brushPath_.reset();
        corner_.reset();
        stance_.reset();
        directPursuit_ = false;
        nextCorridorCheck_ = now;
    }
    if (!gait && pose != Sit) recovery_.Resume();
    float rate = gait ? 0.f : 1.f;
    const auto& clip = model_.clips[pose];
    if (pose == Sit) rate = PostureRate(clip,rise);
    if (pose == Grab)
    {
        rate = model_.graspFrame / (GrabWindup * clip.fps);
        self.pev->nextthink = now + 1.f / clip.fps;
    }
    RenderFrame(self, now, rate);
}

void SirenBehavior::Resize(CCSOLScenarioMonster& self, float standing) const
{
    const Vector f = Facing(self.pev->angles.y);
    const auto& lo = model_.hullMin;
    const auto& hi = model_.hullMax;
    const Vector side(-f.y, f.x, 0);
    Vector mins(-16,-16,0), maxs(16,16,36);
    for (int axis = 0; axis < 2; ++axis)
    {
        const float back = std::min(f[axis]*lo.x,f[axis]*hi.x) + std::min(side[axis]*lo.y,side[axis]*hi.y);
        const float front = std::max(f[axis]*lo.x,f[axis]*hi.x) + std::max(side[axis]*lo.y,side[axis]*hi.y);
        mins[axis] += (back+16)*standing;
        maxs[axis] += (front-16)*standing;
    }
    maxs.z += (model_.standMax.z-36)*standing;
    if (self.pev->mins != mins || self.pev->maxs != maxs) UTIL_SetSize(self.pev, mins, maxs);
}

bool SirenBehavior::Start(CSOLMonsterSpawnCall& call, CCSOLScenarioMonster& self)
{
    const Vector f = Facing(self.pev->angles.y);
    Terrain terrain{call, self.edict(), model_};
    Vector feet = self.pev->origin;
    if (!terrain.Footing(feet) || !terrain.Duck(feet,feet)) return false;
    const auto passage = terrain.Passage(feet,f,true);
    if (!call.Current() || passage == Clearance::SideBlocked) return false;
    const bool standing = passage == Clearance::Open;
    Resize(self, standing ? 1 : 0);
    if (!call.Current()) return false;
    UTIL_SetOrigin(self.pev, feet);
    if (!call.Current() || !self.RefreshTraceHull() || !call.Current()) return false;
    Begin(self,standing ? Walk : Crouch,gpGlobals->time);
    recovery_.Placed(feet);
    self.SetThink(&CCSOLScenarioMonster::BehaviorThink);
    self.pev->nextthink = gpGlobals->time + ThinkInterval;
    return true;
}

bool SirenBehavior::Cues(CSOLMonsterSpawnCall& call, CCSOLScenarioMonster& self, float until)
{
    const auto pose = pose_;
    const auto& clip = model_.clips[pose];
    while (nextCue_ < clip.count && clip.cues[nextCue_].frame <= until)
    {
        const auto& cue = clip.cues[nextCue_++];
        EMIT_SOUND(self.edict(),cue.channel,cue.sound,1,ATTN_NORM);
        if (!call.Current() || pose_ != pose) return false;
    }
    return true;
}

CBasePlayer* SirenBehavior::Select(CSOLMonsterSpawnCall& call, const CCSOLScenarioNavWorld& world, float now)
{
    auto* old = target_.Get<CBasePlayer>();
    if (now < nextTarget_) return Survivor(old) && old->m_iNumSpawns == targetLife_ ? old : nullptr;
    nextTarget_ = now + .4f;
    if (now >= forgetEdges_) excludeCount_ = nextEdge_ = 0;
    auto* choice = SelectTarget(call, world, {excluded_.data(),excludeCount_}, now);
    if (!call.Current() || call.Current()->pev->deadflag != DEAD_NO) return nullptr;
    if (old != choice || (choice && choice->m_iNumSpawns != targetLife_))
    {
        recovery_.Resume();
        lowPassage_.reset();
        brushPath_.reset();
        nextBrushCheck_ = nextCorridorCheck_ = now;
        corner_.reset();
        stance_.reset();
        directPursuit_ = false;
        path_.Reset();
        portal_.reset();
        nextRoute_ = now;
        target_ = choice;
        targetLife_ = choice ? choice->m_iNumSpawns : 0;
    }
    return choice;
}

void SirenBehavior::Blocked(const CCSOLScenarioNavWorld& world, const Vector& feet, float now,
                            const CSOLNavBlockedEdge* failed)
{
    if (directPursuit_)
    {
        corner_.reset();
        stance_.reset();
        directPursuit_ = false;
        nextCorridorCheck_ = now + .45f;
        nextRoute_ = now;
        recovery_.Blocked(feet,now);
        return;
    }
    recovery_.Blocked(feet,now);
    CSOLNavBlockedEdge edge{};
    Vector portal;
    auto* here = world.AreaAt(feet+Vector(0,0,4));
    if (failed && here && failed->from == here->GetID())
    {
        csol::special::RememberBlockedEdge(excluded_,excludeCount_,nextEdge_,*failed);
        forgetEdges_ = now + 3;
    }
    else if (path_.NextGroundPortal(world,here,edge,portal))
    {
        // A long lookahead can cut the inside of a turn. Try the actual
        // crossing before excluding that connection for this creature.
        if (!portal_ && (portal-feet).Length2D() > 16)
        {
            portal_ = portal;
            return;
        }
        csol::special::RememberBlockedEdge(excluded_,excludeCount_,nextEdge_,edge);
        forgetEdges_ = now + 3;
    }
    portal_.reset();
    path_.Reset();
    nextRoute_ = now + .45f;
}

bool SirenBehavior::TryRise(CSOLMonsterSpawnCall& call, CCSOLScenarioMonster& self, float now, float travel)
{
    if (pose_ != Crouch) return false;
    Terrain terrain{call,self.edict(),model_};
    const Vector f = Facing(self.pev->angles.y), origin = self.pev->origin;
    Vector feet = origin;
    // A turn or the next footstep can meet a beam while the present pose
    // is still clear. Recheck the entry until the crouching body has moved
    // away or the obstacle itself has cleared.
    if (lowPassage_ && (origin-lowPassage_->position).Length2D() <= 2*16 &&
        terrain.Passage(lowPassage_->position,lowPassage_->facing) == Clearance::LowCeiling) return false;
    if (!terrain.Standing(origin,f,f*travel) || !terrain.Footing(feet) ||
        std::abs(feet.z-origin.z) > 1 || !call.Current() || pose_ != Crouch) return false;
    lowPassage_.reset();
    Begin(self,Sit,now,float(model_.clips[Sit].last),true);
    return true;
}

bool SirenBehavior::RecoverySiteFits(CSOLMonsterSpawnCall& call, const Vector& from, Vector& to) const
{
    auto* self = call.Current();
    const Pose gait = pose_;
    if (!self || (gait != Crouch && gait != Walk)) return false;
    Terrain terrain{call,self->edict(),model_};
    const Vector facing = Facing(self->pev->angles.y);
    if (!terrain.Footing(to) || !terrain.Step(from,to) || !call.Current() || pose_ != gait)
        return false;
    return gait == Crouch || terrain.Standing(from,facing,to-from,true);
}

float SirenBehavior::RecoveryWalk(CSOLMonsterSpawnCall& call, const Vector& direction, float stride)
{
    auto* self = call.Current();
    if (!self) return 0;
    const Vector feet = self->pev->origin;
    Vector next = feet + direction * stride;
    if (!RecoverySiteFits(call,feet,next) || call.Current() != self) return 0;
    UTIL_SetOrigin(self->pev,next);
    return call.Current() == self && self->pev->deadflag == DEAD_NO ? (self->pev->origin-feet).Length2D() : 0;
}

// A human-sized NAV segment can pass the end of a brush before the standing
// body clears it. Walk both supported legs before handing steering back to NAV.
bool SirenBehavior::FollowBrushEnd(CSOLMonsterSpawnCall& call, CCSOLScenarioMonster& self,
                                    CBasePlayer& target, float stride, float now, float dt)
{
    const Vector feet = self.pev->origin, goal = target.pev->origin;
    const auto current = [&] { return call.Current() == &self && pose_ == Walk &&
        target_.Get<CBasePlayer>() == &target && Survivor(&target) && target.m_iNumSpawns == targetLife_; };
    if (brushPath_)
    {
        auto* brush = brushPath_->brush.Get();
        if (!brush || brush->v.solid != SOLID_BSP || brush->v.absmin != brushPath_->lo ||
            brush->v.absmax != brushPath_->hi || (goal[brushPath_->axis] - brushPath_->exit[brushPath_->axis]) *
            brushPath_->sign < -StepHeight)
            brushPath_.reset();
    }
    if (!brushPath_)
    {
        if (!recovery_.Active() || now < nextBrushCheck_) return false;
        nextBrushCheck_ = now + .45f;
        Vector direction(goal.x - feet.x, goal.y - feet.y, 0);
        const float distance = direction.Length2D();
        if (distance < 1) return false;
        direction /= distance;
        const Vector lo = self.pev->mins, hi = self.pev->maxs;
        const float width = std::max(hi.x - lo.x, hi.y - lo.y);
        const Vector start = feet + Vector(0,0,StepHeight);
        TraceResult hit{};
        UTIL_TraceLine(start, start + direction * std::min(distance, width + StepHeight),
                       ignore_monsters, dont_ignore_glass, self.edict(), &hit);
        if (!current() || !hit.pHit || hit.flFraction >= 1 || hit.fStartSolid) return false;
        auto* brush = hit.pHit;
        if (brush->v.solid != SOLID_BSP || !(FClassnameIs(brush,"func_wall") ||
            FClassnameIs(brush,"func_wall_toggle") || FClassnameIs(brush,"func_door") ||
            FClassnameIs(brush,"func_door_rotating"))) return false;
        const Vector low = brush->v.absmin, high = brush->v.absmax;
        const int axis = high.x-low.x < high.y-low.y ? 0 : 1, side = 1-axis;
        const float sign = feet[axis] < (low[axis]+high[axis])*.5f ? 1.f : -1.f;
        const float beyond = sign > 0 ? high[axis]-lo[axis]+2 : low[axis]-hi[axis]-2;
        if ((goal[axis]-beyond)*sign < 0) return false;
        const EHANDLE handle(brush);
        const float ends[]{low[side]-hi[side]-2, high[side]-lo[side]+2};
        const int nearestEnd = std::abs(feet[side]-ends[0]) <= std::abs(feet[side]-ends[1]) ? 0 : 1;
        for (const int index : {nearestEnd, 1-nearestEnd})
        {
            Vector entry = feet;
            entry[side] = ends[index];
            Vector exit = entry;
            exit[axis] = beyond;
            // Longer routes belong to the existing NAV search. Each actual
            // footstep rechecks the floor, posture and any moving actors.
            if ((entry-feet).Length2D() + (exit-entry).Length2D() > width*4) continue;
            const bool entryFits = RecoverySiteFits(call,feet,entry);
            if (!current()) return false;
            if (!entryFits) continue;
            exit.z = entry.z;
            const bool exitFits = RecoverySiteFits(call,entry,exit);
            if (!current()) return false;
            if (!exitFits) continue;
            if (handle.Get() != brush || brush->v.absmin != low || brush->v.absmax != high) return false;
            brushPath_ = BrushPath{handle, low, high, entry, exit, axis, sign, false};
            break;
        }
    }
    if (!brushPath_ || !current()) return false;
    auto& path = *brushPath_;
    if ((path.entry-feet).Length2D() < 1) path.pastEnd = true;
    Vector delta = (path.pastEnd ? path.exit : path.entry) - feet;
    delta.z = 0;
    const float distance = delta.Length2D();
    if (distance < 1)
    {
        brushPath_.reset();
        recovery_.Resume();
        path_.Reset();
        portal_.reset();
        nextRoute_ = now;
        return false;
    }
    const float moved = RecoveryWalk(call, delta/distance, std::min(stride, distance));
    if (!current()) return false;
    if (moved <= .25f)
    {
        brushPath_.reset();
        nextBrushCheck_ = now + .45f;
        return false;
    }
    recovery_.Walked(self.pev->origin);
    WalkFrame(call,self,Walk,now,moved,dt);
    return true;
}

// Validate the standing body, a supported floor and the final line of reach.
// A survivor against a wall can be reached from in front of that wall.
bool OpenWalkCorridor(const Terrain<CSOLMonsterSpawnCall>& terrain, const Vector& feet,
                      const Vector& goal, bool approachPlayer)
{
    const Vector travel(goal.x-feet.x,goal.y-feet.y,0);
    const float distance = travel.Length2D();
    if (distance < 1 || distance > 960 || std::abs(goal.z-feet.z) > StepHeight) return false;
    const Vector direction = travel / distance;
    const float walked = approachPlayer ? std::max(0.f,distance-GrabRange*.75f) : distance;
    const Vector end = feet + direction*walked;
    if (approachPlayer)
    {
        TraceResult reach{};
        const Vector ankle(0,0,StepHeight);
        UTIL_TraceLine(end+ankle,goal+ankle,ignore_monsters,terrain.skip,&reach);
        if (!terrain.guard.Current() || reach.fStartSolid || reach.fAllSolid || reach.flFraction < 1) return false;
    }
    if (!terrain.Duck(feet,end,false) || !terrain.Standing(feet,direction,end-feet)) return false;
    const int intervals = std::max(1,int(std::ceil(walked/32.f)));
    const Vector step = (end-feet) / float(intervals);
    for (int i = 1; i <= intervals; ++i)
    {
        const Vector p = feet + step*float(i);
        TraceResult floor{};
        UTIL_TraceLine(p+Vector(0,0,StepHeight),p-Vector(0,0,StepHeight+1),
                       ignore_monsters,terrain.skip,&floor);
        if (!terrain.guard.Current() || floor.fStartSolid || floor.fAllSolid ||
            floor.flFraction >= 1 || floor.vecPlaneNormal.z <= .7f ||
            (floor.pHit && floor.pHit->v.solid != SOLID_BSP)) return false;
    }
    return true;
}

std::optional<Vector> WalkAroundCorner(const Terrain<CSOLMonsterSpawnCall>& terrain,
                                       const Vector& feet, const Vector& goal, bool approachPlayer)
{
    const float distance = (goal-feet).Length2D();
    if (distance < GrabRange || distance > 960 || std::abs(goal.z-feet.z) > StepHeight) return {};
    const Vector travel(goal.x-feet.x,goal.y-feet.y,0), ankle(0,0,StepHeight);
    TraceResult hit{};
    UTIL_TraceLine(feet+ankle,goal+ankle,ignore_monsters,terrain.skip,&hit);
    if (!terrain.guard.Current()) return {};
    // Follow the blocking face. NAV's cardinal axes also give two candidate
    // turns when the foot ray is clear but the shoulders did not fit.
    Vector normal(1,0,0);
    const auto& plane = hit.vecPlaneNormal;
    if (hit.flFraction < 1 && std::abs(plane.z) < .2f)
    {
        normal = Vector(plane.x,plane.y,0);
        const float length = normal.Length2D();
        if (length < .5f) return {};
        normal /= length;
    }
    const Vector across = normal*DotProduct(travel,normal);
    const Vector along = travel-across;
    const auto fits = [&](const Vector& via) {
        return OpenWalkCorridor(terrain,feet,via,false) && terrain.guard.Current() &&
               OpenWalkCorridor(terrain,via,goal,approachPlayer);
    };
    if (along.LengthSquared() > StepHeight*StepHeight && across.LengthSquared() > StepHeight*StepHeight)
    {
        if (fits(feet+along)) return feet+along;
        if (!terrain.guard.Current()) return {};
        if (fits(feet+across)) return feet+across;
        if (!terrain.guard.Current()) return {};
    }
    if (std::abs(normal.x) > .01f && std::abs(normal.y) > .01f)
    {
        const Vector cornerX(goal.x,feet.y,feet.z), cornerY(feet.x,goal.y,feet.z);
        if (fits(cornerX)) return cornerX;
        if (!terrain.guard.Current()) return {};
        if (fits(cornerY)) return cornerY;
        if (!terrain.guard.Current()) return {};
    }
    // A short obstacle in the middle of the lane can require two oblique
    // segments even when both endpoints are almost on the same axis.
    const Vector side(-travel.y/distance,travel.x/distance,0);
    const Vector middle = feet+travel*.5f;
    const float width = terrain.model.hullMax.y-terrain.model.hullMin.y;
    for (float offset : {width*1.5f,-width*1.5f})
    {
        const Vector via = middle+side*offset;
        if (fits(via)) return via;
        if (!terrain.guard.Current()) return {};
    }
    return {};
}


// NAV areas fit people. When the survivor hugs a solid side, route the
// standing monster to a supported position from which its hand can reach.
Vector ApproachGoal(const Terrain<CSOLMonsterSpawnCall>& terrain, const Vector& feet, const Vector& goal)
{
    Vector toward(feet.x-goal.x,feet.y-goal.y,0);
    const float distance = toward.Length2D();
    if (distance < 1 || distance > 960) return goal;
    toward /= distance;
    if (terrain.Passage(goal+Vector(0,0,1),toward) != Clearance::SideBlocked) return goal;
    const Vector side(-toward.y,toward.x,0);
    constexpr float diagonal = .70710678f;
    const Vector directions[]{toward,(toward+side)*diagonal,(toward-side)*diagonal,
        side,-side,(-toward+side)*diagonal,(-toward-side)*diagonal,-toward};
    for (const auto& offset : directions)
    {
        if (!terrain.guard.Current()) break;
        Vector stance = goal + offset*(GrabRange*.8f);
        if (terrain.Footing(stance) && OpenWalkCorridor(terrain,stance,goal,true)) return stance;
    }
    return goal;
}

void SirenBehavior::Move(CSOLMonsterSpawnCall& call, CCSOLScenarioMonster& self,
    const CCSOLScenarioNavigation& nav, CBasePlayer& target, float now, float dt)
{
    const Pose gait = pose_;
    const Vector feet = self.pev->origin;
    const Vector goal = target.pev->origin + Vector(0,0,target.pev->mins.z);
    const auto current = [&] { return call.Current() && pose_ == gait &&
        target_.Get<CBasePlayer>() == &target && Survivor(&target) && target.m_iNumSpawns == targetLife_; };
    const auto& world = nav.World();
    Terrain terrain{call,self.edict(),model_};
    const Vector delta = target.Center() - (feet + Vector(0,0,36));
    const float distance = delta.Length2D();
    const float bearing = UTIL_VecToYaw(delta);
    // Stop before choosing an attack or trying an obstructed step. Only
    // actual displacement below advances the walk cycle or its footsteps.
    RenderFrame(self, now, 0);
    if (gait == Crouch && InSweep(call,self,model_,target,0,model_.armCount) && current())
    {
        if (!TryRise(call,self,now) && current()) Begin(self,Sweep,now);
        return;
    }
    if (!current()) return;
    const bool inStompRange = distance <= GrabRange && std::abs(delta.z) <= 90;
    const bool waveRange = distance >= 250 && distance <= horns_.Range(wave::Range) && now >= nextShock_;
    const float targetGap = std::remainder(bearing-self.pev->angles.y,360.f);
    const bool inChaseRange = distance <= 300.f && std::abs(targetGap) <= 55.f;
    bool turnForAttack = false, closeChase = false, aimWave = false;
    if (gait == Walk && (inStompRange || waveRange || inChaseRange))
    {
        const auto origin = feet + Vector(0,0,waveRange && !inStompRange ? wave::SourceHeight : 48.f);
        const bool visible = Visible(call,self,target,origin,target.Center());
        if (!current()) return;
        closeChase = visible && inChaseRange;
        if (visible && (inStompRange || waveRange))
        {
            if (std::abs(targetGap) <= (inStompRange ? 48.f : 55.f))
            {
                if (!inStompRange)
                {
                    nextShock_ = now + RANDOM_FLOAT(14,20);
                    if (current()) Begin(self,Shockwave,now);
                    return;
                }
                const bool canGrab = model_.palmCount && now >= nextGrab_ && CanGrasp(target);
                if (canGrab && HandPath(call,self,target) && current())
                {
                    graspTarget_ = &target;
                    graspLife_ = target.m_iNumSpawns;
                    missedGrab_ = false;
                    grabTravel_ = 0;
                    Begin(self,Grab,now);
                    return;
                }
                if (current()) Begin(self,Stomp,now);
                return;
            }
            else if (!portal_ && now >= forgetEdges_ && now >= nextRoute_)
            {
                turnForAttack = inStompRange;
                aimWave = !inStompRange;
            }
        }
    }
    float heading = bearing;
    float stride = dt * (gait == Crouch ? 105.f : closeChase ? 285.f : 240.f);
    if (csol::scenario::enchant::Enabled()) stride *= csol::scenario::enchant::fx::MonsterSpeed(self);
    const bool atCorner = corner_ && (*corner_-feet).Length2D() <= 1.f;
    const bool goalMoved = (goal-corridorGoal_).LengthSquared() > 48*48;
    if (gait == Walk && !turnForAttack &&
        (now >= nextCorridorCheck_ || atCorner || (directPursuit_ && goalMoved)))
    {
        const bool straight = OpenWalkCorridor(terrain,feet,goal,true);
        if (!current()) return;
        bool local = straight;
        if (straight)
        {
            corridorGoal_ = goal;
            corner_.reset();
            stance_.reset();
        }
        else if (!corner_ || atCorner || goalMoved)
        {
            // The second leg must reach the same fitting attack stance that
            // NAV would use. The player's centre may lie against a solid wall.
            if (!stance_ || goalMoved)
            {
                corridorGoal_ = goal;
                const Vector at = ApproachGoal(terrain,feet,goal);
                if (!current()) return;
                if (at != goal) stance_ = at;
                else stance_.reset();
            }
            const Vector to = stance_.value_or(goal);
            corner_.reset();
            if (stance_ && (to-feet).Length2D() > 1.f)
                local = OpenWalkCorridor(terrain,feet,to,false);
            if (!current()) return;
            if (!local)
            {
                corner_ = WalkAroundCorner(terrain,feet,to,!stance_);
                if (!current()) return;
                local = corner_.has_value();
            }
        }
        else local = true;
        if (local && !directPursuit_)
        {
            brushPath_.reset();
            portal_.reset();
            path_.Reset();
            recovery_.Resume();
        }
        if (!local && directPursuit_) nextRoute_ = now;
        directPursuit_ = local;
        nextCorridorCheck_ = now + (local ? .3f : .65f);
    }
    if (aimWave && !directPursuit_) turnForAttack = true;
    const Vector* waypoint = directPursuit_ && !turnForAttack ?
        (corner_ ? &*corner_ : stance_ ? &*stance_ : nullptr) : nullptr;
    if (waypoint) heading = UTIL_VecToYaw(*waypoint-feet);
    if (!turnForAttack && !directPursuit_)
    {
        if (now >= forgetEdges_) excludeCount_ = nextEdge_ = 0;
        if (gait == Walk && (brushPath_ || recovery_.Active()))
        {
            if (FollowBrushEnd(call,self,target,stride,now,dt) || !current()) return;
        }
        bool relocated{};
        const bool moved = recovery_.Active() &&
            RecoverPursuit(call,world,{excluded_.data(),excludeCount_},target,now,stride,
                                          model_.clipRadius,gait == Walk ? model_.standMax.z : model_.crouchTop,relocated);
        if (!current()) return;
        if (moved)
        {
            portal_.reset();
            path_.Reset();
            nextRoute_ = now;
            if (!relocated) WalkFrame(call,self,gait,now,(self.pev->origin - feet).Length2D(),dt);
            return;
        }
        if (now >= nextRoute_ && (!path_.HasRoute() || (goal-routeEnd_).LengthSquared() >= 36*36))
        {
            portal_.reset();
            routeEnd_ = goal;
            nextRoute_ = now + .65f;
            const Vector endpoint = gait == Walk ? stance_.value_or(goal) : goal;
            if (!current()) return;
            path_.Build(call,world,feet,endpoint,false,{},false,{excluded_.data(),excludeCount_});
            if (!current()) return;
        }
        CSOLMonsterFollowInput input{};
        input.lastArea = world.AreaAt(feet + Vector(0,0,4));
        input.moveYaw = self.pev->angles.y;
        input.running = true;
        input.crouching = gait == Crouch;
        input.avoidObstacles = true;
        input.standUntil = now; // This model owns its foot contacts and standing clearance.
        CSOLNavBlockedEdge failedEdge{};
        const auto step = path_.Update(call,world,RouteHull,input,&failedEdge);
        if (!current()) return;
        if (step.result != CSOLMonsterFollowResult::Moving)
        {
            if (step.result == CSOLMonsterFollowResult::Stuck || step.result == CSOLMonsterFollowResult::FellOff)
                Blocked(world,feet,now,&failedEdge);
            else if (step.result != CSOLMonsterFollowResult::Cancelled &&
                     (step.result != CSOLMonsterFollowResult::Arrived || distance > 145))
                recovery_.Blocked(feet,now);
            TryRise(call,self,now);
            return;
        }
        if (portal_ && (*portal_-feet).Length2D() <= 16) portal_.reset();
        heading = UTIL_VecToYaw((portal_ ? *portal_ : step.goal)-feet);
    }
    const float gap = std::remainder(heading-self.pev->angles.y,360.f);
    float yaw = std::remainder(self.pev->angles.y+std::clamp(gap,-110.f*dt,110.f*dt),360.f);
    Vector facing = Facing(yaw);
    const auto canWalk = [&](const Vector& at)
    {
        if (gait != Walk) return true;
        const auto passage = terrain.Passage(at,facing);
        if (!current()) return false;
        if (passage == Clearance::LowCeiling)
        {
            lowPassage_ = LowPassage{at,facing};
            Begin(self,Sit,now);
        }
        if (passage == Clearance::SideBlocked) Blocked(world,feet,now);
        return passage == Clearance::Open;
    };
    bool turnBlocked = false;
    if (gait == Walk && std::abs(gap) > .1f)
    {
        const auto passage = terrain.Passage(feet,facing);
        if (!current()) return;
        if (passage == Clearance::LowCeiling)
        {
            lowPassage_ = LowPassage{feet,facing};
            Begin(self,Sit,now);
            return;
        }
        if (passage == Clearance::SideBlocked)
        {
            // Keep the last fitting pose and take a supported step away
            // from the corner before turning those shoulders farther.
            turnBlocked = true;
            yaw = self.pev->angles.y;
            facing = Facing(yaw);
        }
    }
    if (!current()) return;
    self.pev->angles.y = yaw;
    Resize(self, gait == Walk ? 1.f : 0.f);
    if (!current() || (turnForAttack && !turnBlocked)) return;
    // Turn the model at its pursuit rate while following the actual
    // route with shorter steps on sharp bends. Pivot for a reversal.
    const Vector direction = Facing(heading);
    const float alignment = std::clamp(DotProduct(facing,direction)+.25f,turnBlocked ? .5f : 0.f,1.f);
    if (alignment <= 0) return;
    const float advance = waypoint ? std::min(stride,(*waypoint-feet).Length2D()) : stride;
    Vector next = feet + direction*(advance*alignment);
    edict_t* contact{};
    const auto step = [&] { return terrain.Step(feet,next,&contact); };
    bool clear = terrain.Footing(next) && current() && step();
    if (!current()) return;
    if (!clear && contact)
    {
        if (!canWalk(next)) return;
        clear = ClearBodyBlocker(call, contact, direction, now, current, step);
        if (!current()) return;
    }
    if (!clear)
    {
        if (!current()) return;
        const auto obstacle = Encounter(call, direction, gait == Walk ? 100.f : 82.f, now);
        if (!current()) return;
        if (obstacle == Obstacle::Wall)
        {
            Begin(self, gait == Walk ? Stomp : Sweep, now);
            return;
        }
        if (obstacle == Obstacle::Crowd) return;
        if (!TryRise(call,self,now) && current()) Blocked(world,feet,now);
        return;
    }
    if (gait == Walk && !terrain.Standing(feet,facing,next-feet))
    {
        if (current() && canWalk(next) && current()) Blocked(world,feet,now);
        return;
    }
    if (!current()) return;
    if (gait == Walk)
    {
        // The upright hull reaches the crowd before the feet do. Give the
        // blocker a supported step while its own hull can still move freely.
        TraceResult shoulder{};
        TRACE_MONSTER_HULL(self.edict(), feet, next, dont_ignore_monsters, self.edict(), &shoulder);
        if (!current()) return;
        if (shoulder.pHit && shoulder.flFraction < 1.f && !shoulder.fStartSolid &&
            shoulder.pHit->v.solid == SOLID_SLIDEBOX)
        {
            std::uint64_t lease{};
            if (PushAside(call, CBaseEntity::Instance(shoulder.pHit), direction, now, &lease) || !current()) return;
        }
    }
    UTIL_SetOrigin(self.pev,next);
    if (!current()) return;
    recovery_.Walked(self.pev->origin);
    WalkFrame(call,self,gait,now,(self.pev->origin-feet).Length2D(),dt);
}

void SirenBehavior::WalkFrame(CSOLMonsterSpawnCall& call, CCSOLScenarioMonster& self,
                              Pose gait, float now, float distance, float dt)
{
    if (distance <= 0) return;
    const auto& clip = model_.clips[gait];
    const float advanced = frame_ + distance*clip.last/clip.travel;
    const float half = clip.last * .5f;
    const bool planted = (frame_ < half && advanced >= half) || advanced >= clip.last;
    if (!Cues(call,self,std::min(advanced,float(clip.last)))) return;
    frame_ = advanced;
    if (frame_ >= clip.last)
    {
        frame_ = std::fmod(frame_,float(clip.last));
        nextCue_ = 0;
        if (!Cues(call,self,frame_)) return;
    }
    if (planted && TryRise(call,self,now,distance)) return;
    if (call.Current() && pose_ == gait) RenderFrame(self,now,dt > 0 ? distance*clip.last/(dt*clip.travel*clip.fps) : 0);
}


bool SirenBehavior::HandPath(CSOLMonsterSpawnCall& call, CCSOLScenarioMonster& self, CBasePlayer& player) const
{
    const Vector chest = self.pev->origin + Vector(0,0,model_.palm[0].z);
    const Vector aim = player.Center();
    const Vector side = FromLocal(chest,Facing(self.pev->angles.y),Vector(0,model_.palm[0].y,0));
    return Visible(call,self,player,chest,side) && Visible(call,self,player,side,aim);
}

void SirenBehavior::Reach(CSOLMonsterSpawnCall& call, CCSOLScenarioMonster& self, CBasePlayer& player,
                          float dt, float steering)
{
    const Vector feet = self.pev->origin, delta = player.Center()-feet;
    const Vector local = model_.palm[0];
    Terrain terrain{call,self.edict(),model_};
    const auto current = [&] { return call.Current() == &self && pose_ == Grab; };
    if (steering > 0)
    {
        const float desired = UTIL_VecToYaw(delta) - UTIL_VecToYaw(local);
        const float turn = std::remainder(desired-self.pev->angles.y,360.f);
        const float yaw = self.pev->angles.y + std::clamp(turn,-180.f*steering,180.f*steering);
        if (terrain.Standing(feet,Facing(yaw)) && current())
        {
            self.pev->angles.y = yaw;
            Resize(self,1.f);
        }
        if (!current()) return;
    }
    const Vector facing = Facing(self.pev->angles.y);
    const float gap = DotProduct(delta,facing)-local.x;
    float stride = std::min({gap,GrabTravel-grabTravel_,dt*GrabTravel/GrabWindup});
    while (stride > .01f)
    {
        const float step = std::min(stride,StepHeight);
        const Vector from = self.pev->origin;
        Vector to = from + facing*step;
        if (!terrain.Footing(to) || !terrain.Step(from,to) ||
            !terrain.Standing(from,facing,to-from) || !current()) return;
        UTIL_SetOrigin(self.pev,to);
        if (!current()) return;
        grabTravel_ += (self.pev->origin-from).Length2D();
        stride -= step;
    }
}

bool SirenBehavior::TouchesPalm(const CCSOLScenarioMonster& self, const CBasePlayer& player) const
{
    const Vector palm = FromLocal(self.pev->origin, Facing(self.pev->angles.y), model_.palm[0]);
    const Vector offset = palm - player.pev->origin;
    Vector gap;
    for (int i=0; i<3; ++i) gap[i] = offset[i] - std::clamp(offset[i], player.pev->mins[i], player.pev->maxs[i]);
    return gap.LengthSquared() <= 12.f * 12.f;
}

void SirenBehavior::ReleaseGrip()
{
    // Player movement is restored only while this same map, player life and
    // movement type still belong to the grasp. Spawn and observer own later lives.
    if (held_)
    {
        const auto runtime = runtime_.lock();
        if (runtime && runtime->session && runtime->session->Map().EntityAccess()->Allowed())
        {
            auto* victim = graspTarget_.Get<CBasePlayer>();
            if (victim && victim->m_iNumSpawns == graspLife_ && !victim->has_disconnected)
            {
                if (Survivor(victim) && victim->pev->movetype == MOVETYPE_NOCLIP)
                {
                    victim->pev->movetype = MOVETYPE_WALK;
                    victim->pev->velocity = g_vecZero;
                    victim->m_flFallVelocity = 0;
                }
                if (!runtime->eliteManager || !runtime->eliteManager->Cutscene())
                    victim->EnableControl(TRUE);
            }
        }
    }
    held_ = false;
    graspTarget_ = nullptr;
}

void SirenBehavior::GrabTick(CSOLMonsterSpawnCall& call, CCSOLScenarioMonster& self, float now, float elapsed)
{
    const auto& clip = model_.clips[Grab];
    self.pev->nextthink = now + 1.f / clip.fps;
    if (missedGrab_)
    {
        frame_ = std::max(0.f, frame_ - elapsed*clip.fps*1.5f);
        if (frame_ <= 0) Begin(self,Walk,now);
        else RenderFrame(self,now,-1.5f);
        return;
    }
    const float previous = frame_;
    auto* victim = graspTarget_.Get<CBasePlayer>();
    const auto current = [&] { return call.Current() == &self && pose_ == Grab && self.pev->deadflag == DEAD_NO; };
    const auto sameLife = [&] { return victim && graspTarget_.Get<CBasePlayer>() == victim &&
        Survivor(victim) && victim->m_iNumSpawns == graspLife_ && victim->pev->takedamage != DAMAGE_NO &&
        !(victim->pev->flags & FL_GODMODE); };
    const auto miss = [&]
    {
        const bool emptyHand = !held_;
        ReleaseGrip();
        if (emptyHand) nextGrab_ = now + 5.f;
        if (emptyHand && model_.clips[GrabMiss].last > 0)
            Begin(self,GrabMiss,now);
        else
            missedGrab_ = true; // An interrupted lift or an older model can unwind from its current frame.
    };
    const float closeRate = model_.graspFrame / GrabWindup;
    const float beforeClose = std::min(elapsed,std::max(0.f,(model_.graspFrame-previous)/closeRate));
    if (beforeClose > 0 && sameLife())
    {
        const float steering = std::clamp(GrabWindup-GrabLock-previous/closeRate,0.f,beforeClose);
        Reach(call,self,*victim,beforeClose,steering);
        if (!current()) return;
    }
    frame_ = std::min(float(clip.last),std::min(float(model_.graspFrame),previous+beforeClose*closeRate)
        + std::max(0.f,previous-model_.graspFrame) + (elapsed-beforeClose)*clip.fps);
    RenderFrame(self,now,frame_ < model_.graspFrame ? closeRate/clip.fps : 1.f);
    if (previous < model_.graspFrame && frame_ >= model_.graspFrame)
    {
        if (!sameLife() || !CanGrasp(*victim) ||
            !TouchesPalm(self,*victim)) { miss(); return; }
        const Vector palm = FromLocal(self.pev->origin,Facing(self.pev->angles.y),model_.palm[0]);
        if (!Visible(call,self,*victim,self.pev->origin+Vector(0,0,38),victim->Center()))
        { if (current()) miss(); return; }
        if (!current()) return;
        if (!sameLife()) { miss(); return; }
        TraceResult contact{};
        UTIL_TraceLine(palm,victim->Center(),dont_ignore_monsters,dont_ignore_glass,self.edict(),&contact);
        if (!current()) return;
        if (!sameLife() || ((contact.fStartSolid || contact.fAllSolid || contact.flFraction < 1) &&
            contact.pHit != victim->edict())) { miss(); return; }
        nextGrab_ = now + 12.f;
        holdOffset_ = victim->pev->origin - palm;
        held_ = true;
        // PM_PlayerMove restores NONE to WALK after its ladder check. Frozen
        // NOCLIP suppresses player input and gravity on both sides; the
        // server traces the actual player hull along every palm segment.
        victim->EnableControl(FALSE);
        victim->pev->movetype = MOVETYPE_NOCLIP;
        victim->pev->flags &= ~FL_ONGROUND;
        victim->pev->groundentity = nullptr;
        victim->pev->velocity = g_vecZero;
    }
    if (held_)
    {
        const auto runtime = runtime_.lock();
        if (!sameLife() || victim->pev->movetype != MOVETYPE_NOCLIP || !(victim->pev->flags & FL_FROZEN) ||
            (runtime && runtime->eliteManager && runtime->eliteManager->Cutscene())) { miss(); return; }
        const float t = std::clamp((frame_ - model_.graspFrame) / float(model_.palmInterval),
                                   0.f,float(model_.palmCount - 1));
        const int i = std::min(int(t),model_.palmCount-2);
        const Vector local = model_.palm[i] + (model_.palm[i+1]-model_.palm[i])*(t-i);
        const Vector facing = Facing(self.pev->angles.y);
        const float lift = t / (model_.palmCount-1);
        const float blend = lift*lift*(3.f-2.f*lift);
        const Vector destination = FromLocal(self.pev->origin,facing,local+Vector(-7.f,10.f,-6.f)*blend)
                                   + holdOffset_*(1.f-blend);
        TraceResult tr{};
        UTIL_TraceHull(victim->pev->origin,destination,ignore_monsters,
                       victim->pev->flags & FL_DUCKING ? head_hull : human_hull,victim->edict(),&tr);
        if (!current()) return;
        if (!sameLife() || tr.fStartSolid || tr.fAllSolid || tr.flFraction < 1) { miss(); return; }
        UTIL_SetOrigin(victim->pev,destination);
        if (!current()) return;
        if (!sameLife()) { miss(); return; }
        victim->pev->velocity = g_vecZero;
        if (frame_ >= model_.swallowFrame)
        {
            const float lethal = std::ceil(2.f*(victim->pev->health + std::max(0.f,victim->pev->armorvalue)) + 1.f);
            const auto access = self.Pool()->EntityAccess();
            const EHANDLE swallowed(victim);
            const int life = graspLife_;
            const auto sameVictim = [&]() -> CBasePlayer*
            {
                auto* player = access->Allowed() ? swallowed.Get<CBasePlayer>() : nullptr;
                return player && player->m_iNumSpawns == life && !player->has_disconnected ? player : nullptr;
            };
            ReleaseGrip();
            {
                std::optional<CSOLAmmoEnchantSwallow> swallow;
                if (csol::scenario::enchant::Enabled()) swallow.emplace(self.pev, victim->pev);
                victim->TakeDamage(self.pev,self.pev,lethal,DMG_CRUSH | DMG_NEVERGIB);
            }
            // A player skill can absorb the damage. Consuming this same living
            // survivor still executes the swallow, with one credited death.
            auto* player = sameVictim();
            if (current() && Survivor(player) && player->pev->takedamage != DAMAGE_NO &&
                !(player->pev->flags & FL_GODMODE))
            {
                player->pev->health = 0;
                player->Killed(self.pev,GIB_NEVER);
                player = sameVictim();
            }
            // PlayerDeathThink also uses NODRAW to omit the client-side corpse.
            // The last survivor can end the round inside TakeDamage.
            if (player && player->pev->deadflag != DEAD_NO) player->pev->effects |= EF_NODRAW;
            if (!current()) return;
        }
    }
    if (frame_ >= clip.last) Begin(self,Walk,now);
}

void SirenBehavior::Attack(CSOLMonsterSpawnCall& call, CCSOLScenarioMonster& self, int first, int past)
{
    const auto runtime = runtime_.lock();
    if (!csol::special::Playable(runtime)) return;
    if (wallSwing_)
    {
        StrikeWall(call, pose_ == Stomp ? 80.f : float(SirenType.attackDamage));
        if (!call.Current() || self.pev->deadflag != DEAD_NO) return;
    }
    const auto access = self.Pool()->EntityAccess();
    const auto attack = pose_;
    const auto origin = self.pev->origin;
    const auto f = Facing(self.pev->angles.y);
    for (int i = 1; i <= gpGlobals->maxClients && i <= 32; ++i)
    {
        const auto bit = std::uint32_t{1} << (i-1);
        if (swingHits_ & bit) continue;
        auto* player = dynamic_cast<CBasePlayer*>(CSOL_ScenarioPlayerEntity(i, access));
        if (!call.Current() || pose_ != attack) return;
        if (!Survivor(player) || player->pev->takedamage == DAMAGE_NO) continue;
        const EHANDLE victim(player);
        const int life = player->m_iNumSpawns;
        float damage = SirenType.attackDamage;
        int damageType = DMG_SLASH;
        if (attack == Sweep)
        {
            if (!InSweep(call,self,model_,*player,first,past))
            {
                if (!call.Current() || pose_ != attack) return;
                continue;
            }
        }
        else
        {
            const bool wave = attack == Shockwave;
            const auto centre = player->Center();
            const Vector start = origin + Vector(0,0,wave ? csol::siren_wave::SourceHeight : 48.f);
            const Vector delta = centre-start;
            const float dist = delta.Length();
            if (wave)
            {
                const float planar = delta.Length2D();
                if (dist > horns_.Range(csol::siren_wave::Range) || DotProduct(delta,f) < planar*csol::siren_wave::FanCos) continue;
                damage = 40 - 20*std::clamp(dist/horns_.Range(csol::siren_wave::Range),0.f,1.f);
                damageType = DMG_SONIC;
            }
            else
            {
                if (delta.Length2D() > 145 || std::abs(delta.z) > 96 ||
                    DotProduct(delta,f) < -24) continue;
                damage = 80;
                damageType = DMG_CRUSH;
            }
            if (!Visible(call,self,*player,start,centre))
            {
                if (!call.Current() || pose_ != attack) return;
                continue;
            }
        }
        if (!call.Current() || pose_ != attack) return;
        if (victim.Get<CBasePlayer>() != player || player->m_iNumSpawns != life || !Survivor(player)) continue;
        swingHits_ |= bit;
        const float before = player->pev->health;
        const auto applied = player->TakeDamage(self.pev,self.pev,damage,damageType);
        if (!call.Current() || pose_ != attack) return;
        if (victim.Get<CBasePlayer>() != player || player->m_iNumSpawns != life || !Survivor(player) ||
            (!applied && player->pev->health >= before)) continue;
        if (attack == Shockwave && runtime->players)
        {
            namespace shock = csol::siren_shock;
            const float release = gpGlobals->time;
            const bool slowed = runtime->players->ApplySirenShock(*player, release, shock::Duration);
            if (!call.Current() || pose_ != attack) return;
            if (!slowed || !model_.shockMessage || victim.Get<CBasePlayer>() != player ||
                player->m_iNumSpawns != life || !Survivor(player) || player->IsBot()) continue;
            const auto identity = runtime->players->MonsterSkillLife(victim);
            if (!identity) continue;
            // A private reliable impact follows the same life and cover checks as damage.
            // Its seed does not consume the game's random stream.
            static std::uint32_t sequence{};
            if (!++sequence) ++sequence;
            const auto packet = shock::Encode({identity->first, identity->second, sequence, release,
                shock::Duration, damage / 40.f, {origin.x, origin.y, origin.z + wave::SourceHeight}, model_.shockSound, self.entindex()});
            MESSAGE_BEGIN(MSG_ONE, model_.shockMessage, nullptr, player->pev);
            for (const auto word : packet) WRITE_LONG(std::bit_cast<std::int32_t>(word));
            MESSAGE_END();
            if (!call.Current() || pose_ != attack) return;
        }
        if (attack == Stomp) player->pev->punchangle.x = std::min(player->pev->punchangle.x,-5.f);
    }
}

void SirenBehavior::MarkHorn(entvars_t* actor,const Vector& point,const Vector& direction,float weight,float prior)
{
    if (!markers_ || !Charging() || !horns_.Window(frame_,model_.clips[Shockwave].strike) ||
        !actor || !(weight>0) || !std::isfinite(point.LengthSquared())) return;
    const float now = gpGlobals->time;
    if (prior<=0 || prior!=pellets_.total || pellets_.actor!=actor || pellets_.time!=now)
        pellets_={actor,now};
    pellets_.total=prior+weight;
    // The bullet may enter the head hitbox before reaching the horn aperture.
    // Only accept a short segment around the confirmed contact.
    const Vector ray=direction.Normalize();
    float nearest=23.f*23.f;
    int side=-1;
    for (int h=0; h<2; ++h)
    {
        if (!horns_.Intact(h)) continue;
        const auto delta=mouth_[h]-point;
        const float along=std::clamp(DotProduct(delta,ray),-14.f,34.f);
        const float square=(delta-ray*along).LengthSquared();
        if (square<nearest) { nearest=square; side=h; }
    }
    if (side>=0) pellets_.horn[side]+=weight;
}

void SirenBehavior::Counter(CCSOLScenarioMonster& self,CBasePlayer* player,float& amount,float now,
                            csol::raid::Type,bool,bool gun,bool)
{
    const auto trace=pellets_;
    if (gun) pellets_={};
    const auto& clip=model_.clips[Shockwave];
    const float sample=frame_+std::max(0.f,now-clock_)*clip.fps;
    if (gun && trace.total>0 && player && trace.actor==player->pev && trace.time==now &&
        Charging() && horns_.Window(sample,clip.strike))
    {
        const int side=trace.horn[1]>trace.horn[0] ? 1 : 0;
        const float focused=std::clamp((trace.horn[0]+trace.horn[1])/trace.total,0.f,1.f);
        const float scale=horns_.Armor()+(1.25f-horns_.Armor())*focused;
        if (trace.horn[side]>0 && horns_.Strike(side,amount*(trace.horn[side]/trace.total),self.pev->max_health))
        {
            pendingDrop_=true;
            nextFlinch_=now+2;
            nextShock_=now+7;
            Begin(self,Flinch,now);
        }
        amount*=scale;
        return;
    }
    amount*=horns_.Armor();
}

void SirenBehavior::Think(CCSOLScenarioMonster& self)
{
    const auto runtime = runtime_.lock();
    if (!runtime || !runtime->session || !runtime->gameplay || !self.Pool()) return;
    const auto session = runtime->session;
    CSOLMonsterSpawnCall call(session->Map(), *self.Pool(), runtime->gameplay->Deaths().Requests(), self, this);
    if (!call.Current()) return;
    const float now = gpGlobals->time, elapsed = std::max(0.f,now-clock_);
    clock_ = now;
    self.pev->nextthink = now+ThinkInterval;
    if (!csol::special::Playable(runtime) || (removeAt_ > 0 && now >= removeAt_))
    { ReleaseGrip(); self.Pool()->Free(self); return; }
    if (pendingDrop_)
    {
        pendingDrop_=false;
        csol::raid::Announce(horns_.broken==3 ? "[警笛头] 双喇叭已毁，声波失效，躯体易伤。" :
                            "[警笛头] 喇叭破裂！声波射程减半，拾取发生器反击。");
        if (!call.Current()) return;
        csol::raid::Salvage(self);
        if (!call.Current()) return;
    }
    if (pose_ == Grab) { GrabTick(call,self,now,elapsed); return; }
    if (pose_ == Walk || pose_ == Crouch)
    {
        const auto nav = session->ScenarioNavigation();
        auto* target = nav && nav->World().Ready() ? Select(call,nav->World(),now) : nullptr;
        if (!call.Current() || (pose_ != Walk && pose_ != Crouch)) return;
        if (target) Move(call,self,*nav,*target,now,std::min(elapsed,.1125f));
        else if (!TryRise(call,self,now) && call.Current() && (pose_ == Walk || pose_ == Crouch))
            RenderFrame(self,now,0);
        return;
    }
    const Pose playing = pose_;
    const auto& clip = model_.clips[playing];
    if (playing == Sit)
    {
        Terrain terrain{call,self.edict(),model_};
        if (rising_ && !terrain.Standing(self.pev->origin,Facing(self.pev->angles.y)))
        {
            if (call.Current() && pose_ == Sit) Begin(self,Sit,now,frame_);
            return;
        }
        if (!call.Current() || pose_ != Sit) return;
        const float rate = PostureRate(clip,rising_);
        frame_ = std::clamp(frame_ + elapsed*clip.fps*rate,0.f,float(clip.last));
        const float t = frame_/clip.last;
        Resize(self,1.f-t*t*(3.f-2.f*t));
        if (!call.Current() || pose_ != Sit) return;
        if (rising_ && frame_ == 0) Begin(self,Walk,now);
        else if (!rising_ && frame_ == clip.last) Begin(self,Crouch,now);
        else RenderFrame(self,now,rate);
        return;
    }
    frame_ = std::min(float(clip.last),frame_+elapsed*clip.fps);
    RenderFrame(self,now,frame_ < clip.last ? 1.f : 0.f);
    if (!Cues(call,self,frame_)) return;
    if (csol::raid::Enabled() && playing==Shockwave && model_.waveMessage && !struck_ && horns_.Window(frame_,clip.strike))
    {
        const bool pulse=now>=nextMarker_;
        if (!markers_)
        {
            csol::raid::Announce("[警笛头] 吸气！集中射击发光的喇叭。");
            if (!call.Current() || pose_!=playing) return;
        }
        for (int h=0; h<2; ++h)
        {
            if (!horns_.Intact(h)) continue;
            GET_ATTACHMENT(self.edict(),h,mouth_[h],nullptr);
            if (!call.Current() || pose_!=playing || !std::isfinite(mouth_[h].LengthSquared())) return;
            if (!pulse) continue;
            csol::raid::Glow(mouth_[h],0xff6536,9);
            if (!call.Current() || pose_!=playing) return;
            csol::raid::Ring(mouth_[h],0xffcf38,24);
            if (!call.Current() || pose_!=playing) return;
        }
        if (pulse) nextMarker_=now+.15f;
        markers_=true;
    }
    if ((playing == Shockwave || playing == Stomp) && !struck_ && frame_ >= clip.strike)
    {
        struck_ = true;
        if (playing == Shockwave)
        {
            EmitWave(call,self,model_,horns_);
            if (!call.Current() || pose_ != playing) return;
        }
        Attack(call,self);
    }
    else if (playing == Sweep && frame_ >= model_.armFirst && armSample_ < model_.armCount)
    {
        const int first = armSample_;
        armSample_ = std::min(model_.armCount,1 + int((frame_-model_.armFirst)*2));
        if (first < armSample_ && frame_ <= model_.armFirst + .5f*model_.armCount + .05f*clip.fps)
            Attack(call,self,first,armSample_);
    }
    if (!call.Current() || pose_ != playing || frame_ < clip.last) return;
    if (playing == Death || playing == CrouchDeath) self.pev->nextthink = removeAt_;
    else Begin(self,playing == Sweep ? Crouch : Walk,now);
}

void SirenBehavior::Injured(CCSOLScenarioMonster& self, CBasePlayer*, float now, float)
{
    if (pose_ == Walk && now >= nextFlinch_)
    {
        nextFlinch_ = now + 2;
        Begin(self,Flinch,now);
    }
}

void SirenBehavior::Die(CCSOLScenarioMonster& self, const std::shared_ptr<CCSOLScenarioRuntime>& runtime,
                       const CSOLMonsterDeathArguments& args)
{
    CSOLMonsterDeathCall call(runtime->session->Map(),runtime->gameplay->Deaths().Requests(),self,args);
    if (!call.Current() || self.pev->deadflag != DEAD_NO) return;
    if (pendingDrop_)
    {
        pendingDrop_=false;
        csol::raid::Salvage(self);
        if (!call.Current()) return;
    }
    const float now = gpGlobals->time;
    const bool low = pose_ == Crouch || pose_ == Sweep ||
        (pose_ == Sit && frame_ >= model_.clips[Sit].last*.5f);
    ReleaseGrip();
    Begin(self,low ? CrouchDeath : Death,now);
    self.pev->health = 0;
    self.pev->takedamage = DAMAGE_NO;
    self.pev->deadflag = DEAD_DEAD;
    self.pev->solid = SOLID_NOT;
    self.pev->velocity = g_vecZero;
    self.pev->nextthink = now + ThinkInterval;
    const auto& clip = model_.clips[pose_];
    removeAt_ = now + clip.last/clip.fps + 6;
    csol::special::AwardKill(*runtime, call);
}
}

bool csol::scenario::enchant::fx::Host::Charging(CCSOLScenarioMonster& monster)
{
    const auto* siren = dynamic_cast<const SirenBehavior*>(monster.Behavior());
    return siren && siren->Charging();
}

void csol::scenario::enchant::fx::Host::Interrupt(CCSOLScenarioMonster& monster)
{
    if (auto* siren = dynamic_cast<SirenBehavior*>(monster.Behavior()))
        siren->Interrupt(monster);
}

class CSOLSirenHead final : public CCSOLScenarioMonster
{
public:
    void Spawn() override;
    void SetObjectCollisionBox() override;
    void TraceAttack(entvars_t* actor,float damage,Vector direction,TraceResult* trace,int bits) override
    {
        const EHANDLE owner(this);
        const auto pin=RetainBehavior();
        const bool hit=trace && trace->pHit==edict() && damage>0 && (bits&DMG_BULLET);
        const auto point=hit ? trace->vecEndPos : g_vecZero;
        const float prior=gMultiDamage.hEntity.Get<CBaseEntity>()==this ? gMultiDamage.amount : 0;
        CCSOLScenarioMonster::TraceAttack(actor,damage,direction,trace,bits);
        if (!hit || owner.Get<CBaseEntity>()!=this || Behavior()!=pin.get() ||
            gMultiDamage.hEntity.Get<CBaseEntity>()!=this) return;
        if (auto* ai=dynamic_cast<SirenBehavior*>(pin.get()))
            ai->MarkHorn(actor,point,direction,gMultiDamage.amount-prior,prior);
    }
};
LINK_ENTITY_TO_CLASS(monster_siren_head, CSOLSirenHead, CCSEntity)

void CSOLSirenHead::SetObjectCollisionBox()
{
    const auto* model = Pool() ? csol::siren::CurrentModel(Pool()->EntityAccess()) : nullptr;
    if (!model) { CBaseEntity::SetObjectCollisionBox(); return; }
    pev->absmin = pev->origin + Vector(-model->clipRadius,-model->clipRadius,model->clipBottom);
    pev->absmax = pev->origin + Vector(model->clipRadius,model->clipRadius,model->clipTop);
}

void CSOLSirenHead::Spawn()
{
    if (Pool()) return;
    CSOLScenarioSdkScope scope;
    const auto access = scope.EntityAccess();
    const auto runtime = CSOL_ScenarioRuntimeForAccess(access.get());
    const auto* model = csol::siren::CurrentModel(access);
    if (!scope.Current() || !model || !csol::special::Playable(runtime) ||
        !std::isfinite(pev->origin.LengthSquared()) || !std::isfinite(pev->angles.y))
    { UTIL_Remove(this); return; }
    const auto session = runtime->session;
    auto& pool = session->Monsters();
    if (!pool.AttachSpecial(CSOLSpecialKind::SirenHead,*this,SirenType)) { UTIL_Remove(this); return; }
    CSOLMonsterSpawnCall call(session->Map(),pool,runtime->gameplay->Deaths().Requests(),*this);
    auto ai = std::make_unique<SirenBehavior>(runtime,*model);
    auto* actor = ai.get();
    if (!InstallBehavior(std::move(ai))) { call.ReturnIncomplete(); return; }
    const auto pin = RetainBehavior();
    pev->angles.x = pev->angles.z = 0;
    pev->team = TERRORIST;
    pev->flags |= FL_MONSTER;
    pev->movetype = MOVETYPE_NONE;
    pev->solid = SOLID_SLIDEBOX;
    pev->view_ofs = Vector(0,0,36);
    SET_MODEL(edict(),csol::siren::Model);
    if (!call.Current()) return;
    if (!actor->Start(call,*this)) { call.ReturnIncomplete(); return; }
    int survivors{};
    for (int slot = 1; slot <= gpGlobals->maxClients; ++slot)
    {
        auto* player = dynamic_cast<CBasePlayer*>(CSOL_ScenarioPlayerEntity(slot,access));
        if (!call.Current()) return;
        if (Survivor(player)) ++survivors;
    }
    const int difficulty = std::clamp(int(session->Difficulty().SelectedRow()),1,7);
    pev->health = pev->max_health = SirenType.health*(1+.25f*std::max(0,survivors-1)+.10f*(difficulty-1));
    pev->deadflag = DEAD_NO;
    pev->takedamage = DAMAGE_AIM;
}
