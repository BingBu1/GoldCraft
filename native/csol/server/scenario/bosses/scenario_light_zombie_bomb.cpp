// SPDX-License-Identifier: GPL-3.0-or-later
// lightzb_bomb / lightzb_nukebomb of CSO CLightZombieBoss 31500 (MP 39f962f3...).
// Evidence: docs/2026-11-08_分析-僵尸少女31500原版取证-report.md 3.3/3.7 and
// docs/2026-11-09_实现-僵尸少女炸弹实体-report.md (function addresses below).
#include "precompiled.h"
#include "scenario_light_zombie_bomb.h"
#include "scenario_boss_hit_effect.h"
#include "../monsters/scenario_monster_factory.h"
#include "../monsters/scenario_monster_rewards.h"
#include "../core/scenario_runtime.h"
#include "../core/scenario_session.h"
#include "../core/scenario_player_runtime.h"
#include "../core/scenario_player_impulse.h"
#include "../core/scenario_messages.h"
#include "../core/game_rules_gate.h"
#include "../../../cso_tent.hpp"
#include "../../../scenario/bosses/behavior_tree.hpp"
#include "../../../scenario/bosses/light_zombie.hpp"
#include "../../../scenario/bosses/zombi_boss.hpp"
#include <cmath>
#include <optional>
#include <string>

#pragma clang fp contract(off)
LINK_ENTITY_TO_CLASS(lightzb_bomb, CCSOLLightZombieBomb, CCSEntity)
LINK_ENTITY_TO_CLASS(lightzb_nukebomb, CCSOLLightZombieNuke, CCSEntity)

namespace
{
namespace bt = csol::scenario::behavior_tree;
namespace lz = csol::scenario::light_zombie;
// The ReHLDS engine's SOLID_CSOL_CONTACT (engine world.h); the game SDK has
// no name for CSO's solid 5.
constexpr int SolidCsolContact = 5;
constexpr float BombThinkInterval = 0.0333000011742115f; // 10984D0F / 10988900 argument
constexpr float NukeTraceDepth = 9999.900390625f;         // 10986C3B
lz::Vec3 Array(const Vector& v) { return {v.x, v.y, v.z}; }
bool Finite(const Vector& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
std::optional<std::int32_t> SessionBombHealth(const CCSOLScenarioSession& session)
{
    const auto* tables = session.Map().Tables();
    if (!tables) return std::nullopt;
    return lz::BombSpawnHealthForMap(session.Difficulty().SelectedRow(), tables->mapName);
}
// 1152C520: null, edict-less and the dormant flag bit are invalid.
bool ValidEntity(CBaseEntity* entity)
{
    return entity && entity->pev && entity->edict() && !entity->edict()->free &&
        !(static_cast<std::uint32_t>(entity->pev->flags) & 0x80000000u);
}
}

struct CSOLLightZombieBombContext;

struct CSOLLightZombieBombState
{
    std::weak_ptr<CCSOLScenarioRuntime> runtime;
    std::shared_ptr<CCSOLScenarioSession> session;
    std::shared_ptr<CCSOLScenarioPlayerRuntime> players;
    std::shared_ptr<const CSOLScenarioEntityAccess> access;
    EHANDLE entity;
    const CBaseAnimating* identity{};
    std::uint64_t round{};
    // CBomb +DC / CNukeBomb +E0 entity handle (1091F8C0/1091F920). A pooled
    // monster keeps its edict across leases, so the lease stands in for the
    // original serial check.
    EHANDLE owner;
    std::uint64_t ownerLease{};
    bool ownerMonster{};
    std::optional<csol::scenario::BossSkillRow> row; // CBomb +D8, the boss row at throw
    CSOLLightZombieBombResources resources;
    bt::Blackboard board;                             // CBomb +D4 "Basic"
    std::unique_ptr<bt::Node<CSOLLightZombieBombContext>> tree; // +D0 "LightZombieBomb"
    float nextAttack{}, treeAt{}, deadline{};         // +E8, +EC, +F0
    std::int16_t animation{};                         // +E4
    float radius{}, kickSide{}, kickUp{};             // CNukeBomb +D4/+D8/+DC
    bool nuke{}, spawned{}, retired{}, busy{};

    bool Authority() const
    {
        const auto current = runtime.lock();
        return current && !current->Closing() && session && current->session == session &&
            current->players == players && players && players->Active() &&
            access && access->Allowed() && session->Map().EntityAccess() == access &&
            session->State() == CSOLScenarioSessionState::Active &&
            session->Map().RoundGeneration() == round;
    }
    CBaseAnimating* Attached() const
    {
        if (retired || !access || !access->Allowed()) return nullptr;
        auto* current = dynamic_cast<CBaseAnimating*>(entity.Get<CBaseEntity>());
        if (!current || current != identity || (current->pev->flags & FL_KILLME)) return nullptr;
        if (auto* bomb = dynamic_cast<CCSOLLightZombieBomb*>(current)) return bomb->m_state.get() == this ? current : nullptr;
        if (auto* drop = dynamic_cast<CCSOLLightZombieNuke*>(current)) return drop->m_state.get() == this ? current : nullptr;
        return nullptr;
    }
    CBaseAnimating* Current(const CSOLScenarioSdkScope& sdk) const
    { return sdk.Current() && Authority() ? Attached() : nullptr; }
    CBaseEntity* Owner() const
    {
        auto* current = owner.Get<CBaseEntity>();
        if (!current || !ownerMonster) return current;
        auto* monster = dynamic_cast<CCSOLScenarioMonster*>(current);
        return monster && monster->Pool() == &session->Monsters() && session->Monsters().Borrowed(*monster) &&
            session->Monsters().Lease(*monster) == ownerLease ? current : nullptr;
    }
    // 10985E20 / 10984E60 attacker: the handle's entity, else the bomb itself.
    CBaseEntity* Attacker(CBaseEntity* self) const
    {
        auto* current = Owner();
        return current ? current : self;
    }
    void SetOwner(CBaseEntity* value)
    {
        owner = static_cast<CBaseEntity*>(value);
        ownerLease = 0;
        ownerMonster = false;
        if (auto* monster = dynamic_cast<CCSOLScenarioMonster*>(value);
            monster && monster->Pool() == &session->Monsters() && session->Monsters().Borrowed(*monster))
        {
            ownerMonster = true;
            ownerLease = session->Monsters().Lease(*monster);
        }
    }
    // 11408E50 allocation; Spawn runs later through DispatchSpawn.
    template <class Entity>
    static Entity* Allocate(const char* classname, std::shared_ptr<CSOLLightZombieBombState>& state,
        const std::shared_ptr<CCSOLScenarioRuntime>& runtime, const CSOLScenarioSdkScope& sdk,
        const CSOLLightZombieBombResources& resources, bool nuke, csol::scenario::ConfigError& error)
    {
        const auto session = runtime->session;
        const auto access = session->Map().EntityAccess();
        const auto valid = [&]
        {
            return sdk.Current() && access && access->Allowed() && !runtime->Closing() &&
                runtime->session == session && runtime->players && runtime->players->Active();
        };
        if (!valid()) return nullptr;
        const auto name = ALLOC_STRING(classname);
        if (!valid()) return nullptr;
        auto* edict = CREATE_NAMED_ENTITY(name);
        if (!sdk.Current() || !access->Allowed()) return nullptr;
        const EHANDLE allocated(edict);
        const auto discard = [&]
        {
            if (!sdk.Current() || !access->Allowed()) return;
            auto* pending = dynamic_cast<Entity*>(allocated.Get<CBaseEntity>());
            if (pending && !pending->m_state && !(pending->pev->flags & FL_KILLME)) UTIL_Remove(pending);
        };
        if (!valid()) { discard(); return nullptr; }
        if (FNullEnt(edict)) return nullptr; // 11408E50 returns null: the caller's original fallback
        auto* entity = dynamic_cast<Entity*>(allocated.Get<CBaseEntity>());
        if (!entity || entity->m_state || (entity->pev->flags & FL_KILLME))
        { discard(); error.message = "LightZombie bomb allocation has invalid private data"; return nullptr; }
        state = std::make_shared<CSOLLightZombieBombState>();
        state->runtime = runtime; state->session = session; state->players = runtime->players;
        state->access = access; state->entity = entity; state->identity = entity;
        state->round = session->Map().RoundGeneration(); state->resources = resources; state->nuke = nuke;
        entity->m_state = state;
        return entity;
    }
    void Remove(const CSOLScenarioSdkScope& sdk)
    {
        auto* current = sdk.Current() ? Attached() : nullptr;
        retired = true;
        if (!current) return;
        current->SetThink(nullptr);
        current->SetTouch(nullptr);
        current->pev->nextthink = 0;
        UTIL_Remove(current);
    }
};

namespace
{
struct Operation
{
    std::shared_ptr<CSOLLightZombieBombState> state;
    bool previous{};
    explicit Operation(std::shared_ptr<CSOLLightZombieBombState> value) : state(std::move(value))
    { previous = state->busy; state->busy = true; }
    ~Operation() { state->busy = previous; }
};

void Reject(const std::shared_ptr<CSOLLightZombieBombState>& state, const CSOLScenarioSdkScope& sdk,
    const csol::scenario::ConfigError& error)
{
    if (!error.message.empty() && sdk.Current() && state->Authority()) CSOL_RejectGameRules(error.message.c_str());
}

struct Live
{
    const std::shared_ptr<CSOLLightZombieBombState>* state;
    const CSOLScenarioSdkScope* sdk;
    static bool Check(const void* context)
    {
        const auto& live = *static_cast<const Live*>(context);
        return (*live.state)->Current(*live.sdk) != nullptr;
    }
};

bool ResetSequence(const std::shared_ptr<CSOLLightZombieBombState>& state, const CSOLScenarioSdkScope& sdk)
{
    auto* current = state->Current(sdk);
    if (!current) return false;
    struct Resolve { const std::shared_ptr<CSOLLightZombieBombState>& state; const CSOLScenarioSdkScope& sdk; } resolve{state, sdk};
    return CSOL_ResetScenarioSequenceInfo(*current, [](const void* context) -> CBaseAnimating*
    { const auto& value = *static_cast<const Resolve*>(context); return value.state->Current(value.sdk); }, &resolve);
}

struct Blast
{
    Vector emit, source;        // TempEmit point; trace / falloff source
    const char* sound{};
    float damage{}, radius{}, kickSide{}, kickUp{};
};

// 10988C70 / 10984E60 shared body: TempEmit, sound, then each visible living
// player takes the linear falloff (1152D8A0) as DMG_EXPLOSION (0x1000000) and
// the 113E77C0 kick away from the source.
bool Explode(const std::shared_ptr<CCSOLScenarioRuntime>& runtime, const EHANDLE& inflictor,
    const EHANDLE& attacker, const Blast& blast, bool (*current)(const void*), const void* context,
    csol::scenario::ConfigError& error)
{
    const auto session = runtime ? runtime->session : nullptr;
    const auto live = [&] { return session && current(context) && inflictor.Get<CBaseEntity>() && attacker.Get<CBaseEntity>(); };
    if (!live()) return false;
    if (!gpGlobals || !g_engfuncs.pfnRandomLong || !g_engfuncs.pfnRandomFloat || !g_engfuncs.pfnTraceLine ||
        !g_engfuncs.pfnEmitSound || !Finite(blast.emit) || !Finite(blast.source))
    { error.message = "LightZombie explosion services are unavailable"; return false; }
    CCSOLScenarioMessages::TempEmit effect;
    effect.sprite = lz::BombSprite;
    effect.count = 1;
    effect.interval = 0.0f;
    effect.life = 1.0f;
    effect.flags = 112;
    effect.byte8 = RANDOM_LONG(1, 5);
    effect.byte9 = 10;
    effect.byte10 = 5;
    effect.alpha = effect.red = effect.green = effect.blue = 255.0f;
    effect.offset = {blast.emit.x, blast.emit.y, blast.emit.z};
    effect.spread = 0.0f;
    effect.size = blast.radius * 3.0f;
    effect.attached = false;
    if (!live()) return false;
    if (!session->Messages().SendTempEmit(effect)) { error.message = "LightZombie explosion effect failed"; return false; }
    if (!live()) return false;
    EMIT_SOUND_DYN(inflictor.Get<CBaseEntity>()->edict(), CHAN_ITEM, blast.sound, 1.0f, 0.8f, 0, 100);
    for (int slot = 1; slot <= gpGlobals->maxClients; ++slot)
    {
        if (!live()) return false;
        CBasePlayer* player = UTIL_PlayerByIndex(slot);
        if (!ValidEntity(player)) continue;
        const EHANDLE handle(player);
        const bool alive = player->IsAlive() != FALSE;
        if (!live()) return false;
        player = static_cast<CBasePlayer*>(handle.Get<CBaseEntity>());
        if (!player || !alive || player->pev->takedamage == 0.0f) continue;
        // vt292 BodyTarget(source, 8192): the player form is 1074B5F0.
        const Vector body = player->BodyTarget(blast.source);
        if (!live()) return false;
        TraceResult trace{};
        UTIL_TraceLine(blast.source, body, ignore_monsters, inflictor.Get<CBaseEntity>()->edict(), &trace);
        if (!live()) return false;
        player = static_cast<CBasePlayer*>(handle.Get<CBaseEntity>());
        if (!player) continue;
        if (!(trace.flFraction == 1.0f || trace.pHit == player->edict())) continue;
        const auto hit = lz::RadiusDamage(Array(blast.source), Array(body), blast.damage, blast.radius);
        if (hit.damage == 0.0f) continue;
        // The CSO damage-info argument of vt17 has no ReGameDLL counterpart.
        player->TakeDamage(inflictor.Get<CBaseEntity>()->pev, attacker.Get<CBaseEntity>()->pev, hit.damage, DMG_EXPLOSION);
        if (!live()) return false;
        if (!handle.Get<CBaseEntity>()) continue;
        const auto direction = csol::scenario::zombi_boss::FastNormalize(Array(body - blast.source));
        const auto kick = csol::scenario::zombi_boss::ContactKick(direction[0], direction[1], blast.kickSide, blast.kickUp);
        bool applied{};
        if (!CSOL_ApplyScenarioPlayerImpulse(session, handle, Vector(kick[0], kick[1], kick[2]), applied, error))
        {
            if (error.message.empty()) error.message = "LightZombie explosion knockback failed";
            return false;
        }
    }
    return live();
}

// 10985450: a stationary monster-hull trace; any blocking BSP model, or a
// non-contact entity while the bomb itself is not solid 5, detonates it.
void StuckCheck(const std::shared_ptr<CSOLLightZombieBombState>& state, const CSOLScenarioSdkScope& sdk)
{
    auto* bomb = state->Current(sdk);
    if (!bomb || !g_engfuncs.pfnTraceMonsterHull) return;
    TraceResult trace{};
    TRACE_MONSTER_HULL(bomb->edict(), bomb->pev->origin, bomb->pev->origin, dont_ignore_monsters, bomb->edict(), &trace);
    bomb = state->Current(sdk);
    if (!bomb || !(trace.flFraction < 1.0f || trace.fStartSolid)) return;
    edict_t* hitEdict = trace.pHit ? trace.pHit : INDEXENT(0);
    auto* hit = hitEdict && !hitEdict->free ? CBaseEntity::Instance(hitEdict) : nullptr;
    if (!hit) return;
    const bool bsp = hit->IsBSPModel() != FALSE;
    bomb = state->Current(sdk);
    if (!bomb) return;
    if (bsp || (hit->pev->solid != SolidCsolContact && bomb->pev->solid != SolidCsolContact))
        bomb->Killed(nullptr, GIB_NORMAL);
}
}

// ---------------------------------------------------------------------------
// LightZombieBomb tree: Selector{ Sequence{Bomb_FindTarget, Bomb_Attack}, Bomb_Idle }.
struct CSOLLightZombieBombContext
{
    std::shared_ptr<CSOLLightZombieBombState> state;
    const CSOLScenarioSdkScope* sdk{};
    csol::scenario::ConfigError* error{};
    CBaseAnimating* Bomb() const { return state->Current(*sdk); }
};

namespace
{
using BombNode = bt::Node<CSOLLightZombieBombContext>;

// 109874E0
class BombFindTarget final : public BombNode
{
public:
    bool Tick(CSOLLightZombieBombContext& c) override
    {
        if (!c.Bomb()) return false;
        if (c.state->board.GetInt("TargetEntIndex", 0) != 0) return true;
        float best = 9999999.0f;
        CBasePlayer* chosen{};
        for (int slot = 1; slot <= gpGlobals->maxClients; ++slot)
        {
            CBasePlayer* player = UTIL_PlayerByIndex(slot);
            if (!ValidEntity(player)) continue;
            const EHANDLE handle(player);
            const bool alive = player->IsAlive() != FALSE;
            auto* bomb = c.Bomb();
            if (!bomb) return false;
            player = static_cast<CBasePlayer*>(handle.Get<CBaseEntity>());
            if (!player || !alive) continue;
            const float dy = player->pev->origin.y - bomb->pev->origin.y;
            const float dx = player->pev->origin.x - bomb->pev->origin.x;
            const float square = dy * dy + dx * dx;
            if (best > square) { best = square; chosen = player; }
        }
        if (!chosen) return false;
        c.state->board.SetInt("TargetEntIndex", ENTINDEX(chosen->edict()));
        return c.Bomb() != nullptr;
    }
};

// 10987440 -> 10984A60
class BombAttack final : public BombNode
{
public:
    bool Tick(CSOLLightZombieBombContext& c) override
    {
        auto* bomb = c.Bomb();
        if (!bomb) return false;
        const int index = c.state->board.GetInt("TargetEntIndex", 0);
        if (!index) return false;
        CBasePlayer* target = UTIL_PlayerByIndex(index);
        const EHANDLE handle(target);
        const bool alive = ValidEntity(target) && target->IsAlive() != FALSE;
        if (!c.Bomb()) return false;
        if (!alive || !handle.Get<CBaseEntity>()) { c.state->board.SetInt("TargetEntIndex", 0); return false; }
        return Hit(c, handle);
    }
private:
    static bool Hit(CSOLLightZombieBombContext& c, const EHANDLE& handle)
    {
        auto* bomb = c.Bomb();
        auto* target = static_cast<CBasePlayer*>(handle.Get<CBaseEntity>());
        const auto& state = *c.state;
        if (!bomb || !target || state.nextAttack > gpGlobals->time || !state.row) return false;
        if (!ValidEntity(target)) return false;
        const bool alive = target->IsAlive() != FALSE;
        bomb = c.Bomb();
        target = static_cast<CBasePlayer*>(handle.Get<CBaseEntity>());
        // +6C: the bomb's is never written (0), the player's is its team.
        if (!bomb || !target || !alive || static_cast<int>(target->m_iTeam) == bomb->pev->team) return false;
        const auto row = *state.row;
        if (!lz::BombCanHit(row, gpGlobals->time, state.nextAttack, Array(bomb->pev->origin), bomb->pev->mins.z,
            bomb->pev->angles.y, Array(target->pev->origin))) return false;
        auto* attacker = c.state->Attacker(bomb);
        // 1072D580(target, bomb pev, attacker pev, row+10, DMG_BULLET).
        target->TakeDamage(bomb->pev, attacker->pev, row.damage, DMG_BULLET);
        if (!c.Bomb()) return false;
        const auto& messages = c.state->session->Messages();
        target = static_cast<CBasePlayer*>(handle.Get<CBaseEntity>());
        if (target && !messages.SendOberonImpact(target->edict(), false)) // MPToCL {BYTE 3}
        { c.error->message = "LightZombie bomb view-kick message failed"; return false; }
        if (!c.Bomb()) return false;
        target = static_cast<CBasePlayer*>(handle.Get<CBaseEntity>());
        if (target && !messages.SendMonsterSkillShake(target->edict())) // ScreenShake A000/2000/6400
        { c.error->message = "LightZombie bomb screen-shake message failed"; return false; }
        if (!c.Bomb()) return false;
        target = static_cast<CBasePlayer*>(handle.Get<CBaseEntity>());
        if (target && !CSOL_BossHitEffect(messages, *target, *c.error)) return false; // 113E7AE0
        bomb = c.Bomb();
        if (!bomb) return false;
        bomb->pev->frame = 0.0f;
        bomb->pev->framerate = 1.0f;
        if (c.state->animation != 3)
        {
            c.state->animation = 3;
            bomb->pev->sequence = 3;
            if (!ResetSequence(c.state, *c.sdk))
            {
                if (c.Bomb()) c.error->message = "LightZombie bomb attack sequence reset failed";
                return false;
            }
        }
        c.state->nextAttack = lz::BombNextAttack(row, gpGlobals->time);
        return true;
    }
};

// 109875E0
class BombIdle final : public BombNode
{
public:
    bool Tick(CSOLLightZombieBombContext& c) override
    {
        auto* bomb = c.Bomb();
        if (!bomb) return false;
        if (c.state->board.GetFloat("DieTime", 0.0f) > gpGlobals->time) return false;
        bomb->Killed(nullptr, GIB_NORMAL); // vt84(0, 0)
        return true;
    }
};

std::unique_ptr<BombNode> BuildBombTree()
{
    auto root = std::make_unique<bt::Selector<CSOLLightZombieBombContext>>();
    auto attack = std::make_unique<bt::Sequence<CSOLLightZombieBombContext>>();
    attack->Add(std::make_unique<BombFindTarget>());
    attack->Add(std::make_unique<BombAttack>());
    root->Add(std::move(attack));
    root->Add(std::make_unique<BombIdle>());
    return root;
}

}

// ---------------------------------------------------------------------------
bool CSOL_LightZombieExplosion(const std::shared_ptr<CCSOLScenarioRuntime>& runtime,
    const EHANDLE& inflictor, const EHANDLE& attacker, const Vector& point,
    bool (*current)(const void*), const void* context, csol::scenario::ConfigError& error)
{
    // 10988C70: radius 11EF65E8 (200), damage 11EF6A48 (300), kick 11EF6510 /
    // 11EF63F0 (600 / 600), explode.wav on the inflictor.
    Blast blast{point, point, lz::BombExplodeSound, lz::BombBlastDamage, lz::BombBlastRadius,
        lz::BombBlastKickSide, lz::BombBlastKickUp};
    return current && Explode(runtime, inflictor, attacker, blast, current, context, error);
}

bool CCSOLLightZombieBomb::Throw(const std::shared_ptr<CCSOLScenarioRuntime>& runtime, CSOLMonsterSpawnCall& boss,
    const Vector& origin, const Vector& direction, float speed, const csol::scenario::BossSkillRow& row,
    const CSOLLightZombieBombResources& resources, csol::scenario::ConfigError& error)
{
    const auto session = runtime ? runtime->session : nullptr;
    if (!session || !boss.BelongsTo(session->Map()) || !boss.Current()) return false;
    CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(session.get()));
    if (!resources.Ready() || !gpGlobals || !Finite(origin) || !Finite(direction) || !std::isfinite(speed) ||
        !g_engfuncs.pfnRandomLong || !g_engfuncs.pfnEmitSound)
    { error.message = "LightZombie bomb throw requires finite values and precached resources"; return false; }
    if (!SessionBombHealth(*session))
    { error.message = "LightZombie bomb health unavailable for this map and difficulty"; return false; }
    edict_t* owner = boss.Current()->edict();
    std::shared_ptr<CSOLLightZombieBombState> state;
    auto* entity = CSOLLightZombieBombState::Allocate<CCSOLLightZombieBomb>("lightzb_bomb", state, runtime, sdk, resources, false, error);
    if (!entity) return error.message.empty() && boss.Current() != nullptr;
    // CBaseEntity::Create (11408E50): owner, origin, zero angles, then Spawn.
    entity->pev->owner = owner;
    entity->pev->origin = origin;
    entity->pev->angles = g_vecZero;
    const int spawned = DispatchSpawn(entity->edict());
    auto* current = state->Current(sdk);
    if (!current || spawned < 0 || !state->spawned)
    {
        const bool failed = current != nullptr;
        state->Remove(sdk);
        if (failed && error.message.empty()) error.message = "LightZombie bomb Spawn failed";
        return !failed && boss.Current() != nullptr;
    }
    // 10987BB0: row, velocity, yaw-only angles, a random throw sound, stuck test.
    state->row = row;
    const auto velocity = lz::ThrowVelocity(Array(direction), speed);
    current->pev->velocity = Vector(velocity[0], velocity[1], velocity[2]);
    Vector angles = UTIL_VecToAngles(current->pev->velocity);
    angles.x = 0.0f;
    angles.z = 0.0f;
    current->pev->angles = angles;
    const int pick = RANDOM_LONG(0, 2);
    current = state->Current(sdk);
    if (!current) return boss.Current() != nullptr;
    if (pick >= 0 && pick <= 2)
        EMIT_SOUND_DYN(current->edict(), CHAN_ITEM, CSOLLightZombieBombSounds[1 + pick], 1.0f, 0.8f, 0, 100);
    StuckCheck(state, sdk);
    return boss.Current() != nullptr;
}

void CCSOLLightZombieBomb::Spawn()
{
    // 10987D10. Precache (vt16) is the map stage's (CSOLLightZombieBombResources).
    const auto state = m_state;
    if (!state) return;
    CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(state->session.get()));
    auto* current = state->Current(sdk);
    if (!current || !state->resources.Ready() || !gpGlobals) return;
    // 11383410 under mode 15 scales the int 1500 by the room difficulty.
    const auto health = SessionBombHealth(*state->session);
    if (!health) return; // Throw reports the Spawn failure
    pev->movetype = MOVETYPE_BOUNCE;
    pev->solid = SolidCsolContact;
    pev->takedamage = DAMAGE_YES;
    pev->flags |= FL_MONSTER;
    pev->deadflag = DEAD_NO;
    pev->max_health = pev->health = static_cast<float>(*health);
    pev->maxspeed = lz::BombMaxSpeed;
    pev->rendercolor = Vector(90.0f, 90.0f, 90.0f);
    pev->renderfx = 22; // CSO render effect 22 (no ReGameDLL name)
    SET_MODEL(edict(), CSOLLightZombieBombModels[0]);
    if (!state->Current(sdk) || pev->modelindex != state->resources.bomb) return;
    UTIL_SetOrigin(pev, pev->origin);
    Vector mins, maxs;
    ExtractBbox(0, mins, maxs);
    UTIL_SetSize(pev, mins, maxs);
    if (!state->Current(sdk)) return;
    state->board = {};
    state->tree = BuildBombTree();
    pev->frame = 0.0f;
    pev->framerate = 1.0f;
    if (state->animation != 0)
    {
        state->animation = 0;
        pev->sequence = 0;
        if (!ResetSequence(state, sdk)) return;
    }
    state->row.reset();
    // +DC = the owner's private data, else the world's.
    edict_t* ownerEdict = pev->owner ? pev->owner : INDEXENT(0);
    state->SetOwner(ownerEdict ? CBaseEntity::Instance(ownerEdict) : nullptr);
    state->nextAttack = 0.0f;
    state->treeAt = 0.0f;
    SetTouch(&CCSOLLightZombieBomb::BounceTouch);
    SetThink(&CCSOLLightZombieBomb::BounceThink);
    pev->nextthink = gpGlobals->time + 0.1f;
    state->deadline = gpGlobals->time + lz::BombBounceSeconds;
    state->spawned = true;
}

void CCSOLLightZombieBomb::OnDestroy()
{
    if (m_state) m_state->retired = true;
    m_state.reset();
    CBaseAnimating::OnDestroy();
}

void CCSOLLightZombieBomb::BounceThink()
{
    // 10985220
    const auto state = m_state;
    if (!state || state->retired || state->busy) return;
    CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(state->session.get()));
    if (!state->Current(sdk)) { state->Remove(sdk); return; }
    Operation operation(state);
    StudioFrameAdvance(0.0f);
    if (!state->Current(sdk)) return;
    const float now = gpGlobals->time;
    if (pev->movetype == MOVETYPE_STEP)
    {
        if ((pev->flags & FL_ONGROUND) || now > state->deadline)
        {
            pev->owner = nullptr;
            pev->solid = SOLID_SLIDEBOX;
            SetTouch(nullptr);
            SetThink(&CCSOLLightZombieBomb::BombThink);
            state->board.SetFloat("DieTime", lz::BombLifeSeconds + now); // 11EF6AE8
        }
    }
    else if (now > state->deadline)
    {
        pev->movetype = MOVETYPE_STEP;
        state->deadline = now + 1.0f;
    }
    pev->nextthink = now + 0.1f;
}

void CCSOLLightZombieBomb::BounceTouch(CBaseEntity* other)
{
    // 10985360: a BSP contact plays move.wav and keeps 0.8 of the velocity.
    const auto state = m_state;
    if (!state || state->retired || !other) return;
    CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(state->session.get()));
    if (!state->Current(sdk)) return;
    const bool bsp = other->IsBSPModel() != FALSE;
    if (!bsp || !state->Current(sdk)) return;
    EMIT_SOUND_DYN(edict(), CHAN_ITEM, CSOLLightZombieBombSounds[0], 1.0f, 0.8f, 0, 100);
    if (!state->Current(sdk)) return;
    pev->velocity = Vector(lz::BombBounceDamping * pev->velocity.x, lz::BombBounceDamping * pev->velocity.y,
        lz::BombBounceDamping * pev->velocity.z);
}

void CCSOLLightZombieBomb::BombThink()
{
    // 10984D00
    const auto state = m_state;
    if (!state || state->retired || state->busy) return;
    CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(state->session.get()));
    if (!state->Current(sdk)) { state->Remove(sdk); return; }
    Operation operation(state);
    csol::scenario::ConfigError error;
    pev->nextthink = gpGlobals->time + BombThinkInterval;
    const float interval = StudioFrameAdvance(0.0f);
    if (!state->Current(sdk)) return;
    DispatchAnimEvents(interval); // HandleAnimEvent is 10611F70 (ret 4) for CBomb
    if (!state->Current(sdk)) return;
    // 10988900: steer toward the remembered target.
    if (const int index = state->board.GetInt("TargetEntIndex", 0))
    {
        CBasePlayer* target = UTIL_PlayerByIndex(index);
        const bool alive = ValidEntity(target) && target->IsAlive() != FALSE;
        if (!state->Current(sdk)) return;
        if (!alive) state->board.SetInt("TargetEntIndex", 0);
        else
        {
            const auto steer = lz::BombTrack(BombThinkInterval, pev->angles.y, Array(pev->origin), Array(pev->origin),
                Array(pev->velocity), pev->maxspeed, Array(target->pev->origin));
            if (steer.turned) { pev->angles.y = steer.yaw; pev->angles.x = 0.0f; pev->angles.z = 0.0f; }
            pev->velocity = Vector(steer.velocity[0], steer.velocity[1], steer.velocity[2]);
        }
    }
    if (m_fSequenceFinished)
    {
        pev->framerate = 1.0f;
        const int sequence = lz::BombSequence(pev->velocity.x, pev->velocity.y);
        if (state->animation != sequence)
        {
            state->animation = static_cast<std::int16_t>(sequence);
            pev->sequence = sequence;
            if (!ResetSequence(state, sdk))
            {
                if (state->Current(sdk)) { error.message = "LightZombie bomb sequence reset failed"; Reject(state, sdk, error); }
                return;
            }
        }
    }
    if (!(state->treeAt <= gpGlobals->time)) return;
    if (state->tree)
    {
        CSOLLightZombieBombContext context{state, &sdk, &error};
        state->tree->Tick(context);
        if (!error.message.empty()) { Reject(state, sdk, error); return; }
    }
    StuckCheck(state, sdk);
    if (state->Current(sdk)) state->treeAt = gpGlobals->time + 0.1f;
}

BOOL CCSOLLightZombieBomb::TakeDamage(entvars_t* inflictor, entvars_t* attacker, float damage, int bits)
{
    // 109885A0: the mode-15 reward for a player hit, then base 1140A6D0.
    const auto state = m_state;
    if (!state) return CBaseAnimating::TakeDamage(inflictor, attacker, damage, bits);
    CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(state->session.get()));
    if (!state->Current(sdk)) return FALSE;
    auto* actor = attacker ? CBaseEntity::Instance(attacker) : nullptr;
    auto* player = actor && actor->IsPlayer() ? dynamic_cast<CBasePlayer*>(actor) : nullptr;
    if (!state->Current(sdk)) return FALSE;
    if (player && inflictor && !FNullEnt(inflictor))
    {
        csol::scenario::ConfigError error;
        const auto runtime = state->runtime.lock();
        const auto rewards = state->session->HitRewards();
        const auto profile = runtime && runtime->players ? runtime->players->Find(EHANDLE(player)) : nullptr;
        if (!rewards || !profile) error.message = "LightZombie bomb reward owners are unavailable";
        else if (profile->profile.moneyExtractor && !runtime->room.moneyOption)
            error.message = "LightZombie bomb reward room option is unavailable";
        else
        {
            struct Draw { float damage; bool extractor; int room; } draw{damage, profile->profile.moneyExtractor,
                runtime->room.moneyOption.value_or(0)};
            const auto reward = [](const csol::scenario::MonsterHitRewardSettings& settings, void* context,
                std::int32_t& experience, std::int32_t& money) -> bool
            {
                // 109886A1..10988758: P22..P26 in x87 order (light_zombie.hpp).
                const auto& value = *static_cast<Draw*>(context);
                if (!g_engfuncs.pfnRandomFloat || !std::isfinite(value.damage)) return false;
                const auto range = lz::BombRewardMoneyRange(settings.maximumMoney, settings.moneyPerDamage, value.damage);
                const float random = RANDOM_FLOAT(range.low, range.high);
                if (!std::isfinite(random)) return false;
                const auto result = lz::BombHitReward(settings.minimumExperience, settings.maximumExperience,
                    settings.experiencePerDamage, value.damage, random, value.extractor, value.room);
                experience = result.points;
                money = result.money;
                return true;
            };
            Live live{&state, &sdk};
            const auto result = rewards->CreditEntityHit(EHANDLE(player), EHANDLE(CBaseEntity::Instance(inflictor)),
                reward, &draw, &Live::Check, &live);
            if (result == CSOLMonsterRewardResult::Failed) error = rewards->Error();
        }
        if (!error.message.empty()) { Reject(state, sdk, error); return FALSE; }
        if (!state->Current(sdk)) return FALSE;
    }
    return CBaseAnimating::TakeDamage(inflictor, attacker, damage, bits);
}

void CCSOLLightZombieBomb::Killed(entvars_t*, int)
{
    // 10985E20: also reached from Bomb_Idle, the stuck test and the boss's
    // death tail (10985510).
    const auto state = m_state;
    if (!state) { CBaseAnimating::Killed(nullptr, GIB_NORMAL); return; }
    CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(state->session.get()));
    auto* current = state->Current(sdk);
    if (!current) { state->Remove(sdk); return; }
    pev->solid = SOLID_NOT;
    pev->takedamage = DAMAGE_NO;
    pev->deadflag = DEAD_DEAD;
    const EHANDLE self(this), attacker(state->Attacker(this));
    const Vector point = Center(); // vt280
    csol::scenario::ConfigError error;
    Live live{&state, &sdk};
    const auto runtime = state->runtime.lock();
    const bool exploded = CSOL_LightZombieExplosion(runtime, self, attacker, point, &Live::Check, &live, error);
    if (!exploded && !error.message.empty()) Reject(state, sdk, error);
    if (!state->Current(sdk)) return;
    pev->velocity = g_vecZero;
    SetThink(nullptr);
    state->Remove(sdk);
}

// ---------------------------------------------------------------------------
bool CCSOLLightZombieNuke::Drop(const std::shared_ptr<CCSOLScenarioRuntime>& runtime, CSOLMonsterSpawnCall& boss,
    const csol::scenario::BossSkillRow& row, const CSOLLightZombieBombResources& resources,
    int& index, csol::scenario::ConfigError& error)
{
    // 10986AD0 event 0 (after the boss's sequence 12 lock).
    index = 0;
    const auto session = runtime ? runtime->session : nullptr;
    if (!session || !boss.BelongsTo(session->Map()) || !boss.Current()) return false;
    CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(session.get()));
    if (!resources.Ready() || !gpGlobals || !g_engfuncs.pfnTraceLine)
    { error.message = "LightZombie nuke requires precached resources"; return false; }
    auto* host = boss.Current();
    // vt128 (pev->origin) with z replaced by 11EF67A8 (1500); boss angles.
    Vector origin = host->pev->origin;
    origin.z = lz::NukeHeight;
    const Vector angles = host->pev->angles;
    const EHANDLE bossHandle(host);
    if (!Finite(origin) || !Finite(angles)) { error.message = "LightZombie nuke origin is not finite"; return false; }
    std::shared_ptr<CSOLLightZombieBombState> state;
    auto* entity = CSOLLightZombieBombState::Allocate<CCSOLLightZombieNuke>("lightzb_nukebomb", state, runtime, sdk, resources, true, error);
    if (!entity) return error.message.empty() && boss.Current() != nullptr;
    entity->pev->owner = nullptr;
    entity->pev->origin = origin;
    entity->pev->angles = angles;
    const int spawned = DispatchSpawn(entity->edict());
    auto* current = state->Current(sdk);
    if (!current || spawned < 0 || !state->spawned)
    {
        const bool failed = current != nullptr;
        state->Remove(sdk);
        if (failed) error.message = "LightZombie nuke Spawn failed";
        return !failed && boss.Current() != nullptr;
    }
    if (!boss.Current()) { state->Remove(sdk); return false; }
    state->SetOwner(bossHandle.Get<CBaseEntity>());                   // +E0
    current->pev->dmg = row.damage;                                   // pev+210 = row+10
    state->radius = row.damageDistance;                               // +D4 = row+1C
    state->kickSide = row.kickSide;                                   // +D8 = row+3C
    state->kickUp = row.kickUp;                                       // +DC = row+40
    float speed = row.rushPower;                                      // row+44
    if (speed == 0.0f) speed = 1.0f;
    current->pev->velocity = Vector(speed * 0.0f, speed * 0.0f, speed * -1.0f);
    TraceResult trace{};
    const Vector start = current->pev->origin;
    const Vector end(start.x, start.y, start.z - NukeTraceDepth);
    UTIL_TraceLine(start, end, ignore_monsters, dont_ignore_glass, current->edict(), &trace);
    current = state->Current(sdk);
    if (!current || !boss.Current()) return false;
    const Vector ground = trace.vecEndPos;
    const auto timing = lz::NukeShadow(current->pev->origin.z, ground.z, speed);
    csol::cso_tent::Model shadow;
    shadow.extended = true; // TE138
    shadow.origin = {ground.x, ground.y, ground.z + 2.0f};
    shadow.model = static_cast<std::uint16_t>(resources.shadow);
    shadow.life = timing.life;
    shadow.framerate = timing.framerate;
    shadow.fade = 0;
    shadow.renderamt = 255;
    shadow.rendermode = 4;
    shadow.follow = -1;
    shadow.fadeSpeed = 0;
    if (!session->Messages().SendCsoTent(shadow, ground))
    { error.message = "LightZombie nuke shadow message failed"; return false; }
    current = state->Current(sdk);
    if (!current || !boss.Current()) return false;
    index = ENTINDEX(current->edict());
    return true;
}

bool CCSOLLightZombieNuke::Present(int index)
{
    // 10987B10: 1152E3D0(index), then the CNukeBomb class chain (11EF69E0).
    if (index <= 0 || !gpGlobals || index >= gpGlobals->maxEntities) return false;
    edict_t* edict = INDEXENT(index);
    if (!edict || edict->free) return false;
    return dynamic_cast<CCSOLLightZombieNuke*>(CBaseEntity::Instance(edict)) != nullptr;
}

void CCSOLLightZombieNuke::Spawn()
{
    // 109884A0
    const auto state = m_state;
    if (!state) return;
    CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(state->session.get()));
    if (!state->Current(sdk) || !state->resources.Ready() || !gpGlobals) return;
    pev->movetype = MOVETYPE_FLY;
    pev->solid = SOLID_SLIDEBOX;
    pev->rendercolor = Vector(90.0f, 90.0f, 90.0f);
    pev->renderfx = 22;
    SET_MODEL(edict(), CSOLLightZombieNukeModels[0]);
    if (!state->Current(sdk) || pev->modelindex != state->resources.nuke) return;
    UTIL_SetOrigin(pev, pev->origin);
    Vector mins, maxs;
    ExtractBbox(0, mins, maxs);
    UTIL_SetSize(pev, mins, maxs);
    if (!state->Current(sdk)) return;
    state->SetOwner(nullptr); // 1091F8C0(0)
    pev->sequence = 0;
    if (!ResetSequence(state, sdk)) return;
    SetTouch(&CCSOLLightZombieNuke::BombTouch);
    SetThink(&CCSOLLightZombieNuke::AnimationThink);
    pev->nextthink = gpGlobals->time + 0.1f;
    state->spawned = true;
}

void CCSOLLightZombieNuke::OnDestroy()
{
    if (m_state) m_state->retired = true;
    m_state.reset();
    CBaseAnimating::OnDestroy();
}

void CCSOLLightZombieNuke::AnimationThink()
{
    // 10918630
    const auto state = m_state;
    if (!state || state->retired) return;
    CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(state->session.get()));
    if (!state->Current(sdk)) { state->Remove(sdk); return; }
    StudioFrameAdvance(0.0f);
    if (state->Current(sdk)) pev->nextthink = gpGlobals->time + 0.1f;
}

void CCSOLLightZombieNuke::BombTouch(CBaseEntity*)
{
    // 10984E60: any contact detonates; then velocity 0, no think, remove.
    const auto state = m_state;
    if (!state || state->retired || state->busy) return;
    CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(state->session.get()));
    if (!state->Current(sdk)) { state->Remove(sdk); return; }
    Operation operation(state);
    const EHANDLE self(this), attacker(state->Attacker(this));
    Blast blast{Center(), pev->origin, lz::NukeExplodeSound, pev->dmg, state->radius, state->kickSide, state->kickUp};
    csol::scenario::ConfigError error;
    Live live{&state, &sdk};
    const bool exploded = Explode(state->runtime.lock(), self, attacker, blast, &Live::Check, &live, error);
    if (!exploded && !error.message.empty()) Reject(state, sdk, error);
    if (!state->Current(sdk)) return;
    pev->velocity = g_vecZero;
    SetThink(nullptr);
    state->Remove(sdk);
}
