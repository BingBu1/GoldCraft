// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "../../ammo_enchant_combat.h"
#include "scp682.h"
#include "scp682_regeneration.h"
#include "special_combat.h"
#include "../core/scenario_player_runtime.h"
#include "../core/game_rules_gate.h"
#include "../core/scenario_drops.h"
#include "../core/scenario_breakable.h"
#include "../core/scenario_entity_lookup.h"
#include "../core/scenario_gameplay.h"
#include "../core/scenario_runtime.h"
#include "../monsters/scenario_monster_damage.h"
#include "../monsters/scenario_monster_follow.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <optional>

extern float (*g_pBoneTransform)[MAXSTUDIOBONES][3][4];

namespace
{
constexpr char Model[] = "models/scp682/scp682.mdl";
enum Pose { Run, Idle, Right, Left, Death, PoseCount };
constexpr std::array Labels{"SCP_862_Run", "SCP_862_Idle", "SCP_862_Attack_Right",
    "SCP_862_Attack_Left", "SCP_862_Death"};
constexpr char BreathSound[] = "scp682/breath.wav";
constexpr std::array Sounds{"scp682/run_near.wav", "scp682/run_far.wav", BreathSound,
    "scp682/attack_r.wav", "scp682/bite_r.wav", "scp682/attack_l.wav", "scp682/bite_l.wav",
    "scp682/death.wav", "scp682/fall.wav", "scp682/settle.wav"};
struct Cue { int frame{}, sound{}, channel{}; };
struct Clip
{
    int sequence{}, endFrame{}, count{};
    float fps{};
    std::array<Cue, 3> cues{};
    int biteFrame{-1};
};
struct ToothVertex { int bone; Vector point; };
struct Jaw
{
    std::vector<Vector> teeth, openingTeeth;
    Vector mouth, center;
    float radius{}, heading{};
};
struct Assets
{
    std::array<Clip, PoseCount> clips{};
    std::vector<ToothVertex> teeth;
    std::array<Jaw, 2> jaws;
    float radius{}, bottom{}, top{};
};
std::weak_ptr<const CSOLScenarioEntityAccess> assetMap;
Assets assets;

// This is a custom gameplay record. Its identity is private to the special
// slot and never enters a map's monster table, quotas or trigger counters.
const csol::scenario::MonsterType ReptileType{.id = -682, .appearance = "scp682",
    .attackDamage = 85, .health = 10000, .bonusMoney = 4000, .priority = 3, .propensity = 1};
constexpr csol::scenario::MonsterAppearance ReptileHull{.name = "scp682", .model = Model,
    .mins = {-38,-18,0}, .maxs = {34,18,56}, .centroidZ = 28, .eyesZ = 37};
constexpr float ThinkInterval = 0.075f;
constexpr float PlaneContactTolerance = 2.f / 32.f; // GoldSrc biases each contact by 1/32.
constexpr float BiteLunge = 112.f;
constexpr float BiteWindup = .35f;
constexpr float PounceWarning = .25f;
constexpr float PounceSpeed = 520.f;
constexpr float PounceDuration = 1.1f;

Vector ForwardAt(float yaw)
{
    const float angle = yaw * (3.14159265f/180.f);
    return Vector(std::cos(angle),std::sin(angle),0);
}

Vector RotateJaw(const Vector& point, const Vector& forward)
{
    return Vector(forward.x*point.x-forward.y*point.y,forward.y*point.x+forward.x*point.y,point.z);
}

template<class T> const T* Table(const byte* bytes, int size, int offset, int count)
{
    if (offset < int(sizeof(studiohdr_t)) || offset > size || count < 1 ||
        size_t(count) > size_t(size - offset) / sizeof(T)) return nullptr;
    return reinterpret_cast<const T*>(bytes + offset);
}

// The model author put the upper and lower tooth rows in a separate Studio
// mesh. Read its unique skinned vertices once, irrespective of strip/fan order.
bool ReadTeeth(const byte* bytes, int size, const studiohdr_t& hdr, std::vector<ToothVertex>& out)
{
    const auto* textures = Table<mstudiotexture_t>(bytes, size, hdr.textureindex, hdr.numtextures);
    const auto* skins = Table<short>(bytes, size, hdr.skinindex, hdr.numskinref);
    const auto* parts = Table<mstudiobodyparts_t>(bytes, size, hdr.bodypartindex, hdr.numbodyparts);
    if (!textures || !skins || !parts || hdr.numbones <= 0 || hdr.numbones > MAXSTUDIOBONES) return false;
    for (int i = 0; i < hdr.numbodyparts; ++i)
    {
        const auto* model = Table<mstudiomodel_t>(bytes, size, parts[i].modelindex, parts[i].nummodels);
        if (!model) return false;
        const auto* meshes = Table<mstudiomesh_t>(bytes, size, model->meshindex, model->nummesh);
        const auto* verts = Table<Vector>(bytes, size, model->vertindex, model->numverts);
        const auto* bones = Table<byte>(bytes, size, model->vertinfoindex, model->numverts);
        if (!meshes || !verts || !bones) return false;
        std::vector<bool> seen(model->numverts);
        for (int j = 0; j < model->nummesh; ++j)
        {
            const auto& mesh = meshes[j];
            if (mesh.skinref < 0 || mesh.skinref >= hdr.numskinref) return false;
            const int skin = skins[mesh.skinref];
            if (skin < 0 || skin >= hdr.numtextures) return false;
            if (std::strncmp(textures[skin].name, "teeth.bmp", sizeof textures[skin].name)) continue;
            int offset = mesh.triindex;
            for (;;)
            {
                const short* command = Table<short>(bytes, size, offset, 1);
                if (!command) return false;
                const int count = std::abs(int(*command));
                if (!count) break;
                offset += sizeof(short);
                const short* strip = Table<short>(bytes, size, offset, count * 4);
                if (!strip || count < 3) return false;
                offset += count * 4 * sizeof(short);
                for (int k = 0; k < count; ++k)
                {
                    const int v = strip[k * 4];
                    if (v < 0 || v >= model->numverts || bones[v] >= hdr.numbones) return false;
                    if (seen[v]) continue;
                    if (!std::isfinite(verts[v].LengthSquared()) || out.size() >= 2048) return false;
                    seen[v] = true;
                    out.push_back({bones[v], verts[v]});
                }
            }
        }
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.bone < b.bone; });
    return !out.empty();
}

bool ReadAssets(const byte* bytes, int size, Assets& out)
{
    if (!bytes || size < int(sizeof(studiohdr_t))) return false;
    const auto* hdr = reinterpret_cast<const studiohdr_t*>(bytes);
    if (hdr->id != 0x54534449 || hdr->version != 10 || hdr->length != size ||
        !Table<mstudioattachment_t>(bytes, size, hdr->attachmentindex, hdr->numattachments)) return false;
    const auto* sequences = Table<mstudioseqdesc_t>(bytes, size, hdr->seqindex, hdr->numseq);
    if (!sequences || hdr->numseq != PoseCount) return false;
    std::array<bool, Sounds.size()> seen{};
    for (int p = 0; p < PoseCount; ++p)
    {
        const auto* seq = std::find_if(sequences, sequences + hdr->numseq, [&](const auto& s)
        { return !std::strncmp(s.label, Labels[p], sizeof s.label); });
        if (seq == sequences + hdr->numseq || seq->numframes < 2 || !(seq->fps > 0 && seq->fps <= 120) ||
            bool(seq->flags & STUDIO_LOOPING) != (p == Idle || p == Run)) return false;
        auto& clip = out.clips[p];
        const auto* events = Table<mstudioevent_t>(bytes, size, seq->eventindex, seq->numevents);
        if (!events || seq->numevents > int(clip.cues.size())) return false;
        clip = {int(seq - sequences), seq->numframes - 1, seq->numevents, seq->fps};
        for (int i = 0; i < clip.count; ++i)
        {
            const auto& event = events[i];
            const auto sound = std::find_if(Sounds.begin(), Sounds.end(), [&](const char* path)
            { return !std::strncmp(event.options, path, sizeof event.options); });
            if (sound == Sounds.end() || (event.event != 1004 && event.event != 1008) ||
                event.frame < 0 || event.frame > clip.endFrame || (i && event.frame < events[i-1].frame)) return false;
            const int index = int(sound - Sounds.begin());
            if (seen[index]) return false;
            seen[index] = true;
            clip.cues[i] = {event.frame, index, event.event == 1004 ? CHAN_BODY : CHAN_VOICE};
            if ((p == Right && index == 4) || (p == Left && index == 6)) clip.biteFrame = event.frame;
        }
        const float x = std::max(std::abs(seq->bbmin.x), std::abs(seq->bbmax.x));
        const float y = std::max(std::abs(seq->bbmin.y), std::abs(seq->bbmax.y));
        const float radius = std::hypot(x, y);
        if (!std::isfinite(radius) || !std::isfinite(seq->bbmin.z) || !std::isfinite(seq->bbmax.z)) return false;
        out.radius = std::max(out.radius, radius + 2);
        out.bottom = std::min(out.bottom, seq->bbmin.z - 2);
        out.top = std::max(out.top, seq->bbmax.z + 2);
    }
    return out.clips[Right].biteFrame > 0 && out.clips[Left].biteFrame > 0 &&
        std::all_of(seen.begin(), seen.end(), [](bool used) { return used; }) &&
        ReadTeeth(bytes, size, *hdr, out.teeth);
}

// Capture the contact pose at the sound event itself. Right and Left sweep
// into opposite signed yaw offsets from those implied by their clip names.
bool PrepareJaws(CSOLMonsterSpawnCall& call, CCSOLScenarioMonster& monster)
{
    if (!assets.jaws[0].teeth.empty()) return true;
    if (!g_pBoneTransform || !g_engfuncs.pfnGetBonePosition || !g_engfuncs.pfnGetAttachment) return false;
    std::array<Jaw, 2> jaws;
    const Vector origin = monster.pev->origin;
    const float yaw = monster.pev->angles.y;
    monster.pev->angles.y = 0;
    for (Pose pose : {Right, Left})
    {
        auto& jaw = jaws[pose - Right];
        const auto& clip = assets.clips[pose];
        monster.pev->sequence = clip.sequence;
        monster.pev->frame = clip.biteFrame * 256.f / clip.endFrame;
        GET_ATTACHMENT(monster.edict(), 0, jaw.mouth, nullptr);
        if (!call.Current()) return false;
        jaw.mouth -= origin;
        for (int offset : {-1,0})
        {
            monster.pev->frame = (clip.biteFrame + offset) * 256.f / clip.endFrame;
            auto& points = offset ? jaw.openingTeeth : jaw.teeth;
            points.reserve(assets.teeth.size());
            int bone = -1;
            for (const auto& tooth : assets.teeth)
            {
                if (bone != tooth.bone)
                {
                    bone = tooth.bone;
                    GET_BONE_POSITION(monster.edict(),bone,nullptr,nullptr);
                    if (!call.Current()) return false;
                }
                const auto& mat = (*g_pBoneTransform)[bone];
                Vector point;
                for (int axis = 0; axis < 3; ++axis)
                    point[axis] = DotProduct(tooth.point,Vector(mat[axis])) + (mat[axis][3]-origin[axis]);
                if (!std::isfinite(point.LengthSquared())) return false;
                points.push_back(point);
                if (!offset) jaw.center += point;
            }
        }
        jaw.center /= float(jaw.teeth.size());
        jaw.heading = UTIL_VecToYaw(jaw.center);
        for (const auto& point : jaw.teeth)
            jaw.radius = std::max(jaw.radius, (point - jaw.center).Length());
    }
    monster.pev->angles.y = yaw;
    assets.jaws = std::move(jaws);
    return true;
}

using csol::special::Survivor;
using csol::special::Playable;

void Hull(float yaw, Vector& lo, Vector& hi)
{
    const float a = yaw * (3.14159265f / 180), c = std::cos(a), s = std::sin(a);
    const float x = std::abs(c) * 36 + std::abs(s) * 18;
    const float y = std::abs(s) * 36 + std::abs(c) * 18;
    lo = Vector(-2*c-x, -2*s-y, 0);
    hi = Vector(-2*c+x, -2*s+y, 56);
}

bool IsDoorBrush(edict_t* hit)
{
    return hit && !hit->free && hit->v.solid == SOLID_BSP &&
        (FClassnameIs(hit, "func_door") || FClassnameIs(hit, "func_door_rotating"));
}

bool IsMonsterTouchBarrier(edict_t* hit)
{
    if (!hit || hit->free || hit->v.solid != SOLID_BSP || (hit->v.flags & FL_KILLME) ||
        !FClassnameIs(hit, "zbsbreak")) return false;
    auto* wall = CBaseEntity::Instance(hit);
    return wall && wall->m_pfnTouch == static_cast<CBaseEntity::touchfn_t>(&CCSOLScenarioBreakable::MonsterTouch);
}

bool WalkableLanding(const TraceResult& tr)
{
    return !tr.fStartSolid && !tr.fAllSolid && tr.flFraction < 1 &&
        tr.vecPlaneNormal.z > .7f && (!tr.pHit || tr.pHit->v.solid == SOLID_BSP);
}

class ReptileBehavior final : public csol::special::Combat
{
public:
    explicit ReptileBehavior(const std::shared_ptr<CCSOLScenarioRuntime>& runtime) : Combat(runtime) {}
    void Think(CCSOLScenarioMonster& monster) override;
    void Injured(CCSOLScenarioMonster& monster, CBasePlayer*, float now, float dealt) override;
    void Start(CCSOLScenarioMonster& monster, float now);
private:
    void Animate(CCSOLScenarioMonster& monster, Pose pose, float now);
    bool Advance(CSOLMonsterSpawnCall& call, float now);
    void Bite(CSOLMonsterSpawnCall& call, const Vector& closingOrigin, float openFraction);
    bool ClearContact(CSOLMonsterSpawnCall&, CBasePlayer&, const Vector& mouth, const Vector& contact) const;
    void BeginBite(CCSOLScenarioMonster&, CBasePlayer&, Pose, float now, bool pouncing);
    bool Pounce(CSOLMonsterSpawnCall&, CBasePlayer&, Pose, float now, float dt);
    std::optional<float> BiteTravel(CSOLMonsterSpawnCall& call, CBasePlayer& target, Pose pose, float reach) const;
    bool GroundStepClear(CSOLMonsterSpawnCall& call, const Vector& forward, float stride) const;
    float WalkSupported(CSOLMonsterSpawnCall& call, const Vector& direction, float length) const;
    bool RecoverySiteFits(CSOLMonsterSpawnCall&, const Vector& from, Vector& to) const override;
    float RecoveryWalk(CSOLMonsterSpawnCall& call, const Vector& direction, float stride) override
    { return WalkSupported(call, direction, stride); }
    void AdvanceLunge(CSOLMonsterSpawnCall& call, float dt);
    bool TraceLanding(CSOLMonsterSpawnCall& call, const Vector& high, const Vector& low, TraceResult& tr,
                      IGNORE_MONSTERS actors = dont_ignore_monsters) const;
    bool SettleSlopeTurn(CSOLMonsterSpawnCall& call, float facing, const Vector& oldLo, const Vector& oldHi);
    bool SlopeTurnFooting(CSOLMonsterSpawnCall& call, const TraceResult& landing,
                          const Vector& lo, const Vector& hi) const;
    float MakeTurningRoom(CSOLMonsterSpawnCall& call, float facing, const Vector& lo, const Vector& hi, float stride);
    void Move(CSOLMonsterSpawnCall& call, const CCSOLScenarioNavigation& nav, float now, float dt);
    void Die(CCSOLScenarioMonster& monster, const std::shared_ptr<CCSOLScenarioRuntime>& runtime,
        const CSOLMonsterDeathArguments& arguments) override;
    void Counter(CCSOLScenarioMonster&,CBasePlayer*,float&,float, csol::raid::Type,bool,bool,bool) override;
    bool ShellTick(CSOLMonsterSpawnCall&,CCSOLScenarioMonster&,float now);
    bool Heal(CCSOLScenarioMonster& monster,float now)
    {
        const bool sound=regen_.Advance(now,monster.pev->health,monster.pev->max_health);
        // A cleared quarter stays cleared even after a long pursuit.
        const float ceiling=(4-shell_.stage)*.25f*monster.pev->max_health;
        monster.pev->health=std::min(ceiling,monster.pev->health);
        return sound;
    }
    csol::raid::Shell shell_;
    csol::raid::Shell::Change pendingShell_{};
    bool prone_{}, boosted_{};
    void SyncBoost(CCSOLScenarioMonster& monster, float now);
    void BeforeHit(CCSOLScenarioMonster& monster, float now) override
    {
        SyncBoost(monster, now);
        if (!prone_) Heal(monster,now);
    }

    struct Doorway
    {
        CSOLNavBlockedEdge edge;
        Vector start, end;
        std::array<Vector, 2> around{};
        int waypoint{2};
        bool waiting{};
    };
    std::optional<Doorway> door_;
    void FindDoorBypass(CSOLMonsterSpawnCall& call, const CCSOLScenarioNavWorld& world, const entvars_t& door,
                        const Vector& feet, Doorway& passage) const;
    bool DoorChanged(CSOLMonsterSpawnCall& call, const CCSOLScenarioNavWorld& world, const Vector& feet);
    bool FindGoalDoor(CSOLMonsterSpawnCall& call, const CCSOLScenarioNavWorld& world, const Vector& goal);
    std::span<const CSOLNavBlockedEdge> Exclusions(csol::special::PursuitExclusions& scratch) const;

    CCSOLMonsterPathFollower path_;
    EHANDLE biterTarget_;
    int biteLife_{};
    enum class Charge { Ready, Warning, Running };
    Charge charge_{Charge::Ready};
    Pose chargeSide_{Right};
    Vector chargeDirection_{}, lastPrey_{};
    float chargeAt_{}, chargeUntil_{}, nextCharge_{}, retreatTime_{}, lungeMoved_{};
    bool chargeBite_{};
    csol::special::Scp682Regeneration regen_;
    Pose pose_{Idle};
    int cue_{};
    float frame_{}, sample_{}, rate_{1}, nextTarget_{}, nextRoute_{}, speed_{}, removeAt_{};
    Vector routeGoal_{}, via_{};
    float retryAt_{}, viaUntil_{}, forgetEdges_{}, nextTurnStep_{};
    std::array<CSOLNavBlockedEdge, csol::special::MaxRecentBlockedEdges> blocked_{};
    size_t blockedCount_{}, nextEdge_{};
};
}

void CSOL_PrecacheScp682(const std::shared_ptr<const CSOLScenarioEntityAccess>& access)
{
    assetMap.reset();
    if (!access || !access->Allowed() || !g_engfuncs.pfnLoadFileForMe || !g_engfuncs.pfnFreeFile ||
        !g_engfuncs.pfnGetFileSize || !g_engfuncs.pfnPrecacheModel || !g_engfuncs.pfnPrecacheSound) return;
    int size{};
    byte* file = LOAD_FILE_FOR_ME(const_cast<char*>(Model), &size);
    Assets candidate{};
    const bool valid = ReadAssets(file, size, candidate);
    if (file) FREE_FILE(file);
    if (!access->Allowed()) return;
    if (!valid) { ALERT(at_console, "[Special Infected] SCP-682 model unavailable or incompatible.\n"); return; }
    for (const char* sound : Sounds)
    {
        const auto path = std::string("sound/") + sound;
        const int bytes = GET_FILE_SIZE(path.c_str());
        if (!access->Allowed()) return;
        if (bytes <= 0) { ALERT(at_console, "[Special Infected] missing %s\n", path.c_str()); return; }
    }
    if (PRECACHE_MODEL(Model) <= 0 || !access->Allowed()) return;
    for (const char* sound : Sounds)
        if (PRECACHE_SOUND(sound) <= 0 || !access->Allowed()) return;
    assets = std::move(candidate);
    assetMap = access;
}

bool CSOL_Scp682Ready()
{
    const auto access = assetMap.lock();
    return access && access->Allowed();
}

class CSOLScp682 final : public CCSOLScenarioMonster
{
public:
    void Spawn() override;
    void SetObjectCollisionBox() override;
};

LINK_ENTITY_TO_CLASS(monster_scp682, CSOLScp682, CCSEntity)

void CSOLScp682::SetObjectCollisionBox()
{
    if (!Pool()) { CBaseEntity::SetObjectCollisionBox(); return; }
    pev->absmin = pev->origin + Vector(-assets.radius, -assets.radius, assets.bottom);
    pev->absmax = pev->origin + Vector( assets.radius,  assets.radius, assets.top);
}

void CSOLScp682::Spawn()
{
    if (Pool()) return; // A second DispatchSpawn cannot reset an active life.
    CSOLScenarioSdkScope scope;
    const auto access = scope.EntityAccess();
    const auto runtime = CSOL_ScenarioRuntimeForAccess(access.get());
    if (!scope.Current() || !Playable(runtime) || assetMap.lock() != access ||
        !std::isfinite(pev->origin.x) || !std::isfinite(pev->origin.y) ||
        !std::isfinite(pev->origin.z) || !std::isfinite(pev->angles.y))
    { UTIL_Remove(this); return; }

    const auto session = runtime->session;
    auto& pool = session->Monsters();
    if (!pool.AttachSpecial(CSOLSpecialKind::Scp682, *this, ReptileType)) { UTIL_Remove(this); return; }
    CSOLMonsterSpawnCall call(session->Map(), pool, runtime->gameplay->Deaths().Requests(), *this);
    auto behavior = std::make_unique<ReptileBehavior>(runtime);
    auto* ai = behavior.get();
    if (!InstallBehavior(std::move(behavior))) { call.ReturnIncomplete(); return; }
    const auto pin = RetainBehavior();
    pev->angles.x = pev->angles.z = 0;
    pev->team = TERRORIST;
    pev->flags |= FL_MONSTER;
    pev->movetype = MOVETYPE_STEP;
    pev->solid = SOLID_SLIDEBOX;
    pev->gravity = 1;
    pev->view_ofs = Vector(0,0,37);
    SET_MODEL(edict(), Model);
    if (!call.Current()) return;
    Vector lo, hi;
    Hull(pev->angles.y, lo, hi);
    UTIL_SetSize(pev, lo, hi);
    if (!call.Current()) return;
    const Vector origin = pev->origin;
    UTIL_SetOrigin(pev, origin);
    if (!call.Current()) return;
    TraceResult tr{};
    TRACE_MONSTER_HULL(edict(), origin, origin, dont_ignore_monsters, edict(), &tr);
    if (!call.Current()) return;
    if (tr.fStartSolid || tr.fAllSolid) { pool.Free(*this); return; }
    // Support the centre and all four corners; a placement on a ledge can
    // have a clear hull and still leave the torso suspended over the void.
    for (const Vector& offset : std::array{Vector(0,0,0), Vector(lo.x,lo.y,0), Vector(lo.x,hi.y,0),
        Vector(hi.x,lo.y,0), Vector(hi.x,hi.y,0)})
    {
        const Vector point = origin + offset;
        UTIL_TraceLine(point + Vector(0,0,2), point - Vector(0,0,18), dont_ignore_monsters, edict(), &tr);
        if (!call.Current()) return;
        if (tr.fStartSolid || tr.fAllSolid || tr.flFraction >= 1 || tr.vecPlaneNormal.z < .7f ||
            (tr.pHit && tr.pHit->v.solid != SOLID_BSP)) { pool.Free(*this); return; }
    }
    if (!RefreshTraceHull() || !call.Current() || !PrepareJaws(call, *this)) { call.ReturnIncomplete(); return; }
    int humans{};
    for (int i = 1; i <= gpGlobals->maxClients; ++i)
    {
        auto* player = dynamic_cast<CBasePlayer*>(CSOL_ScenarioPlayerEntity(i, access));
        if (!call.Current()) return;
        if (csol::special::JoinedHuman(player)) ++humans;
    }
    const int difficulty = std::clamp(int(session->Difficulty().SelectedRow()), 1, 7);
    pev->health = pev->max_health = ReptileType.health * (1 + .25f * std::max(0, humans - 1) + .10f * (difficulty - 1));
    pev->takedamage = DAMAGE_AIM;
    pev->deadflag = DEAD_NO;
    ai->Start(*this, gpGlobals->time);
    SetThink(&CCSOLScenarioMonster::BehaviorThink);
    pev->nextthink = gpGlobals->time + ThinkInterval;
}

namespace
{
void ReptileBehavior::Animate(CCSOLScenarioMonster& monster, Pose pose, float now)
{
    pose_ = pose;
    lungeMoved_ = 0;
    chargeBite_ = false;
    cue_ = 0;
    frame_ = 0;
    rate_ = 1;
    monster.pev->sequence = assets.clips[pose].sequence;
    monster.pev->frame = 0;
    monster.pev->animtime = now;
    monster.pev->framerate = 1;
}

void ReptileBehavior::Start(CCSOLScenarioMonster& monster, float now)
{
    Animate(monster, Idle, now);
    recovery_.Placed(monster.pev->origin);
    sample_ = now;
    regen_.Reset(now);
}

bool ReptileBehavior::Advance(CSOLMonsterSpawnCall& call, float now)
{
    auto* monster = call.Current();
    if (!monster) return false;
    const auto pose = pose_;
    const auto& clip = assets.clips[pose];
    const float elapsed = std::max(0.f,now-sample_);
    const float previous = frame_;
    float next = previous + elapsed*clip.fps*rate_;
    Vector closingOrigin{};
    float openFraction = 0;
    if ((pose == Right || pose == Left) && !wallSwing_ && previous < clip.biteFrame)
    {
        const float framesPerSecond = clip.biteFrame / BiteWindup;
        const float toContact = (clip.biteFrame-previous)/framesPerSecond;
        const float movingTime = std::min(toContact,elapsed);
        const float at = std::min(float(clip.biteFrame),previous+elapsed*framesPerSecond);
        const Vector from = monster->pev->origin;
        auto* prey = biterTarget_.Get<CBasePlayer>();
        const bool sameLife = Survivor(prey) && prey->m_iNumSpawns == biteLife_;
        if (sameLife) AdvanceLunge(call,movingTime);
        if (!(monster = call.Current()) || pose_ != pose) return false;
        if (sameLife && biterTarget_.Get<CBasePlayer>() == prey && Survivor(prey) && prey->m_iNumSpawns == biteLife_)
        {
            // Relative motion during the final model frame, including the player's real strafe.
            const float part = std::clamp((at-std::max(previous,float(clip.biteFrame-1))) /
                                          std::max(.001f,at-previous),0.f,1.f);
            Vector preyStep = prey->pev->origin-lastPrey_;
            if (preyStep.LengthSquared() > 128.f*128.f) preyStep = g_vecZero;
            closingOrigin = monster->pev->origin + (from-monster->pev->origin+preyStep)*part;
            openFraction = part > 0 ? std::clamp(clip.biteFrame-previous,0.f,1.f) : 0;
            lastPrey_ = prey->pev->origin;
        }
        next = elapsed >= toContact ? clip.biteFrame+(elapsed-toContact)*clip.fps : at;
        rate_ = monster->pev->framerate = next >= clip.biteFrame ? 1.f : framesPerSecond/clip.fps;
    }
    const bool loop = pose == Run || pose == Idle;
    // A stalled server resumes the current gait cycle without replaying
    // footsteps for every skipped cycle. A one-shot attack still crosses its cue.
    if (loop && next >= clip.endFrame)
    {
        next = std::fmod(next, float(clip.endFrame));
        cue_ = 0;
    }
    frame_ = std::min(next, float(clip.endFrame));
    monster->pev->frame = std::min(255.f, frame_ * 256.f / clip.endFrame);
    monster->pev->animtime = now;
    while (cue_ < clip.count && clip.cues[cue_].frame <= frame_)
    {
        const auto event = clip.cues[cue_++];
        if (!(chargeBite_ && (event.sound == 3 || event.sound == 5)))
            EMIT_SOUND(monster->edict(), event.channel, Sounds[event.sound], 1, ATTN_NORM);
        if (!(monster = call.Current()) || pose_ != pose) return false;
        if ((pose == Right && event.sound == 4) || (pose == Left && event.sound == 6))
        {
            Bite(call,closingOrigin,openFraction);
            if (!(monster = call.Current()) || pose_ != pose) return false;
        }
    }
    if ((pose == Right || pose == Left) && next >= clip.endFrame) Animate(*monster, Idle, now);
    return true;
}

bool ReptileBehavior::ClearContact(CSOLMonsterSpawnCall& call, CBasePlayer& target,
                                   const Vector& mouth, const Vector& contact) const
{
    auto* monster = call.Current();
    if (!monster) return false;
    const EHANDLE victim(&target);
    const int life = target.m_iNumSpawns;
    for (const Vector& from : {monster->pev->origin + Vector(0,0,30),mouth})
    {
        TraceResult tr{};
        UTIL_TraceLine(from,contact,dont_ignore_monsters,dont_ignore_glass,monster->edict(),&tr);
        if (call.Current() != monster || pose_ == Death || victim.Get<CBasePlayer>() != &target ||
            !Survivor(&target) || target.m_iNumSpawns != life) return false;
        if ((tr.fStartSolid || tr.fAllSolid || tr.flFraction < 1) && tr.pHit != target.edict()) return false;
    }
    return true;
}

void ReptileBehavior::Bite(CSOLMonsterSpawnCall& call, const Vector& closingOrigin, float openFraction)
{
    auto* monster = call.Current();
    if (wallSwing_) { StrikeWall(call,ReptileType.attackDamage); return; }
    auto* target = biterTarget_.Get<CBasePlayer>();
    if (!monster || !Survivor(target) || target->m_iNumSpawns != biteLife_) return;
    const auto& jaw = assets.jaws[pose_-Right];
    const Vector forward = ForwardAt(monster->pev->angles.y);
    const Vector end = monster->pev->origin, mouth = end+RotateJaw(jaw.mouth,forward);
    const Vector lo = target->pev->origin+target->pev->mins, hi = target->pev->origin+target->pev->maxs;
    if (openFraction == 0 || jaw.openingTeeth.size() != jaw.teeth.size())
    {
        if (!BiteTravel(call,*target,pose_,0)) return;
    }
    else
    {
        bool hit = false;
        for (size_t i = 0; i < jaw.teeth.size(); ++i)
        {
            const Vector tip = jaw.teeth[i];
            const Vector b = end+RotateJaw(tip,forward);
            const Vector a = closingOrigin+RotateJaw(tip+(jaw.openingTeeth[i]-tip)*openFraction,forward);
            const Vector delta = b-a;
            float enter = 0, leave = 1;
            for (int axis = 0; axis < 3; ++axis)
            {
                if (std::abs(delta[axis]) < .0001f)
                {
                    if (a[axis] < lo[axis] || a[axis] > hi[axis]) { leave = -1; break; }
                    continue;
                }
                const float u = (lo[axis]-a[axis])/delta[axis], v = (hi[axis]-a[axis])/delta[axis];
                enter = std::max(enter,std::min(u,v));
                leave = std::min(leave,std::max(u,v));
                if (enter > leave) break;
            }
            if (enter > leave) continue;
            hit = ClearContact(call,*target,mouth,a+delta*((enter+leave)*.5f));
            break;
        }
        if (!hit) return;
    }
    const float damage = chargeBite_ ? 95.f : float(ReptileType.attackDamage);
    biterTarget_ = nullptr;
    target->TakeDamage(monster->pev,monster->pev,damage,DMG_SLASH);
}

// Earliest reachable tooth along this attack's forward motion. Contact lies
// inside both the survivor hull and the actual swept tooth segment.
std::optional<float> ToothContact(const Jaw& jaw, const Vector& forward, const Vector& lo,
                                  const Vector& hi, float reach, Vector& contact)
{
    const auto rotate = [&](const Vector& p) {
        return Vector(forward.x*p.x-forward.y*p.y, forward.y*p.x+forward.x*p.y, p.z);
    };
    const Vector center = rotate(jaw.center), advance = forward * reach;
    for (int axis = 0; axis < 3; ++axis)
        if (center[axis]+jaw.radius+std::max(advance[axis],0.f) < lo[axis] ||
            center[axis]-jaw.radius+std::min(advance[axis],0.f) > hi[axis]) return {};

    const Vector inverse(std::abs(forward.x) > 1e-6f ? 1.f/forward.x : 0.f,
                         std::abs(forward.y) > 1e-6f ? 1.f/forward.y : 0.f, 0);
    std::optional<float> best;
    for (const auto& tooth : jaw.teeth)
    {
        if (tooth.z < lo.z || tooth.z > hi.z) continue;
        const Vector p = rotate(tooth);
        if (p.x >= lo.x && p.x <= hi.x && p.y >= lo.y && p.y <= hi.y)
        {
            contact = p;
            return 0.f;
        }
        if (!reach) continue;
        float enter = 0, leave = reach;
        for (int axis = 0; axis < 2; ++axis)
        {
            if (!inverse[axis])
            {
                if (p[axis] < lo[axis] || p[axis] > hi[axis]) { leave = -1.f; break; }
                continue;
            }
            const float a = (lo[axis]-p[axis])*inverse[axis], b = (hi[axis]-p[axis])*inverse[axis];
            enter = std::max(enter, std::min(a,b));
            leave = std::min(leave, std::max(a,b));
        }
        if (enter > leave) continue;
        // Aim a little inside the hull to absorb float rounding during WALK_MOVE.
        const float travel = std::min(enter + 2.f, (enter + leave)*.5f);
        if (!best || travel < *best)
        {
            best = travel;
            contact = p + forward * travel;
        }
    }
    return best;
}

bool ReptileBehavior::GroundStepClear(CSOLMonsterSpawnCall& call, const Vector& forward, float stride) const
{
    auto* self = call.Current();
    if (!self || pose_ == Death || !(self->pev->flags & FL_ONGROUND)) return false;
    const Vector at = self->pev->origin, end = at + forward * stride, lift(0,0,StepHeight);
    TraceResult tr{};
    TRACE_MONSTER_HULL(self->edict(), at, end, dont_ignore_monsters, self->edict(), &tr);
    if (!call.Current() || pose_ == Death || tr.fStartSolid || tr.fAllSolid || tr.flFraction < 1.f) return false;
    return TraceLanding(call, end + lift, end - lift, tr);
}

bool ReptileBehavior::RecoverySiteFits(CSOLMonsterSpawnCall& call, const Vector& from, Vector& to) const
{
    auto* self = call.Current();
    if (!self || !(self->pev->flags & FL_ONGROUND) || pose_ == Death) return false;
    const auto lo = self->pev->mins, hi = self->pev->maxs;
    const Vector lift(0,0,StepHeight);
    TraceResult tr{};
    TRACE_MONSTER_HULL(self->edict(), to + lift, to - lift, dont_ignore_monsters, self->edict(), &tr);
    if (call.Current() != self || pose_ == Death || !WalkableLanding(tr)) return false;
    to.z = tr.vecEndPos.z;
    const Vector corner = to.z > from.z ? Vector(from.x,from.y,to.z) : Vector(to.x,to.y,from.z);
    const auto sweep = [&](const Vector& a, const Vector& b) {
        TRACE_MONSTER_HULL(self->edict(), a, b, dont_ignore_monsters, self->edict(), &tr);
        return call.Current() == self && pose_ != Death && !tr.fStartSolid && !tr.fAllSolid && tr.flFraction == 1;
    };
    if (!sweep(from,corner) || !sweep(corner,to)) return false;
    for (const Vector& offset : {Vector(0,0,0),Vector(lo.x,lo.y,0),Vector(lo.x,hi.y,0),
                                 Vector(hi.x,lo.y,0),Vector(hi.x,hi.y,0)})
    {
        const Vector p = to + offset;
        UTIL_TraceLine(p + Vector(0,0,2), p - lift, dont_ignore_monsters, self->edict(), &tr);
        if (call.Current() != self || pose_ == Death || !WalkableLanding(tr)) return false;
    }
    return true;
}

float ReptileBehavior::WalkSupported(CSOLMonsterSpawnCall& call, const Vector& direction, float length) const
{
    if (!GroundStepClear(call, direction, length)) return 0;
    auto* self = call.Current();
    if (!self || pose_ == Death) return 0;
    const Vector start = self->pev->origin;
    WALK_MOVE(self->edict(), UTIL_VecToYaw(direction), length, WALKMOVE_NORMAL);
    if (!call.Current() || pose_ == Death) return 0;
    return std::max(0.f, DotProduct(self->pev->origin - start, direction));
}

void ReptileBehavior::BeginBite(CCSOLScenarioMonster& monster, CBasePlayer& prey, Pose side, float now, bool pouncing)
{
    biterTarget_ = &prey;
    biteLife_ = prey.m_iNumSpawns;
    lastPrey_ = prey.pev->origin;
    recovery_.Resume();
    Animate(monster,side,now);
    chargeBite_ = pouncing;
    charge_ = Charge::Ready;
    const auto& clip = assets.clips[side];
    rate_ = monster.pev->framerate = clip.biteFrame/(BiteWindup*clip.fps);
    monster.pev->nextthink = now + 1.f/(clip.fps*rate_);
}

void ReptileBehavior::AdvanceLunge(CSOLMonsterSpawnCall& call, float dt)
{
    auto* self = call.Current();
    auto* prey = biterTarget_.Get<CBasePlayer>();
    if (!self || !Survivor(prey) || prey->m_iNumSpawns != biteLife_) return;
    const Vector facing = ForwardAt(self->pev->angles.y);
    const Vector direction = chargeBite_ ? chargeDirection_ : facing;
    const Vector jaw = self->pev->origin + RotateJaw(assets.jaws[pose_-Right].center,facing);
    const float forwardGap = DotProduct(prey->Center()-jaw,direction);
    const float budget = chargeBite_ ? PounceSpeed*std::min(dt,std::max(0.f,chargeUntil_-sample_)) :
        std::min(BiteLunge-lungeMoved_,dt*BiteLunge/BiteWindup);
    float distance = std::min(budget,forwardGap);
    while (distance > .01f)
    {
        const float step = std::min(StepHeight,distance);
        const float moved = WalkSupported(call,direction,step);
        if (call.Current() != self || pose_ == Death) return;
        lungeMoved_ += moved;
        if (moved+.01f < step)
        {
            if (chargeBite_) chargeUntil_ = sample_;
            return;
        }
        distance -= step;
    }
}

// Aim once when the warning ends. The two authored jaws sit on opposite
// sides of the body, so the physical dash starts from the selected tooth row.
bool ReptileBehavior::Pounce(CSOLMonsterSpawnCall& call, CBasePlayer& prey, Pose side, float now, float dt)
{
    auto* self = call.Current();
    if (!self) return true;
    const auto current = [&] { return call.Current() == self && pose_ != Death &&
        target_.Get<CBasePlayer>() == &prey && Survivor(&prey) && prey.m_iNumSpawns == targetLife_; };
    const Vector facing = ForwardAt(self->pev->angles.y);
    if (charge_ != Charge::Ready) side = chargeSide_;
    const auto& jaw = assets.jaws[side-Right];
    const Vector feet = self->pev->origin, mouth = feet+RotateJaw(jaw.mouth,facing);
    const Vector gap3 = prey.Center() - (feet+RotateJaw(jaw.center,facing));
    const Vector gap(gap3.x,gap3.y,0), velocity(prey.pev->velocity.x,prey.pev->velocity.y,0);
    const float dist = gap.Length2D();
    const Vector ahead = dist > .01f ? gap/dist : facing;
    const float radial = DotProduct(velocity,ahead);
    const float mouthDistance = (prey.Center()-mouth).Length2D();
    const bool retreating = radial > 1.f && radial > .5f*velocity.Length2D();
    if (charge_ == Charge::Ready)
    {
        if (now < nextCharge_ || std::abs(gap3.z) > 62 || mouthDistance < 80.f || mouthDistance > 260.f ||
            DotProduct(ahead,facing) < .7f || !retreating || !(self->pev->flags & FL_ONGROUND))
        { retreatTime_ = 0; return false; }
        retreatTime_ += dt;
        if (retreatTime_ < 2.f*ThinkInterval-.001f) return false;
        if (!ClearContact(call,prey,mouth,prey.Center()) || !current() ||
            !GroundStepClear(call,ahead,dist) || !current()) return !current();
        charge_ = Charge::Warning;
        chargeAt_ = now+PounceWarning;
        chargeSide_ = side;
        nextCharge_ = now+7.f;
        retreatTime_ = 0;
        recovery_.Resume();
        if (pose_ != Run) Animate(*self,Run,now);
        EMIT_SOUND(self->edict(),CHAN_VOICE,Sounds[side == Right ? 3 : 5],1,ATTN_NORM);
        if (!current()) return true;
    }
    self->pev->nextthink = now+.025f;
    float dashTime = dt;
    if (charge_ == Charge::Warning && now >= chargeAt_)
    {
        if (!ClearContact(call,prey,mouth,prey.Center()) || !current())
        { charge_ = Charge::Ready; return true; }
        // Intercept constant retreat. After this moment strafing changes the
        // survivor's path without steering the monster.
        const float speedDifference = PounceSpeed*PounceSpeed-velocity.LengthSquared();
        const float along = DotProduct(gap,velocity);
        float lead = dist/PounceSpeed;
        if (speedDifference > 1.f)
            lead = (along+std::sqrt(along*along+speedDifference*dist*dist))/speedDifference;
        const Vector aim = gap + velocity*std::min(lead,PounceDuration);
        chargeDirection_ = aim.Length2D() > .01f ? aim/aim.Length2D() : facing;
        charge_ = Charge::Running;
        chargeUntil_ = chargeAt_+PounceDuration;
        dashTime = std::min(dt,now-chargeAt_);
    }
    const bool running = charge_ == Charge::Running;
    if (running && now >= chargeUntil_) { charge_ = Charge::Ready; return true; }
    const Vector direction = running ? chargeDirection_ : ahead;
    if (running && DotProduct(gap,direction) <= BiteWindup*std::max(0.f,PounceSpeed-DotProduct(velocity,direction)) &&
        now+BiteWindup <= chargeUntil_)
    {
        BeginBite(*self,prey,side,now,true);
        return true;
    }
    const float speed = running ? PounceSpeed : std::min(std::max(0.f,prey.pev->maxspeed-30.f),
                                                          std::max(speed_,.72f*prey.pev->maxspeed));
    float travel = speed*(running ? dashTime : std::min(dt,PounceWarning));
    if (csol::scenario::enchant::Enabled()) travel *= csol::scenario::enchant::fx::MonsterSpeed(*self);
    while (travel > .01f)
    {
        const float stride = std::min(StepHeight,travel);
        const float moved = WalkSupported(call,direction,stride);
        if (!current()) return true;
        if (moved+.01f < stride) { charge_ = Charge::Ready; break; }
        travel -= stride;
    }
    if (dt > 0) rate_ = self->pev->framerate = (self->pev->origin-feet).Length2D()/(185.f*dt);
    return true;
}

std::optional<float> ReptileBehavior::BiteTravel(CSOLMonsterSpawnCall& call, CBasePlayer& target,
                                                 Pose pose, float reach) const
{
    auto* monster = call.Current();
    if (!monster || (pose != Right && pose != Left)) return {};
    const auto& jaw = assets.jaws[pose - Right];
    const float yaw = monster->pev->angles.y * (3.14159265f / 180);
    const Vector forward(std::cos(yaw), std::sin(yaw), 0);
    const Vector feet = monster->pev->origin, center = target.pev->origin - feet;
    Vector contact;
    const auto travel = ToothContact(jaw, forward, center+target.pev->mins, center+target.pev->maxs, reach, contact);
    if (!travel) return {};
    contact += feet;
    const Vector mouth = feet + forward * *travel + RotateJaw(jaw.mouth,forward);
    if (!ClearContact(call,target,mouth,contact)) return {};
    if (*travel > 0 && !GroundStepClear(call,forward,*travel)) return {};
    return travel;
}

std::span<const CSOLNavBlockedEdge> ReptileBehavior::Exclusions(csol::special::PursuitExclusions& scratch) const
{
    if (!door_) return {blocked_.data(), blockedCount_};
    // A closed door persists independently of the four recent failed crossings.
    std::copy_n(blocked_.begin(), blockedCount_, scratch.begin());
    scratch[blockedCount_] = door_->edge;
    return {scratch.data(), blockedCount_ + 1};
}

void ReptileBehavior::FindDoorBypass(CSOLMonsterSpawnCall& call, const CCSOLScenarioNavWorld& world,
    const entvars_t& door, const Vector& feet, Doorway& passage) const
{
    auto* self = call.Current();
    auto* target = target_.Get<CBasePlayer>();
    if (!self || !Survivor(target)) return;
    const Vector goal = target->pev->origin;
    const int axis = door.absmax.x - door.absmin.x < door.absmax.y - door.absmin.y ? 0 : 1;
    const int side = 1 - axis;
    const bool forward = feet[axis] < (door.absmin[axis] + door.absmax[axis]) * .5f;
    // Leave room for the entire turning hull at the two corners of the brush.
    const float margin = std::hypot(ReptileHull.mins[0], ReptileHull.mins[1]) + 3.f;
    const Vector low = door.absmin, high = door.absmax;
    const auto supported = [&](const Vector& p)
    {
        auto* area = world.AreaAt(p + Vector(0,0,StepHeight), StepHeight*2);
        if (!area || std::abs(area->GetZ(&p) - feet.z) > StepHeight) return false;
        TraceResult tr{};
        UTIL_TraceLine(p + Vector(0,0,StepHeight), p - Vector(0,0,StepHeight), ignore_monsters, self->edict(), &tr);
        return call.Current() && pose_ != Death && !tr.fStartSolid && !tr.fAllSolid &&
            tr.flFraction < 1 && tr.vecPlaneNormal.z >= .7f && tr.pHit && tr.pHit->v.solid == SOLID_BSP;
    };
    const auto swept = [&](const Vector& a, const Vector& b)
    {
        TraceResult tr{};
        TRACE_MONSTER_HULL(self->edict(), a, b, dont_ignore_monsters, self->edict(), &tr);
        return call.Current() && pose_ != Death && !tr.fStartSolid && !tr.fAllSolid && tr.flFraction == 1;
    };
    float best = std::numeric_limits<float>::max();
    for (const float edge : {low[side] - margin, high[side] + margin})
    {
        if (!call.Current() || pose_ == Death) return;
        Vector entry = feet, exit = feet;
        entry[axis] = forward ? low[axis]-margin : high[axis]+margin;
        exit[axis] = forward ? high[axis]+margin : low[axis]-margin;
        entry[side] = exit[side] = edge;
        const float approach = (entry-feet).Length2D();
        const float cost = approach + (exit-goal).Length2D();
        if (approach > 360.f || cost >= best || !supported(entry) || !supported(exit) ||
            !swept(feet, entry) || !swept(entry, exit)) continue;
        passage.around = {entry, exit};
        passage.waypoint = 0;
        best = cost;
    }
}

bool ReptileBehavior::DoorChanged(CSOLMonsterSpawnCall& call, const CCSOLScenarioNavWorld& world, const Vector& feet)
{
    Doorway passage{};
    if (door_) passage = *door_;
    else
    {
        Vector portal;
        if (!path_.HasRoute() || !path_.NextGroundPortal(world, world.AreaAt(feet + Vector(0,0,2)), passage.edge, portal))
            return false;
        Vector toward = portal - feet;
        toward.z = 0;
        const float distance = toward.Length2D();
        // Sample only the upcoming NAV opening inside the follower's lookahead.
        if (distance < 1 || distance > 300) return false;
        toward /= distance;
        constexpr float reach = -ReptileHull.mins[0];
        const Vector center = portal + Vector(0,0,ReptileHull.centroidZ);
        passage.start = center - toward * reach;
        passage.end = center + toward * reach;
    }
    TraceResult tr{};
    UTIL_TraceLine(passage.start, passage.end, ignore_monsters, dont_ignore_glass, call.Current()->edict(), &tr);
    if (!call.Current() || pose_ == Death) return false;
    auto* hit = tr.pHit;
    const bool closed = IsDoorBrush(hit);
    if (closed == door_.has_value()) return false;
    if (closed)
    {
        FindDoorBypass(call, world, hit->v, feet, passage);
        if (!call.Current() || pose_ == Death) return false;
        door_ = passage;
    }
    else door_.reset();
    return true;
}

// When a local obstruction forces a new route, its far end can still use a
// closed door by the player. Inspect that end before walking the same loop.
bool ReptileBehavior::FindGoalDoor(CSOLMonsterSpawnCall& call, const CCSOLScenarioNavWorld& world,
                                  const Vector& goal)
{
    const auto segments = path_.Segments(world);
    if (!path_.ReachesGoal() || segments.size() < 3) return false;
    auto* self = call.Current();
    auto* target = target_.Get<CBasePlayer>();
    if (!self || !Survivor(target) || std::abs(self->pev->origin.z - goal.z) > StepHeight) return false;
    const int life = targetLife_;
    const auto revision = path_.Revision(), generation = world.Generation();
    const auto current = [&] {
        return call.Current() == self && pose_ != Death && path_.Revision() == revision &&
               world.Generation() == generation && target_.Get<CBasePlayer>() == target &&
               Survivor(target) && target->m_iNumSpawns == life;
    };
    constexpr float reach = -ReptileHull.mins[0];
    // The final segment repeats the goal area. Limit work to its nearby
    // approach on this floor. Local corner bypasses use the normal movement probe.
    const int end = static_cast<int>(segments.size()) - 2;
    for (int i = end; i >= std::max(1, end - 7); --i)
    {
        const auto& node = segments[i];
        if ((node.pos - goal).LengthSquared() > 300.f * 300.f) break;
        if (node.how > GO_WEST || node.area == segments[i - 1].area) continue;
        if ((node.pos - self->pev->origin).Length2D() <= 300.f) continue;
        Vector2D direction;
        DirectionToVector2D(static_cast<NavDirType>(node.how), &direction);
        const Vector ahead(direction.x,direction.y,0);
        Doorway passage{};
        passage.edge = {segments[i - 1].area->GetID(),node.area->GetID()};
        passage.start = node.pos + Vector(0,0,ReptileHull.centroidZ) - ahead * 5.f;
        passage.end = passage.start + ahead * (reach + 5.f);
        TraceResult trace{};
        UTIL_TraceLine(passage.start, passage.end, ignore_monsters, dont_ignore_glass, self->edict(), &trace);
        if (!current()) return false;
        if (!IsDoorBrush(trace.pHit)) continue;
        csol::special::PursuitExclusions scratch;
        std::copy_n(blocked_.begin(), blockedCount_, scratch.begin());
        scratch[blockedCount_] = passage.edge;
        if (!world.CanWalkTo(segments.front().area, segments.back().area, goal,
                             std::span(scratch).first(blockedCount_ + 1)))
            return false;
        door_ = passage;
        return true;
    }
    return false;
}

// The top of a fixed-height step can be inside a low ceiling. If the sweep
// comes out into a corridor and hits its floor, recheck from that contact.
bool ReptileBehavior::TraceLanding(CSOLMonsterSpawnCall& call, const Vector& high, const Vector& low,
                                   TraceResult& tr, IGNORE_MONSTERS actors) const
{
    auto* self = call.Current();
    if (!self || pose_ == Death) return false;
    TRACE_MONSTER_HULL(self->edict(), high, low, actors, self->edict(), &tr);
    if (call.Current() != self || pose_ == Death) return false;
    if (tr.fStartSolid && tr.flFraction < 1.f && tr.vecPlaneNormal.z > .7f &&
        (!tr.pHit || tr.pHit->v.solid == SOLID_BSP))
    {
        const Vector contact = tr.vecEndPos;
        const auto* brush = tr.pHit;
        if (tr.fAllSolid)
        {
            const Vector feet = self->pev->origin;
            if (contact.z >= feet.z) return false;
            TRACE_MONSTER_HULL(self->edict(), feet, contact, actors, self->edict(), &tr);
            if (call.Current() != self || pose_ == Death || tr.fStartSolid || tr.fAllSolid || tr.flFraction < 1.f)
                return false;
        }
        TRACE_MONSTER_HULL(self->edict(), contact, low, actors, self->edict(), &tr);
        if (call.Current() != self || pose_ == Death || tr.pHit != brush ||
            std::abs(tr.vecEndPos.z - contact.z) > PlaneContactTolerance / .7f) return false;
    }
    return WalkableLanding(tr);
}

// Rotating a long body on a slope can put the uphill corner just inside the ground.
bool ReptileBehavior::SettleSlopeTurn(CSOLMonsterSpawnCall& call, float facing, const Vector& oldLo, const Vector& oldHi)
{
    auto* self = call.Current();
    if (!self || !(self->pev->flags & FL_ONGROUND) || (self->pev->flags & FL_PARTIALGROUND))
        return false;
    const auto alive = [&] { return call.Current() == self && pose_ != Death; };
    const Vector feet = self->pev->origin;
    TraceResult ground{};
    if (!TraceLanding(call, feet + Vector(0,0,StepHeight), feet, ground) ||
        ground.vecEndPos.z <= feet.z)
        return false;

    // The current body must be able to rise before the new one can settle.
    const Vector lo = self->pev->mins, hi = self->pev->maxs;
    UTIL_SetSize(self->pev, oldLo, oldHi);
    if (!alive()) return false;
    if (ground.vecPlaneNormal.z >= 1.f)
    {
        // At a crest the extended uphill corner can touch the level landing.
        // Bound the lift by how far that corner moved along the supporting slope.
        TraceResult slope{};
        if (!TraceLanding(call, feet, feet - Vector(0,0,StepHeight), slope) ||
            slope.pHit != ground.pHit || slope.vecPlaneNormal.z >= 1.f) return false;

        const Vector& normal = slope.vecPlaneNormal;
        const float dx = normal.x < 0 ? hi.x - oldHi.x : lo.x - oldLo.x;
        const float dy = normal.y < 0 ? hi.y - oldHi.y : lo.y - oldLo.y;
        const float dz = ground.vecEndPos.z - slope.vecEndPos.z;
        if (normal.x * dx + normal.y * dy + normal.z * dz > PlaneContactTolerance) return false;
    }
    TraceResult rise{};
    TRACE_MONSTER_HULL(self->edict(), feet, ground.vecEndPos, dont_ignore_monsters, self->edict(), &rise);
    if (!alive() || rise.fStartSolid || rise.fAllSolid || rise.flFraction < 1.f) return false;
    UTIL_SetSize(self->pev, lo, hi);
    return alive() && WALK_MOVE(self->edict(), facing, 0, WALKMOVE_NORMAL);
}

bool ReptileBehavior::SlopeTurnFooting(CSOLMonsterSpawnCall& call, const TraceResult& landing,
                                       const Vector& lo, const Vector& hi) const
{
    auto* self = call.Current();
    if (!self || pose_ == Death || landing.vecPlaneNormal.z >= 1.f) return false;
    const Vector feet = landing.vecEndPos;
    TraceResult rotated{};
    if (!TraceLanding(call, feet + Vector(0,0,StepHeight), feet, rotated) ||
        rotated.pHit != landing.pHit || rotated.vecEndPos.z <= feet.z) return false;
    const Vector normal = rotated.vecPlaneNormal;
    if (normal.z >= 1.f) return false;

    // The hull touches a slope at its uphill corner. Check the other feet at
    // their heights on that plane before taking a sidestep along a ledge.
    const float uphillX = normal.x < 0.f ? hi.x : lo.x;
    const float uphillY = normal.y < 0.f ? hi.y : lo.y;
    for (float x : {lo.x, hi.x})
        for (float y : {lo.y, hi.y})
        {
            const float drop = (normal.x * (x - uphillX) + normal.y * (y - uphillY)) / normal.z;
            const Vector point = rotated.vecEndPos + Vector(x, y, -drop);
            TraceResult support{};
            UTIL_TraceLine(point + Vector(0,0,2), point - Vector(0,0,StepHeight),
                           dont_ignore_monsters, self->edict(), &support);
            if (call.Current() != self || pose_ == Death || !WalkableLanding(support) ||
                support.pHit != rotated.pHit ||
                std::abs(normal.z * (support.vecEndPos.z - point.z)) > PlaneContactTolerance) return false;
        }
    return true;
}

float ReptileBehavior::MakeTurningRoom(CSOLMonsterSpawnCall& call, float facing, const Vector& lo, const Vector& hi, float stride)
{
    auto* self = call.Current();
    if (!self || stride < 1 || !(self->pev->flags & FL_ONGROUND)) return 0;
    const auto current = [&] { return call.Current() == self && pose_ != Death; };
    const Vector feet = self->pev->origin, oldLo = self->pev->mins, oldHi = self->pev->maxs;
    const float radians = self->pev->angles.y * (3.14159265f / 180);
    const Vector forward(std::cos(radians), std::sin(radians), 0);
    const Vector side(-forward.y, forward.x, 0);
    const Vector lift(0, 0, StepHeight);
    for (const Vector& direction : {-forward, side, -side})
    {
        const Vector end = feet + direction * stride;
        TraceResult tr{};
        TRACE_MONSTER_HULL(self->edict(), feet, end, dont_ignore_monsters, self->edict(), &tr);
        if (!current()) return 0;
        if (tr.fStartSolid || tr.fAllSolid || tr.flFraction < 1) continue;
        if (!TraceLanding(call, end + lift, end - lift, tr))
        {
            if (!current()) return 0;
            continue;
        }

        const TraceResult landing = tr;
        UTIL_SetSize(self->pev, lo, hi);
        if (!current()) return 0;
        TRACE_MONSTER_HULL(self->edict(), landing.vecEndPos, landing.vecEndPos, dont_ignore_monsters, self->edict(), &tr);
        if (!current()) return 0;
        const bool needsLift = tr.fStartSolid || tr.fAllSolid;
        const bool fits = !needsLift || ((!tr.pHit || tr.pHit->v.solid == SOLID_BSP) &&
                                        SlopeTurnFooting(call, landing, lo, hi));
        if (!current()) return 0;
        UTIL_SetSize(self->pev, oldLo, oldHi);
        if (!current()) return 0;
        if (!fits) continue;

        WALK_MOVE(self->edict(), UTIL_VecToYaw(direction), stride, WALKMOVE_NORMAL);
        if (!current()) return 0;
        const float travelled = DotProduct(self->pev->origin - feet, direction);
        if (travelled <= .25f) continue;
        // Check the position actually delivered by WALK_MOVE after any touches.
        // Complete the turn while there is room, before following the next goal.
        const Vector arrived = self->pev->origin;
        UTIL_SetSize(self->pev, lo, hi);
        if (!current()) return 0;
        TRACE_MONSTER_HULL(self->edict(), arrived, arrived, dont_ignore_monsters, self->edict(), &tr);
        if (!current()) return 0;
        const bool turned = (!tr.fStartSolid && !tr.fAllSolid) ||
            (needsLift && (!tr.pHit || tr.pHit->v.solid == SOLID_BSP) && SettleSlopeTurn(call, facing, oldLo, oldHi));
        if (!current()) return 0;
        if (turned) self->pev->angles.y = facing;
        else UTIL_SetSize(self->pev, oldLo, oldHi);
        return travelled;
    }
    return 0;
}

void ReptileBehavior::Move(CSOLMonsterSpawnCall& call, const CCSOLScenarioNavigation& nav, float now, float dt)
{
    auto* monster = call.Current();
    if (!monster) return;
    auto* target = target_.Get<CBasePlayer>();
    if (!Survivor(target) || target->m_iNumSpawns != targetLife_) target = nullptr;
    csol::special::PursuitExclusions scratch;
    if (blockedCount_ && now >= forgetEdges_)
    {
        blockedCount_ = nextEdge_ = 0;
        // A failed detour may have excluded every exit except the closed door.
        // Search again once the temporary obstructions expire.
        if (door_) door_->waiting = false;
    }
    const bool reassess = now >= nextTarget_;
    if (reassess)
    {
        nextTarget_ = now + .45f;
        auto* choice = SelectTarget(call, nav.World(), Exclusions(scratch), now);
        if (!call.Current() || pose_ == Death) return;
        if (choice != target_.Get<CBasePlayer>() || (choice && choice->m_iNumSpawns != targetLife_))
        {
            door_.reset();
            path_.Reset();
            nextRoute_ = now;
            speed_ = viaUntil_ = retryAt_ = retreatTime_ = 0;
            charge_ = Charge::Ready;
            recovery_.Resume();
            target_ = choice;
            targetLife_ = choice ? choice->m_iNumSpawns : 0;
        }
        target = choice;
    }
    monster->pev->velocity.x = monster->pev->velocity.y = 0;
    const auto idle = [&] { if (pose_ != Idle) Animate(*monster, Idle, now); };
    if (!target) { charge_ = Charge::Ready; retreatTime_ = 0; idle(); return; }
    // Scale translation only. Keep gait selection, turning and attack clocks
    // on their original timebase to avoid changing posture or accumulating slow.
    const float walkTime = csol::scenario::enchant::Enabled() ?
        dt * csol::scenario::enchant::fx::MonsterSpeed(*monster) : dt;
    const Vector separation = target->Center() - (monster->pev->origin + Vector(0,0,30));
    const float distance = separation.Length2D();
    const float yaw = monster->pev->angles.y;
    const float targetYaw = UTIL_VecToYaw(separation);
    const auto current = [&] { return call.Current() && pose_ != Death &&
        target_.Get<CBasePlayer>() == target && Survivor(target) && target->m_iNumSpawns == targetLife_; };
    const Vector feet = monster->pev->origin;
    const Vector goal = target->pev->origin + Vector(0,0,target->pev->mins.z);
    const auto& world = nav.World();
    const auto& right = assets.jaws[0];
    const auto& left = assets.jaws[1];
    const float rightError = std::remainder(targetYaw - yaw - right.heading, 360.f);
    const float leftError  = std::remainder(targetYaw - yaw - left.heading, 360.f);
    const Pose preferred = std::abs(rightError) <= std::abs(leftError) ? Right : Left;
    const auto& jaw = assets.jaws[preferred - Right];
    // PM can retain groundentity after takeoff. Only an actual rider needs the body
    // to step out from under them before the teeth can reach them.
    const bool carryingTarget = (target->pev->flags & FL_ONGROUND) && target->pev->groundentity == monster->edict();
    if (carryingTarget)
    {
        charge_ = Charge::Ready;
        retreatTime_ = 0;
    }
    else if ((!door_ || door_->waypoint == 2) && Pounce(call,*target,preferred,now,dt)) return;
    if (!current()) return;
    bool local = carryingTarget;
    if (!local && (!door_ || door_->waypoint == 2) && distance < jaw.center.Length2D() + jaw.radius + 52 + BiteLunge &&
        std::abs(separation.z) < 62)
    {
        for (Pose side : {preferred, preferred == Right ? Left : Right})
        {
            if (const auto travel = BiteTravel(call, *target, side, BiteLunge))
            {
                if (!current()) return;
                BeginBite(*monster,*target,side,now,false);
                return;
            }
            if (!current()) return;
        }
        TraceResult tr{};
        UTIL_TraceLine(feet + Vector(0,0,30), target->Center(), dont_ignore_monsters, dont_ignore_glass,
                       monster->edict(), &tr);
        if (!current()) return;
        local = tr.pHit == target->edict() && !tr.fStartSolid && !tr.fAllSolid;
    }
    if (reassess && (door_ || !local))
    {
        // Keep checking the same crossing during the detour, including both
        // leaves of a split door. Ordinary movement still sweeps the whole hull.
        if (DoorChanged(call, world, feet))
        {
            path_.Reset();
            viaUntil_ = retryAt_ = 0;
            nextRoute_ = now;
        }
        if (!current()) return;
    }
    const auto runtime = runtime_.lock();
    const float unslowed = runtime && runtime->players ? runtime->players->SirenReference(*target, now) : 0.f;
    const float reference = std::max(0.f, unslowed > 0 ? unslowed : target->pev->maxspeed);
    const float ceiling = std::max(0.f, reference - 30.f);
    constexpr float minWalkSpeed = 1.f;
    constexpr float minStride = .25f;
    if (ceiling < minWalkSpeed || (dt > 0 && ceiling * dt < minStride))
    {
        // Waiting for the target's speed cap cannot establish a blocked NAV crossing.
        speed_ = std::min(speed_, ceiling);
        path_.ResetStuck();
        recovery_.Resume();
        if (!local) { idle(); return; }
    }
    if (recovery_.Active() && !local && (monster->pev->flags & FL_ONGROUND))
    {
        bool relocated{};
        const float stride = std::min(StepHeight, std::max(0.f,target->pev->maxspeed - 30.f) * .72f * walkTime);
        const bool moved = RecoverPursuit(call,world,Exclusions(scratch),*target,now,stride,
                                          assets.radius,assets.top,relocated);
        if (!current()) return;
        if (moved)
        {
            path_.Reset();
            nextRoute_ = now;
            viaUntil_ = retryAt_ = 0;
            if (relocated)
            {
                // The recorded brush is still on this map. Recheck its actual
                // crossing on the usual cadence, starting from the new feet.
                if (door_) { door_->waypoint = 2; door_->waiting = false; }
                idle();
            }
            else if (dt > 0)
            {
                if (pose_ != Run) Animate(*monster,Run,now);
                const float travelled = (monster->pev->origin - feet).Length2D();
                rate_ = monster->pev->framerate = std::clamp(travelled / (dt * 185.f), .35f, 1.35f);
            }
            return;
        }
    }
    if (now < retryAt_ && (goal-routeGoal_).LengthSquared() < 48*48) { idle(); return; }
    const bool retreat = carryingTarget || (local && distance < jaw.center.Length2D() - 4);
    float heading = carryingTarget ? yaw : targetYaw - jaw.heading;
    if (door_ && door_->waypoint < 2 && (door_->around[door_->waypoint] - feet).Length2D() < 4)
        ++door_->waypoint;
    const bool bypass = !local && door_ && door_->waypoint < 2;
    Vector waypointDelta{};
    float waypointDistance{};
    if (bypass)
    {
        waypointDelta = door_->around[door_->waypoint] - feet;
        waypointDistance = waypointDelta.Length2D();
        heading = UTIL_VecToYaw(waypointDelta);
    }
    else if (!local)
    {
        const bool movedGoal = (goal-routeGoal_).LengthSquared() >= 36*36;
        if (door_ && door_->waiting && !movedGoal) { idle(); return; }
        if (now >= nextRoute_ && (!path_.HasRoute() || movedGoal))
        {
            routeGoal_ = goal;
            nextRoute_ = now + .65f;
            path_.Build(call, world, feet, goal, false, {}, false, Exclusions(scratch));
            if (!current()) return;
            if (!door_ && recovery_.Active() && FindGoalDoor(call, world, goal))
            {
                path_.Reset();
                viaUntil_ = retryAt_ = 0;
                nextRoute_ = now;
                return;
            }
            if (!current()) return;
            if (door_)
            {
                door_->waiting = !path_.ReachesGoal();
                if (door_->waiting) { path_.Reset(); idle(); return; }
            }
        }
        CSOLMonsterFollowInput input{};
        input.moveYaw = yaw;
        input.running = true;
        // The generic human-width feelers can alternate left/right as this
        // long body turns in place. Check its actual hull and portal below.
        CSOLNavBlockedEdge failedEdge{};
        const auto step = path_.Update(call, world, ReptileHull, input, &failedEdge);
        if (!current()) return;
        if (step.result != CSOLMonsterFollowResult::Moving)
        {
            if (step.result != CSOLMonsterFollowResult::Cancelled &&
                (step.result != CSOLMonsterFollowResult::Arrived || distance > 145))
                recovery_.Blocked(feet,now);
            if (failedEdge.from != failedEdge.to)
            {
                csol::special::RememberBlockedEdge(blocked_, blockedCount_, nextEdge_, failedEdge);
                forgetEdges_ = now + 6.f;
                viaUntil_ = 0;
                nextRoute_ = now;
            }
            idle();
            return;
        }
        if ((via_-feet).Length2D() < 16) viaUntil_ = 0;
        waypointDelta = (now < viaUntil_ ? via_ : step.goal) - feet;
        waypointDistance = waypointDelta.Length2D();
        if (waypointDistance < 2) { idle(); return; }
        heading = UTIL_VecToYaw(waypointDelta);
    }
    const float factor = .72f + .13f * std::clamp((distance - 250.f) / 350.f, 0.f, 1.f);
    const float desired = std::min(ceiling, reference * factor);
    speed_ = std::min(ceiling, speed_ + std::clamp(desired-speed_, -300.f*dt, 300.f*dt));
    const auto sweep = [&](const Vector& start, const Vector& dest, TraceResult& tr)
    {
        TRACE_MONSTER_HULL(monster->edict(), start, dest, dont_ignore_monsters, monster->edict(), &tr);
        return current() && !tr.fStartSolid && !tr.fAllSolid && tr.flFraction == 1;
    };
    const auto supportedStep = [&](const Vector& destination, TraceResult& landing)
    {
        const Vector lift(0,0,StepHeight);
        if (!TraceLanding(call, destination + lift, destination - lift, landing) || !current()) return false;
        const Vector rise(0,0,std::max(0.f,landing.vecEndPos.z - feet.z));
        TraceResult space{};
        return sweep(feet, feet + rise, space) && sweep(feet + rise, destination + rise, space);
    };
    const float turn = std::clamp(std::remainder(heading-yaw,360.f), -150.f*dt, 150.f*dt);
    const float facing = std::remainder(yaw+turn,360.f);
    if (std::abs(turn) > .01f)
    {
        Vector lo, hi;
        Hull(facing, lo, hi);
        const auto oldLo = monster->pev->mins, oldHi = monster->pev->maxs;
        // Always restore the original hull on a blocked turn before asking a
        // neighbor to yield. A successful push can free the turn this think.
        const auto fit = [&](TraceResult& tr) {
            UTIL_SetSize(monster->pev, lo, hi);
            if (!call.Current() || pose_ == Death) return false;
            TRACE_MONSTER_HULL(monster->edict(), feet, feet, dont_ignore_monsters, monster->edict(), &tr);
            if (!call.Current() || pose_ == Death) return false;
            bool clear = !tr.fStartSolid && !tr.fAllSolid;
            if (!clear && (!tr.pHit || tr.pHit->v.solid == SOLID_BSP))
                clear = SettleSlopeTurn(call, facing, oldLo, oldHi);
            if (!call.Current() || pose_ == Death) return false;
            if (clear)
            {
                monster->pev->angles.y = facing;
                return true;
            }
            UTIL_SetSize(monster->pev, oldLo, oldHi);
            return false;
        };
        TraceResult tr{};
        bool fits = fit(tr);
        if (!current()) return;
        const bool actorInTurn = !fits && tr.pHit && tr.pHit->v.solid != SOLID_BSP;
        if (actorInTurn)
        {
            const float radians = facing * (3.14159265f / 180);
            fits = ClearBodyBlocker(call, tr.pHit, Vector(std::cos(radians),std::sin(radians),0), now,
                                    current, [&] { return fit(tr); });
            if (!current()) return;
        }
        // A settled turn has already relinked and can have touched a trigger.
        // Recompute the next translation from its actual feet on the next think.
        if (fits && monster->pev->origin != feet) { idle(); return; }
        if (!fits)
        {
            if (now >= nextTurnStep_ && (!local || actorInTurn || retreat) && dt > 0)
            {
                nextTurnStep_ = now + .4f;
                const float stride = std::min(StepHeight, speed_ * walkTime);
                float travelled = MakeTurningRoom(call, facing, lo, hi, stride);
                if (!current()) return;
                if (retreat && travelled == 0 && stride >= 1)
                {
                    // Move the tail away from an obstruction before widening the hull to turn.
                    travelled = WalkSupported(call, ForwardAt(yaw), stride);
                    if (!current()) return;
                }
                if (travelled == 0 && stride >= 1 && !local && !bypass && !actorInTurn &&
                    (monster->pev->flags & (FL_ONGROUND | FL_PARTIALGROUND)) == FL_ONGROUND)
                {
                    // A long body can straddle a ramp and a landing. Move toward
                    // the portal in the current hull, then turn at the actual arrival.
                    TraceResult ground{};
                    if (TraceLanding(call, feet, feet - Vector(0,0,StepHeight), ground) &&
                        current() && ground.vecPlaneNormal.z < 1.f)
                    {
                        const float radians = heading * (3.14159265f / 180);
                        const Vector along(std::cos(radians), std::sin(radians), 0);
                        const float length = std::min(stride, waypointDistance);
                        if (supportedStep(feet + along * length, ground))
                        {
                            WALK_MOVE(monster->edict(), heading, length, WALKMOVE_NORMAL);
                            if (!current()) return;
                            travelled = (monster->pev->origin - feet).Length2D();
                        }
                    }
                    if (!current()) return;
                }
                if (travelled > 0)
                {
                    if (pose_ != Run) Animate(*monster, Run, now);
                    rate_ = monster->pev->framerate = std::clamp(travelled / (dt * 185.f), .35f, 1.35f);
                    return;
                }
            }
            if (!local) recovery_.Blocked(feet,now);
            idle();
            return;
        }
    }
    if (!current()) return;
    if (speed_ < minWalkSpeed || dt <= 0 || std::abs(std::remainder(heading-facing,360.f)) > (local || bypass ? 12 : 45))
    { idle(); return; }
    const float a = facing * (3.14159265f / 180);
    const Vector direction(std::cos(a), std::sin(a), 0);
    float stride = speed_ * walkTime;
    if (local && !carryingTarget) stride = std::min(stride, std::abs(distance - jaw.center.Length2D()));
    if (bypass) stride = std::min(stride, waypointDistance);
    if (stride < minStride) { idle(); return; }
    if (retreat) stride = -stride;
    const Vector end = feet + stride * direction;
    TraceResult tr{};
    bool clear = sweep(feet, end, tr);
    if (!current()) return;
    if (!clear && tr.pHit && tr.pHit->v.solid != SOLID_BSP)
    {
        clear = ClearBodyBlocker(call, tr.pHit, retreat ? -direction : direction, now,
                                 current, [&] { return sweep(feet, end, tr); });
        if (!current()) return;
        if (!clear && tr.pHit && tr.pHit->v.solid != SOLID_BSP)
        {
            // A living actor may be boxed against other solids or a drop.
            // Try moving this body around the cluster on supported ground.
            Vector side(-direction.y, direction.x, 0);
            if (DotProduct(feet - tr.pHit->v.origin, side) < 0) side = -side;
            for (const Vector& flank : {side, -side})
            {
                const float moved = WalkSupported(call, flank, std::min(StepHeight, std::abs(stride)));
                if (!current()) return;
                if (moved > .25f)
                {
                    if (pose_ != Run) Animate(*monster, Run, now);
                    rate_ = monster->pev->framerate = std::clamp(moved/(dt*185.f), .35f, 1.35f);
                    return;
                }
            }
        }
        if (!current()) return;
    }
    const bool openApproach = clear;
    EHANDLE touchBarrier;
    if (!clear && stride > 0 && tr.flFraction < 1 && !tr.fStartSolid && !tr.fAllSolid &&
        !(monster->pev->flags & FL_PARTIALGROUND) && IsMonsterTouchBarrier(tr.pHit))
    {
        // Commit only the supported part of this body sweep. The navigation
        // look-ahead can see an obstacle before the monster actually reaches it.
        const EHANDLE hit(tr.pHit);
        TraceResult landing{};
        if (supportedStep(tr.vecEndPos, landing) && landing.pHit != tr.pHit && hit.Get() == tr.pHit)
        {
            touchBarrier = hit;
            stride *= tr.flFraction;
            clear = true;
        }
        if (!current()) return;
    }
    EHANDLE touchedDoor;
    if (!clear && !door_ && IsDoorBrush(tr.pHit)) touchedDoor.Set(tr.pHit);
    const bool brush = !tr.pHit || tr.pHit->v.solid == SOLID_BSP;
    bool onSlope = false;
    if (!clear && brush)
    {
        clear = supportedStep(end, tr);
        if (!current()) return;
        onSlope = clear && tr.vecPlaneNormal.z < 1.f;
    }
    if ((clear || retreat) && (monster->pev->flags & FL_ONGROUND))
    {
        const bool walked = clear && WALK_MOVE(monster->edict(), facing, stride, WALKMOVE_NORMAL) != 0;
        if (!current()) return;
        if (auto* wall = touchBarrier.Get(); walked && wall && IsMonsterTouchBarrier(wall) &&
            (monster->pev->flags & (FL_ONGROUND | FL_PARTIALGROUND)) == FL_ONGROUND)
        {
            const Vector arrived = monster->pev->origin;
            // GoldSrc leaves a 1/32-unit gap at a contact plane. Only this
            // same brush at the actual landing can run the map's Touch chain.
            TraceResult contact{};
            TRACE_MONSTER_HULL(monster->edict(), arrived, arrived - tr.vecPlaneNormal * PlaneContactTolerance,
                               dont_ignore_monsters, monster->edict(), &contact);
            if (!current()) return;
            if (contact.pHit == wall && touchBarrier.Get() == wall && contact.flFraction < 1 &&
                !contact.fStartSolid && !contact.fAllSolid && IsMonsterTouchBarrier(wall))
            {
                DispatchTouch(wall, monster->edict());
                if (!current()) return;
                recovery_.Resume();
                return;
            }
        }
        float travelled = DotProduct(monster->pev->origin - feet, direction) * (retreat ? -1.f : 1.f);
        if (retreat && travelled <= .25f)
        {
            // A wall can stop the retreat just short of tooth range. Follow its side
            // with the current hull. A rider can also drop off the tail on a forward step.
            const Vector side(-direction.y, direction.x, 0);
            const float length = std::abs(stride);
            const std::array exits{side, -side, direction};
            for (const Vector& escape : std::span(exits).first(carryingTarget ? 3 : 2))
            {
                if (sweep(feet, feet + escape * length, tr))
                    WALK_MOVE(monster->edict(), UTIL_VecToYaw(escape), length, WALKMOVE_NORMAL);
                if (!current()) return;
                travelled = (monster->pev->origin - feet).Length2D();
                if (travelled > .25f) break;
            }
        }
        // A clear sweep can still end with one foot over the edge of a level walkway.
        // Try the supported width of the crossing before excluding its NAV connection.
        if ((onSlope || (openApproach && !walked)) && !local && !bypass &&
            !(monster->pev->flags & FL_PARTIALGROUND) && monster->pev->origin == feet)
        {
            const Vector side(-direction.y, direction.x, 0);
            // A shallow approach can leave both forward diagonals over the lip.
            constexpr float diagonal = .70710678f;
            constexpr float alternatives[][3] = {
                {diagonal, -diagonal, -45.f}, {diagonal, diagonal, 45.f},
                {0.f, -1.f, -90.f}, {0.f, 1.f, 90.f}
            };
            for (const auto& [ahead, across, angle] : alternatives)
            {
                if (!onSlope && ahead == 0.f) break;
                const Vector stepDirection = direction * ahead + side * across;
                if (!supportedStep(feet + stepDirection * stride, tr))
                {
                    if (!current()) return;
                    continue;
                }
                WALK_MOVE(monster->edict(), facing + angle, stride, WALKMOVE_NORMAL);
                if (!current()) return;
                if (monster->pev->origin != feet)
                {
                    travelled = (monster->pev->origin - feet).Length2D();
                    break;
                }
            }
        }
        if (travelled > .25f)
        {
            recovery_.Walked(monster->pev->origin);
            if (pose_ != Run) Animate(*monster, Run, now);
            rate_ = monster->pev->framerate = std::clamp(travelled/(dt*185.f), .35f, 1.35f);
            return;
        }
    }
    idle();
    if (!(monster->pev->flags & FL_ONGROUND)) return;
    routeGoal_ = goal;
    retryAt_ = now + .4f;
    if (!retreat && brush)
    {
        const auto obstacle = Encounter(call, direction, 72.f, now);
        if (!current()) return;
        if (obstacle == Obstacle::Wall)
        {
            recovery_.Resume();
            biterTarget_ = nullptr;
            Animate(*monster, preferred, now);
            return;
        }
        if (obstacle == Obstacle::Crowd) return;
    }
    if (auto* hit = touchedDoor.Get(); !door_ && IsDoorBrush(hit))
    {
        // The body can clip a door edge while the route's centre ray misses.
        Doorway passage{};
        Vector portal;
        path_.NextGroundPortal(world, world.AreaAt(feet + Vector(0,0,2)), passage.edge, portal);
        const Vector lo = hit->v.absmin, hi = hit->v.absmax;
        const int axis = hi.x-lo.x < hi.y-lo.y ? 0 : 1;
        const int side = 1-axis;
        Vector center = (lo+hi)*.5f;
        center[side] = std::clamp(feet[side],lo[side]+1,hi[side]-1);
        center.z = std::clamp(feet.z+ReptileHull.centroidZ,lo.z+1,hi.z-1);
        passage.start = passage.end = center;
        passage.start[axis] = lo[axis]-4;
        passage.end[axis] = hi[axis]+4;
        FindDoorBypass(call, world, hit->v, feet, passage);
        if (!current()) return;
        door_ = passage;
        viaUntil_ = 0;
        path_.Reset();
        nextRoute_ = retryAt_;
        return;
    }
    if (bypass)
    {
        // A moving obstacle can close a corridor after the initial sweep.
        door_->waypoint = 2;
        path_.Reset();
        return;
    }
    if (local) return;
    recovery_.Blocked(feet,now);
    // When the look-ahead cuts a corner, try its actual NAV portal first.
    // A physically closed crossing gets a bounded, per-creature exclusion.
    auto* here = world.AreaAt(feet + Vector(0,0,2));
    if (!current()) return;
    CSOLNavBlockedEdge edge;
    Vector portal;
    if (path_.NextGroundPortal(world, here, edge, portal))
    {
        Vector offset = portal - feet;
        offset.z = 0;
        const float len = offset.Length2D();
        if (now >= viaUntil_ && len > 16 &&
            sweep(feet, feet + offset * (std::min(len, 40.f) / len), tr))
        {
            via_ = portal;
            viaUntil_ = now + 1.5f;
            return;
        }
        if (!current()) return;
        csol::special::RememberBlockedEdge(blocked_, blockedCount_, nextEdge_, edge);
        forgetEdges_ = now + (brush ? 6.f : 1.5f);
    }
    viaUntil_ = 0;
    nextRoute_ = retryAt_;
    path_.Reset();
}

void ReptileBehavior::SyncBoost(CCSOLScenarioMonster& monster, float now)
{
    const bool enabled = csol::raid::SpecialBoost();
    if (enabled == boosted_) return;
    boosted_ = enabled;
    pendingShell_ = {};
    if (enabled)
    {
        shell_.ResumeAt(monster.pev->health, monster.pev->max_health);
        return;
    }
    shell_ = {};
    monster.pev->renderfx = kRenderFxNone;
    monster.pev->renderamt = 0;
    if (!prone_) return;
    // A disabled knockdown cannot leave the live monster in its death clip.
    prone_ = false;
    regen_.Pause(now);
    Animate(monster, Idle, now);
    recovery_.Placed(monster.pev->origin);
    nextRoute_ = nextTarget_ = sample_ = now;
}

void ReptileBehavior::Counter(CCSOLScenarioMonster& monster,CBasePlayer*,float& amount,float now,
                              csol::raid::Type type,bool direct,bool,bool heavy)
{
    using namespace csol::raid;
    const auto change = shell_.Apply(amount,monster.pev->health,monster.pev->max_health,now,type,direct,heavy);
    if (change==Shell::Change::None) return;
    pendingShell_ = change;
    if (change==Shell::Change::Break)
    {
        charge_ = Charge::Ready;
        wallSwing_ = false;
        speed_ = 0;
        biterTarget_ = static_cast<CBaseEntity*>(nullptr);
        nextCharge_ = shell_.vulnerableUntil+1;
        monster.pev->velocity = g_vecZero;
        Animate(monster,Idle,now);
        // The project's fall clip has contact at frame 8 and settles at 18.
        // Do not dispatch death sounds, rewards or free the live collision hull.
        monster.pev->sequence = assets.clips[Death].sequence;
        monster.pev->animtime = now;
        monster.pev->framerate = 1;
        prone_ = true;
        regen_.Pause(now);
    }
}

bool ReptileBehavior::ShellTick(CSOLMonsterSpawnCall& call,CCSOLScenarioMonster& monster,float now)
{
    using namespace csol::raid;
    if (pose_==Death) return true;
    if (prone_)
    {
        sample_ = now;
        regen_.Pause(std::min(now,shell_.vulnerableUntil));
        if (shell_.Down(now))
        {
            const float elapsed = std::clamp(now+5-shell_.vulnerableUntil,0.f,5.f);
            const auto& clip=assets.clips[Death];
            const float f=std::min({elapsed*clip.fps,18.f,(5-elapsed)*clip.fps});
            monster.pev->frame=std::clamp(256*f/clip.endFrame,0.f,255.f);
            monster.pev->animtime=now;
            monster.pev->framerate=f>=18 ? 0.f : elapsed>2.5f ? -1.f : 1.f;
        }
        else
        {
            prone_=false;
            Animate(monster,Idle,now);
            recovery_.Placed(monster.pev->origin);
            nextRoute_=nextTarget_=now;
            if (pendingShell_==Shell::Change::None)
                pendingShell_=shell_.Recover(monster.pev->health,monster.pev->max_health,now);
            monster.pev->renderfx=kRenderFxNone;
            monster.pev->renderamt=0;
        }
    }
    if (pendingShell_!=Shell::Change::None)
    {
        constexpr std::array colors{0xe6b451,0xff542d,0x36d8ff,0xac72ff,0x7def3b,0xf47821,0xcfcfcf};
        constexpr std::array names{"实弹","热能","冰霜","电击","腐蚀","爆炸","近战"};
        const bool broken=pendingShell_==Shell::Change::Break;
        pendingShell_=Shell::Change::None;
        const int tint=broken ? 0xfff8e0 : colors[std::size_t(shell_.adapted)];
        monster.pev->renderfx=kRenderFxGlowShell;
        monster.pev->rendercolor=Vector((tint>>16)&255,(tint>>8)&255,tint&255);
        monster.pev->renderamt=12;
        char message[192];
        if (broken)
            std::snprintf(message,sizeof message,"[682] 破壳！倒地 5 秒，伤害翻倍。");
        else
            std::snprintf(message,sizeof message,"[682] 适应%s，减伤75%%。3秒内交替两种元素，或用重刀、手雷破壳。",
                          names[std::size_t(shell_.adapted)]);
        Announce(message);
        if (!call.Current() || pose_==Death) return false;
        Ring(monster.pev->origin+Vector(0,0,6),tint,105);
        if (!call.Current() || pose_==Death) return false;
    }
    return !prone_;
}

void ReptileBehavior::Think(CCSOLScenarioMonster& monster)
{
    const auto runtime = runtime_.lock();
    if (!runtime || runtime->Closing() || !runtime->gameplay || !runtime->session) return;
    const auto session = runtime->session;
    const auto gameplay = runtime->gameplay;
    CSOLMonsterSpawnCall call(session->Map(), session->Monsters(), gameplay->Deaths().Requests(), monster, this);
    if (!call.Current()) return;
    const float now = gpGlobals->time;
    const float dt = std::clamp(now-sample_, 0.f, .2f);
    monster.pev->nextthink = now + ThinkInterval;
    if (!Playable(runtime))
    {
        monster.pev->velocity.x = monster.pev->velocity.y = 0;
        monster.Pool()->Free(monster);
        return;
    }
    if (pose_ == Death && now >= removeAt_) { monster.Pool()->Free(monster); return; }
    if (pose_ != Death) SyncBoost(monster, now);
    if ((boosted_ && !ShellTick(call,monster,now)) || !Advance(call, now)) return;
    if (pose_ != Death && Heal(monster,now))
    {
        EMIT_SOUND_DYN(monster.edict(), CHAN_ITEM, BreathSound, .5f, ATTN_NORM, 0, 80);
        if (!call.Current() || pose_ == Death) return;
    }
    sample_ = now;
    if (pose_ == Death) return;
    if (pose_ == Left || pose_ == Right)
    {
        const auto& clip = assets.clips[pose_];
        if (frame_ < clip.biteFrame && !wallSwing_)
            monster.pev->nextthink = now + std::min(1.f,clip.biteFrame-frame_)/(clip.fps*rate_);
        return;
    }
    const auto nav = session->ScenarioNavigation();
    if (nav && nav->World().Ready()) Move(call, *nav, now, dt);
}

void ReptileBehavior::Injured(CCSOLScenarioMonster& monster, CBasePlayer*, float now, float dealt)
{
    regen_.RecordDamage(now, dealt, monster.pev->max_health);
}

void ReptileBehavior::Die(CCSOLScenarioMonster& monster, const std::shared_ptr<CCSOLScenarioRuntime>& runtime,
    const CSOLMonsterDeathArguments& arguments)
{
    if (pose_ == Death || !monster.Pool() || !monster.Pool()->Borrowed(monster)) return;
    const auto session = runtime->session;
    const auto gameplay = runtime->gameplay;
    CSOLMonsterDeathCall call(session->Map(), gameplay->Deaths().Requests(), monster, arguments);
    if (!call.Current()) return;
    const float now = gpGlobals->time;
    // Consume this life before a sound, pickup or hook can reenter Killed.
    Animate(monster, Death, now);
    sample_ = now;
    monster.pev->renderfx=kRenderFxNone;
    monster.pev->renderamt=0;
    monster.pev->health = 0;
    monster.pev->takedamage = DAMAGE_NO;
    monster.pev->deadflag = DEAD_DEAD;
    monster.pev->solid = SOLID_NOT;
    monster.pev->velocity = g_vecZero;
    monster.pev->movetype = MOVETYPE_NONE;
    const auto& clip = assets.clips[Death];
    removeAt_ = now + clip.endFrame / clip.fps + 6;
    monster.pev->nextthink = now + ThinkInterval;
    csol::special::AwardKill(*runtime, call);
}
}
