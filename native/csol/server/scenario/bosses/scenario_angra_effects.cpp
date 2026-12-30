// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "scenario_angra_effects.h"
#include "../../../scenario/core/player_poison.hpp"
#include "../../../scenario/bosses/oberon_combat.hpp"
#include "../monsters/scenario_monster_pool.h"
#include "../core/scenario_entity_access.h"

#include <array>
#include <cmath>
#include <cstring>

#pragma clang fp contract(off)
LINK_ENTITY_TO_CLASS(poisonbreath, CCSOLAngraEffect, CCSEntity)
LINK_ENTITY_TO_CLASS(poisonzone, CCSOLAngraEffect, CCSEntity)
LINK_ENTITY_TO_CLASS(quakeeffect, CCSOLAngraEffect, CCSEntity)
LINK_ENTITY_TO_CLASS(sen_airstrike_rocket, CCSOLAngraEffect, CCSEntity)

namespace
{
namespace combat = csol::scenario::oberon;
using RuntimePtr = std::shared_ptr<CCSOLScenarioRuntime>;
enum class Kind { Breath, Zone, Quake, Rocket };
constexpr const char* Names[]{"poisonbreath", "poisonzone", "quakeeffect", "sen_airstrike_rocket"};
using Emitter = CCSOLScenarioMessages::TempEmit;
void Send(const CCSOLScenarioSession& session, Emitter& e, const Vector& p, const Vector& v)
{
    e.offset = {p.x, p.y, p.z};
    e.velocity = {v.x, v.y, v.z};
    if (!session.Messages().SendTempEmit(e))
        session.Messages().WarnVisualFailure(CSOLScenarioVisual::BossSkillHint, "Angra TempEmit failed");
}

Emitter Mist(bool smoke, bool attached)
{
    Emitter e;
    e.sprite = smoke ? CSOLAngraSmoke : CSOLAngraSpit;
    e.attached = attached;
    e.flags = 52;
    e.byte8 = smoke ? 1 : 2;
    e.byte9 = 15;
    e.byte10 = smoke ? 4 : 5;
    e.alpha = smoke ? 110.0f : 150.0f;
    e.red = smoke ? 60.0f : 255.0f;
    e.green = smoke ? 200.0f : 255.0f;
    e.blue = smoke ? 80.0f : 255.0f;
    e.gravity = smoke ? 0.05f : 0.1f;
    e.fade = 0.5f;
    return e;
}
}

void CSOL_AngraMist(const CCSOLScenarioSession& session, CCSOLScenarioMonster& boss, const Vector& point,
    const Vector& direction, int type, int repeat)
{
    const auto access = session.Map().EntityAccess();
    if (!access || !access->Allowed()) return;
    const auto& p = *boss.pev;
    const Vector origin = p.origin;
    const float yaw = p.angles.y;
    const int index = type == 59 ? ENTINDEX(boss.edict()) : 0;
    const int beams = type == 53 ? 3 : 1;
    for (int i = 0; i < beams; ++i)
    {
        const auto f = combat::Forward(yaw + float((i - 1) * 15));
        const Vector ray = type == 53 ? Vector(f[0], f[1], 0) : direction;
        for (int layer = 0; layer < 2 && access->Allowed(); ++layer)
        {
            const bool smoke = layer == 0;
            auto e = Mist(smoke, type == 59);
            Vector pos = point, velocity = ray;
            if (type == 59)
            {
                e.owner = index;
                e.count = smoke ? 50 : 40;
                e.interval = smoke ? 0.03f : 0.05f;
                e.life = 0.9f;
                e.gravity = 0.05f;
                e.size = smoke ? float(RANDOM_LONG(120, 140)) : float(RANDOM_LONG(200, 210));
                e.growth = smoke ? RANDOM_FLOAT(15.0f, 22.0f) : 10.0f;
                pos = g_vecZero;
                velocity = ray * (smoke ? 1.4f : 1.6f);
            }
            else if (type == 56)
            {
                const int tick = 16 - repeat;
                e.count = tick / 2 + (smoke ? 2 : 3);
                e.interval = smoke ? 0.07f : 0.05f;
                e.life = 1.1f + float(tick) * 0.04f - (smoke ? 0.0f : 0.1f);
                e.size = smoke ? float(RANDOM_LONG(60, 80)) : float(RANDOM_LONG(160, 190));
                e.growth = RANDOM_FLOAT(8.0f, 12.0f);
            }
            else
            {
                const bool wide = type == 54;
                pos = origin + (wide ? ray * 220.0f : direction * 230.0f);
                e.count = wide ? (smoke ? 4 : 5) : (smoke ? 12 : 15);
                e.interval = smoke ? 0.09f : 0.07f;
                e.life = smoke ? 1.4f : 1.3f;
                e.size = smoke ? float(RANDOM_LONG(80, 100)) : float(RANDOM_LONG(200, 210));
                e.growth = smoke ? RANDOM_FLOAT(16.0f, 22.0f) : RANDOM_FLOAT(9.0f, 16.0f);
                velocity = ray * (wide ? (smoke ? 550.0f : 600.0f) : (smoke ? 700.0f : 760.0f));
            }
            e.spread = float(RANDOM_LONG(-32, 32));
            if (smoke) e.green += float(RANDOM_LONG(-32, 32));
            if (access->Allowed()) Send(session, e, pos, velocity);
        }
    }
}

bool CSOL_AngraPoison(const RuntimePtr& runtime, CBasePlayer& player,
    std::uint8_t level, std::uint8_t seconds, csol::scenario::ConfigError& error)
{
    const auto players = runtime ? runtime->players : nullptr;
    if (!players || !gpGlobals || runtime->Closing()) return false;
    const EHANDLE handle(&player);
    const auto life = players->MonsterSkillLife(handle);
    if (!life || players->AnyProtectionActive(handle, gpGlobals->time)) return true;
    if (!players->ApplyPoison(handle, level, seconds, error)) return false;
    if (runtime->players != players || runtime->Closing() || players->MonsterSkillLife(handle) != life) return true;
    return players->MarkPoisonScreen(handle, 0x52);
}

struct CSOLAngraEffectState
{
    using Ptr = std::shared_ptr<CSOLAngraEffectState>;
    std::weak_ptr<CCSOLScenarioRuntime> runtime;
    std::shared_ptr<CCSOLScenarioSession> session;
    std::shared_ptr<const CSOLScenarioEntityAccess> access;
    EHANDLE entity, creator;
    std::uint64_t round{}, lease{};
    Kind kind{};
    bool spawned{}, retired{}, busy{}, shortZone{};
    int steps{}, particles{}, explosion{};
    float damage{}, level{}, side{}, up{}, deadline{};
    Vector low{}, high{}, lowStep{}, highStep{};

    CCSOLAngraEffect* Attached() const
    {
        if (!access || !access->Allowed()) return nullptr;
        auto* e = dynamic_cast<CCSOLAngraEffect*>(entity.Get<CBaseEntity>());
        return e && e->m_state.get() == this && !(e->pev->flags & FL_KILLME) ? e : nullptr;
    }

    CCSOLAngraEffect* Current() const
    {
        const auto owner = runtime.lock();
        return !retired && owner && !owner->Closing() && owner->session == session &&
            session->Map().RoundGeneration() == round && session->Map().EntityAccess() == access ? Attached() : nullptr;
    }

    CCSOLScenarioMonster* Creator() const
    {
        if (!Current()) return nullptr;
        auto* m = dynamic_cast<CCSOLScenarioMonster*>(creator.Get<CBaseEntity>());
        return m && m->Pool() && m->Pool()->Lease(*m) == lease && m->Pool()->Borrowed(*m) ? m : nullptr;
    }

    void Remove()
    {
        if (retired) return;
        retired = true;
        auto* e = Attached();
        if (!e) return;
        e->SetTouch(nullptr);
        e->SetThink(nullptr);
        e->pev->nextthink = 0;
        UTIL_Remove(e);
    }

    static Ptr Make(const RuntimePtr& runtime, CCSOLScenarioMonster* owner, const Vector& origin, Kind kind)
    {
        if (!runtime || runtime->Closing() || !runtime->session || !owner || !owner->Pool()) return {};
        const auto session = runtime->session;
        const auto access = session->Map().EntityAccess();
        CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(session.get()));
        if (!access || !access->Allowed() || !sdk.Current()) return {};
        auto s = std::make_shared<CSOLAngraEffectState>();
        s->kind = kind;
        s->access = access;
        s->runtime = runtime;
        s->session = session;
        s->round = session->Map().RoundGeneration();
        s->creator = owner;
        s->lease = owner->Pool()->Lease(*owner);
        edict_t* const allocated = CREATE_NAMED_ENTITY(MAKE_STRING(Names[static_cast<unsigned>(kind)]));
        if (!access->Allowed() || FNullEnt(allocated)) return {};
        s->entity = allocated;
        auto* e = dynamic_cast<CCSOLAngraEffect*>(s->entity.Get<CBaseEntity>());
        if (!e || e->m_state) return {};
        e->m_state = s;
        if (!sdk.Current() || !s->Creator()) { s->Remove(); return {}; }
        e->pev->owner = kind == Kind::Rocket ? nullptr : owner->edict();
        e->pev->angles = owner->pev->angles;
        UTIL_SetOrigin(e->pev, origin);
        if (!sdk.Current() || !s->Creator() || DispatchSpawn(allocated) < 0 ||
            !sdk.Current() || !s->Creator() || !s->spawned)
        { s->Remove(); return {}; }
        return s;
    }

    void Burst();
    void Zone();
    void Seek();
    void Explode(bool damageMonsters);
};

void CCSOLAngraEffect::Spawn()
{
    const auto s = m_state;
    if (!s || !s->Current()) { UTIL_Remove(this); return; }
    pev->movetype = MOVETYPE_FLY;
    pev->solid = SOLID_TRIGGER;
    pev->effects |= EF_NODRAW;
    const char* model = nullptr;
    switch (s->kind)
    {
    case Kind::Quake:
        pev->solid = SOLID_NOT;
        model = CSOLAngraQuake;
        break;
    case Kind::Breath:
        pev->effects &= ~EF_NODRAW;
        model = CSOLAngraBreath;
        break;
    case Kind::Rocket:
        pev->solid = SOLID_NOT;
        model = "models/shell_svdex.mdl";
        break;
    case Kind::Zone: break;
    }
    if (model) SET_MODEL(edict(), model);
    if (!s->Current()) return;
    if (s->kind == Kind::Quake || s->kind == Kind::Breath)
    {
        pev->rendermode = kRenderTransAdd;
        pev->renderfx = kRenderFxNone;
        pev->renderamt = s->kind == Kind::Quake ? 255.0f : 230.0f;
    }
    s->spawned = true;
    SetThink(&CCSOLAngraEffect::Tick);
}

void CCSOLAngraEffect::OnDestroy()
{
    if (m_state) m_state->retired = true;
    m_state.reset();
    CBaseAnimating::OnDestroy();
}
int CCSOLAngraEffect::Classify()
{
    return m_state && m_state->kind == Kind::Breath ? 29 : CBaseAnimating::Classify();
}
void CCSOLAngraEffect::Retire()
{
    const auto s = m_state;
    if (s) s->Remove();
}

bool CCSOLAngraEffect::Quake(Runtime runtime, Call& call, const Vector& point)
{
    auto s = CSOLAngraEffectState::Make(runtime, call.Current(), point, Kind::Quake);
    if (!s || !call.Current()) return false;
    auto* e = s->Current();
    e->pev->effects &= ~EF_NODRAW;
    e->pev->sequence = 0;
    const bool reset = CSOL_ResetScenarioSequenceInfo(*e, [](const void* value) -> CBaseAnimating*
    { return static_cast<const CSOLAngraEffectState*>(value)->Current(); }, s.get());
    if (!reset || !s->Current()) { s->Remove(); return false; }
    s->deadline = gpGlobals->time + 3.75f;
    e->pev->nextthink = gpGlobals->time + 1.5f;
    return true;
}

bool CCSOLAngraEffect::Breath(Runtime runtime, Call& call, const Vector& origin, const Vector& velocity,
    const csol::scenario::BossSkillRow& row, bool pool)
{
    auto s = CSOLAngraEffectState::Make(runtime, call.Current(), origin, Kind::Breath);
    if (!s || !call.Current()) return false;
    s->damage = row.damage;
    s->side = row.kickSide;
    s->up = row.kickUp;
    s->level = row.rushPower;
    s->shortZone = pool;
    Vector angles;
    VEC_TO_ANGLES(velocity, angles);
    auto* e = s->Current();
    if (!e) return false;
    UTIL_SetSize(e->pev, Vector(-50,-50,-50), Vector(50,50,50));
    if (!s->Current()) return false;
    e->pev->velocity = velocity;
    e->pev->angles = angles;
    e->pev->nextthink = gpGlobals->time + 0.05f;
    e->SetTouch(&CCSOLAngraEffect::Hit);
    return true;
}

bool CCSOLAngraEffect::Cloud(Runtime runtime, Call& call, const Vector& center,
    const Vector& low, const Vector& high, EHANDLE& out)
{
    auto s = CSOLAngraEffectState::Make(runtime, call.Current(), center, Kind::Zone);
    if (!s || !call.Current()) return false;
    s->low = low;
    s->high = high;
    s->particles = 8;
    s->damage = 10.0f;
    s->Current()->pev->nextthink = gpGlobals->time + 0.5f;
    out = s->entity;
    return true;
}

void CCSOLAngraEffect::Expand(float lowX, float highX, float lowY, float highY)
{
    const auto s = m_state;
    if (!s || !s->Current() || s->kind != Kind::Zone) return;
    s->lowStep = Vector((lowX - s->low.x) / 6.0f, (lowY - s->low.y) / 6.0f, 0);
    s->highStep = Vector((highX - s->high.x) / 6.0f, (highY - s->high.y) / 6.0f, 0);
    s->steps = 6;
    s->damage = 450.0f;
    pev->nextthink = gpGlobals->time + 0.5f;
}

namespace
{
struct Callback
{
    CSOLAngraEffectState& state;
    explicit Callback(CSOLAngraEffectState& s) : state(s) { state.busy = true; }
    ~Callback() { state.busy = false; }
};
}

void CCSOLAngraEffect::Tick()
{
    const auto s = m_state;
    if (!s || s->busy || s->retired) return;
    CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(s->session.get()));
    Callback guard(*s);
    if (!sdk.Current() || !s->Current()) { s->Remove(); return; }
    if (s->kind == Kind::Rocket) { s->Seek(); return; }
    if (!s->Creator()) { s->Remove(); return; }
    switch (s->kind)
    {
    case Kind::Breath:
        if (!IsInWorld() || !s->Current() || DotProduct(pev->velocity, pev->velocity) < 2500.0f)
        { s->Remove(); return; }
        if (pev->flags & FL_ONGROUND) s->Burst();
        else pev->nextthink = float(double(gpGlobals->time) + 0.05);
        break;
    case Kind::Zone: s->Zone(); break;
    case Kind::Quake:
        pev->renderamt -= 17.0f;
        if (pev->renderamt <= 0.0f || gpGlobals->time > s->deadline) s->Remove();
        else pev->nextthink = gpGlobals->time + 0.05f;
        break;
    case Kind::Rocket: break;
    }
}

void CCSOLAngraEffect::Hit(CBaseEntity* other)
{
    const auto s = m_state;
    if (!s || s->busy || s->retired || s->kind != Kind::Breath || !other) return;
    CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(s->session.get()));
    Callback guard(*s);
    if (!sdk.Current() || !s->Creator()) { s->Remove(); return; }
    const auto classification = other->Classify();
    if (classification == 29 || classification == 17) return;
    if (s->Creator()) s->Burst();
    else s->Remove();
}

void CSOLAngraEffectState::Burst()
{
    auto* e = Current();
    if (!e) return;
    e->SetTouch(nullptr);
    e->SetThink(nullptr);
    EMIT_SOUND(e->edict(), CHAN_VOICE, CSOLAngraSpitSound, 0.5f, ATTN_NORM);
    if (!Creator()) { Remove(); return; }
    const auto world = runtime.lock();
    const Vector point = e->pev->origin;
    csol::scenario::ConfigError error;
    const bool completed = CSOL_AngraPlayers(world, e, false, [&](CBasePlayer& player, const auto& same)
    {
        const auto delta = player.pev->origin - point;
        const float square = delta.x * delta.x + delta.y * delta.y;
        if (player.pev->deadflag != DEAD_NO || !(std::trunc(std::fabs(delta.z)) < 59.055f) ||
            !(square < 38749.918f)) return true;
        if (!session->Messages().SendMonsterSkillShake(player.edict()))
        { error.message = "Angra poison shake failed"; return false; }
        auto* source = Creator();
        if (!source) return false;
        if (!same()) return true;
        player.TakeDamage(e->pev, source->pev, damage, DMG_POISON);
        if (!Creator()) return false;
        if (!same() || player.pev->deadflag != DEAD_NO) return true;
        if (!CSOL_AngraPoison(world, player, csol::scenario::poison::LevelByte(level), 8, error)) return false;
        if (!Creator()) return false;
        if (!same() || player.pev->deadflag != DEAD_NO) return true;
        const float inverse = combat::InverseLength(square);
        const float falloff = 1.0f - (1.0f / inverse) * 0.00508001028f;
        player.pev->velocity.x += delta.x * inverse * falloff * side;
        player.pev->velocity.y += delta.y * inverse * falloff * side;
        player.pev->velocity.z += falloff * up;
        return true;
    });
    if (completed && shortZone && Creator())
    {
        auto zone = Make(world, Creator(), point - Vector(0, 0, 30), Kind::Zone);
        if (zone)
        {
            zone->low = point - Vector(50, 50, 0);
            zone->high = point + Vector(50, 50, 0);
            zone->damage = 10.0f;
            zone->particles = 2;
            zone->shortZone = true;
            Callback lock(*zone);
            zone->Zone();
        }
        else if (Current()) error.message = "Angra poison puddle creation failed";
    }
    const bool failed = !error.message.empty() && Current();
    Remove();
    if (failed) CSOL_RejectGameRules(error.message.c_str());
}

void CSOLAngraEffectState::Zone()
{
    if (shortZone && --particles == 0) { Remove(); return; }
    if (steps > 0)
    {
        if (--steps % 3 != 0) ++particles;
        low = low + lowStep;
        high = high + highStep;
    }
    const auto world = runtime.lock();
    auto* e = Current();
    if (!e) return;
    csol::scenario::ConfigError error;
    const bool completed = CSOL_AngraPlayers(world, e, false, [&](CBasePlayer& player, const auto& same)
    {
        const auto& p = player.pev->origin;
        if (!(p.x > low.x && p.x < high.x && p.y > low.y && p.y < high.y)) return true;
        auto* source = Creator();
        if (!source) return false;
        player.TakeDamage(e->pev, source->pev, damage, DMG_POISON);
        if (!Creator()) return false;
        return !same() || player.pev->deadflag != DEAD_NO || CSOL_AngraPoison(world, player, 50, 3, error);
    });
    if (!completed || !Creator())
    {
        const bool failed = Current() && !error.message.empty();
        Remove();
        if (failed) CSOL_RejectGameRules(error.message.c_str());
        return;
    }
    const float z = e->pev->origin.z + 25.0f;
    for (int i = 0; i < particles; ++i)
    {
        for (const bool smoke : {true, false})
        {
            const float x = RANDOM_FLOAT(low.x, high.x);
            const float y = RANDOM_FLOAT(low.y, high.y);
            auto mist = Mist(smoke, false);
            mist.count = 1;
            mist.interval = 0;
            mist.life = smoke ? 4.0f : 3.5f;
            mist.alpha = 110.0f;
            mist.gravity = 0.05f;
            mist.fade = smoke ? 0.0f : 0.5f;
            mist.growth = RANDOM_FLOAT(smoke ? 2.0f : 3.0f, smoke ? 3.0f : 4.0f);
            mist.size = float(smoke ? RANDOM_LONG(50,60) : RANDOM_LONG(20,30));
            mist.spread = float(RANDOM_LONG(-5,5));
            if (smoke) mist.green += float(RANDOM_LONG(-32,32));
            else
            {
                mist.byte9 = RANDOM_LONG(5,10);
                mist.sprite = CSOLAngraCloud;
            }
            if (!Current()) return;
            Send(*session, mist, Vector(x, y, z), g_vecZero);
            if (!Current()) return;
        }
    }
    e->pev->nextthink = gpGlobals->time + 0.5f;
}

bool CCSOLAngraEffect::Rocket(Runtime runtime, Call& call, const Vector& origin, float delay)
{
    auto s = CSOLAngraEffectState::Make(runtime, call.Current(), origin, Kind::Rocket);
    if (!s) return false;
    const int trail = MODEL_INDEX(CSOLAngraTrail);
    const int explosion = MODEL_INDEX(CSOLAngraExplosion);
    auto* e = s->Current();
    if (!e || !call.Current() || trail <= 0 || explosion <= 0)
    { s->Remove(); return false; }
    s->explosion = explosion;
    e->pev->angles = g_vecZero;
    e->pev->velocity = g_vecZero;
    EMIT_SOUND(e->edict(), CHAN_AUTO, CSOLAngraRocketSound, 1.0f, ATTN_NORM);
    if (!s->Current()) return false;
    const int index = ENTINDEX(e->edict());
    if (!s->Current()) return false;
    MESSAGE_BEGIN(MSG_BROADCAST, SVC_TEMPENTITY);
    WRITE_BYTE(TE_BEAMFOLLOW);
    WRITE_SHORT(index);
    WRITE_SHORT(trail);
    WRITE_BYTE(15);
    WRITE_BYTE(3);
    WRITE_BYTE(224);
    WRITE_BYTE(224);
    WRITE_BYTE(255);
    WRITE_BYTE(255);
    MESSAGE_END();
    if (!s->Current() || !call.Current()) { s->Remove(); return false; }
    e->pev->effects &= ~EF_NODRAW;
    s->deadline = float(double(gpGlobals->time + 60.0f) - 0.5);
    e->pev->nextthink = gpGlobals->time + delay;
    return true;
}

void CSOLAngraEffectState::Seek()
{
    auto* target = Creator();
    if (!target) { Explode(false); return; }
    auto* e = Current();
    const Vector delta = target->pev->origin - e->pev->origin;
    if (delta.Length() <= 160.0f) { Explode(true); return; }
    if (gpGlobals->time > deadline) { Explode(false); return; }
    const Vector velocity = (e->pev->velocity + delta.Normalize() * 350.0f).Normalize() * 900.0f;
    Vector angles;
    VEC_TO_ANGLES(velocity, angles);
    if (!Current()) return;
    e->pev->velocity = velocity;
    e->pev->angles = angles;
    e->pev->nextthink = float(double(gpGlobals->time) + 0.05);
}

void CSOLAngraEffectState::Explode(bool damageMonsters)
{
    auto* e = Current();
    if (!e) return;
    e->SetThink(nullptr);
    const Vector p = e->pev->origin;
    const float x = p.x + RANDOM_FLOAT(-32.0f, 32.0f);
    const float y = p.y + RANDOM_FLOAT(-32.0f, 32.0f);
    const float z = p.z + RANDOM_FLOAT(10.0f, 25.0f);
    if (!Current()) return;
    MESSAGE_BEGIN(MSG_PVS, SVC_TEMPENTITY, p);
    WRITE_BYTE(TE_EXPLOSION);
    WRITE_COORD(x);
    WRITE_COORD(y);
    WRITE_COORD(z);
    WRITE_SHORT(explosion);
    WRITE_BYTE(30);
    WRITE_BYTE(30);
    WRITE_BYTE(4);
    MESSAGE_END();
    if (!Current()) return;
    EMIT_SOUND(e->edict(), CHAN_AUTO, CSOLAngraImpactSound, 1.0f, ATTN_NORM);
    if (!Current()) return;
    e->pev->effects |= EF_NODRAW;
    e->pev->velocity = g_vecZero;
    // 11394450 -> 11382340. The rocket has no shooter. Its lock-on target
    // is not an attacker. Snapshot before the first reentrant damage callback.
    auto* boss = Creator();
    if (damageMonsters && boss)
    {
        auto* pool = boss->Pool();
        struct Victim { std::size_t slot; std::uint64_t lease; };
        std::array<Victim, CCSOLMonsterPool::Capacity> targets;
        std::size_t count = 0;
        constexpr float radius = 314.96f;
        for (std::size_t i = 0; i < targets.size(); ++i)
        {
            auto* m = pool->At(i);
            if (!m || !m->pev->solid || !pool->Borrowed(*m)) continue;
            const Vector d = m->pev->origin - p;
            if (DotProduct(d,d) < radius * radius)
                targets[count++] = {i, pool->Lease(*m)};
        }
        for (std::size_t i = 0; i < count; ++i)
        {
            auto* source = Creator();
            if (!source || source->Pool() != pool) break;
            if (auto* m = pool->ResolveLease(targets[i].slot, targets[i].lease, true))
                m->TakeDamage(e->pev, e->pev, 200.0f, 0x01000000);
        }
    }
    Remove();
}
