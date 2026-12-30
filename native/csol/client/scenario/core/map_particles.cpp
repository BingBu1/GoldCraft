// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../runtime.hpp"
#include "map_particles.hpp"
#include "../../../scenario/core/map_particles.hpp"
#include "../../../scenario/core/particle_runtime.hpp"
#include "../../../scenario/core/particle_visibility.hpp"
#include <event_api.h>
#include <triangleapi.h>
#include <cstring>
#include <ostream>
#include <string>
#include <vector>

#pragma clang fp contract(off)

namespace csol::client
{
namespace
{
namespace mp = csol::map_particles;
struct Record
{
    mp::Emitter emitter;
    const model_t* model{};
    bool supported{};
};
struct Slot
{
    mp::Particle particle;
    const model_t* model{};
    float nextPvsCheck{};
    bool inPvs{};
};
std::vector<Record> records;      // 18149B7C0 table, filled per map
particles::OrdinaryPool<Slot> pool; // host pool for CSOParticle payloads
std::string loadedLevel;
std::uint64_t epoch{};
const int* parseCount{};
unsigned emitted{}, unsupported{}, badSprites{}, messages{}, rejected{}, followStops{};
bool busy{};
struct Busy { Busy() { busy = true; } ~Busy() { busy = false; } };

// Cold, once per level: read the BSP entity lump (18149BD30/18149D600) and
// resolve each sprite precached by the server's particle_emitter.
void LoadLevel()
{
    const char* level = engine.pfnGetLevelName ? engine.pfnGetLevelName() : nullptr;
    const std::string name = level ? level : "";
    if (name == loadedLevel) return;
    loadedLevel = name;
    ++epoch;
    records.clear();
    pool.Clear();
    if (name.empty()) return;
    const auto bytes = ReadResource(name.c_str());
    if (bytes.size() < 12) return;
    const auto u32 = [&](std::size_t at)
    {
        std::uint32_t v{};
        std::memcpy(&v, bytes.data() + at, 4);
        return v;
    };
    const auto version = u32(0), offset = u32(4), length = u32(8);
    if (version - 29 > 1 || offset > bytes.size() || length > bytes.size() - offset) return;
    const std::string_view lump(reinterpret_cast<const char*>(bytes.data()) + offset, length);
    for (auto& emitter : mp::ParseEntities(lump))
    {
        Record record{std::move(emitter)};
        record.supported = mp::Supported(record.emitter);
        if (!record.supported) ++unsupported;
        if (engine.pEventAPI && engine.pEventAPI->EV_FindModelIndex && engine.hudGetModelByIndex)
        {
            const int index = engine.pEventAPI->EV_FindModelIndex(record.emitter.model.c_str());
            record.model = index > 0 ? engine.hudGetModelByIndex(index) : nullptr;
        }
        records.push_back(std::move(record));
    }
}

const cl_entity_t* FollowEntity(int index)
{
    auto* entity = engine.GetEntityByIndex ? engine.GetEntityByIndex(index) : nullptr;
    return entity && parseCount && entity->curstate.messagenum == *parseCount ? entity : nullptr;
}

// "PEmitter" (18149E8A0): short group, short follow, byte on, coords if on.
int Receive(const char*, int size, void* data)
{
    SynchronizeSession();
    LoadLevel();
    const auto* b = static_cast<const unsigned char*>(data);
    if (!b || (size != 5 && size != 11)) { ++rejected; return 1; }
    const auto i16 = [&](int at) { return int(std::int16_t(b[at] | (b[at + 1] << 8))); };
    const int group = i16(0), follow = std::uint16_t(i16(2));
    const bool on = b[4] != 0;
    if (on != (size == 11)) { ++rejected; return 1; }
    mp::Vec3 direction{};
    if (on) for (int axis = 0; axis < 3; ++axis) direction[axis] = float(i16(5 + axis * 2)) * (1.0f / 8.0f);
    const float now = float(engine.GetClientTime());
    ++messages;
    for (auto& record : records)
    {
        if (record.emitter.group != group) continue;
        const cl_entity_t* entity = follow ? engine.GetEntityByIndex(follow) : nullptr;
        const mp::Vec3 origin = entity ? mp::Vec3{entity->origin[0], entity->origin[1], entity->origin[2]} : mp::Vec3{};
        mp::ApplyMessage(record.emitter, follow, on, direction, entity ? &origin : nullptr, now);
    }
    return 1;
}

struct Random
{
    float operator()(float low, float high) const { return engine.pfnRandomFloat(low, high); }
};

particles::Frustum frustum;
mp::Vec3 cameraAngles{};
float svGravity{};

struct Host
{
    std::uint64_t generation;
    float Time() const { return float(engine.GetClientTime()); }
    bool Visible(Slot& slot) const
    {
        const float extent = slot.particle.size / 5.f;
        const float now = Time();
        auto* tri = engine.pTriAPI;
        if (now >= slot.nextPvsCheck && tri->BoxInPVS)
        {
            float mins[3], maxs[3];
            for (unsigned axis = 0; axis < 3; ++axis)
            {
                mins[axis] = slot.particle.origin[axis] - extent;
                maxs[axis] = slot.particle.origin[axis] + extent;
            }
            slot.inPvs = tri->BoxInPVS(mins, maxs) != 0;
            slot.nextPvsCheck = float(double(Time()) + double(.1f));
        }
        return particles::FixedBoundsVisible(slot.particle.origin, extent, frustum, slot.inPvs);
    }
    particles::Vec3 SortOrigin() const
    {
        const auto* local = engine.GetLocalPlayer();
        return local ? particles::Vec3{local->origin[0], local->origin[1], local->origin[2]} : particles::Vec3{};
    }
    particles::Vec3 Position(const Slot& slot) const { return slot.particle.origin; }
    void Update(Slot& slot, float snapshot) const
    {
        mp::Tick(slot.particle, snapshot, pool.PreviousTime(), svGravity, cameraAngles, Time());
    }
    float Die(const Slot& slot) const { return slot.particle.die; }
    void Retire(Slot&) const {} // 1814D0D70: flags336 0x400 clear -> base no-op
    void Draw(const Slot& slot) const
    {
        const auto& p = slot.particle;
        if (p.die == Time()) return;
        auto* tri = engine.pTriAPI;
        mp::Vec3 forward, right, up;
        engine.pfnAngleVectors(const_cast<float*>(p.angles.data()), forward.data(), right.data(), up.data());
        const auto corners = mp::Corners(p, right, up);
        if (!tri->SpriteTexture(const_cast<model_t*>(slot.model), p.frame)) return;
        tri->RenderMode(p.rendermode);
        tri->CullFace(TRI_NONE);
        tri->Begin(TRI_QUADS);
        tri->Color4f(p.color[0] / 255.f, p.color[1] / 255.f, p.color[2] / 255.f, p.alpha / 255.f);
        constexpr float uv[4][2]{{0, 0}, {0, 1}, {1, 1}, {1, 0}};
        for (unsigned corner = 0; corner < 4; ++corner)
        {
            tri->TexCoord2f(uv[corner][0], uv[corner][1]);
            tri->Vertex3f(corners[corner][0], corners[corner][1], corners[corner][2]);
        }
        tri->End();
        tri->Color4f(1, 1, 1, 1);
        tri->RenderMode(kRenderNormal);
        tri->CullFace(TRI_FRONT);
    }
};
}

void InitializeMapParticles()
{
    void* count{};
    if (api->ResolveGameSymbol(api->GetEngineBase(), "cl_parsecount", MH_GAMESYMBOL_KIND_GLOBAL, &count) == MH_GAMESYMBOL_OK)
        parseCount = static_cast<const int*>(count);
    pool.Prepare();
    // A new message: HookUserMsg registers it (the original client hooks it).
    engine.pfnHookUserMsg(const_cast<char*>("PEmitter"), Receive);
}

// 18149D930, once per client frame.
void UpdateMapParticleEmitters()
{
    if (busy || !engine.GetClientTime || !engine.pfnRandomFloat) return;
    Busy guard;
    LoadLevel();
    const float now = float(engine.GetClientTime());
    Random random;
    for (auto& record : records)
    {
        auto& e = record.emitter;
        if (!e.on || !(e.remaining > 0 || e.emitCounter == -1)) continue;
        if (!(now > e.nextFire && e.nextFire != 0.f)) continue;
        if (e.remaining > 0) --e.remaining;
        e.nextFire = now + e.fireDelay;
        if (!record.model && engine.pEventAPI && engine.pEventAPI->EV_FindModelIndex && engine.hudGetModelByIndex)
        {
            // Host: a level read during sign-on may precede the precache list.
            const int index = engine.pEventAPI->EV_FindModelIndex(e.model.c_str());
            record.model = index > 0 ? engine.hudGetModelByIndex(index) : nullptr;
        }
        if (!record.model) { ++badSprites; continue; } // "Bad sprite in particle emitter"
        if (!record.supported) continue;               // untraced branches stay off
        mp::Vec3 origin = e.origin;
        if (e.follow)
        {
            const auto* entity = FollowEntity(e.follow);
            if (!entity) { e.on = false; ++followStops; return; } // original returns
            for (int axis = 0; axis < 3; ++axis) origin[axis] = entity->origin[axis] + e.offset[axis];
        }
        if (!engine.GetLocalPlayer || !engine.GetLocalPlayer()) return; // Create's local-player gate
        auto* slot = pool.Allocate(true);
        if (!slot) return; // original returns when CSOParticle::Create fails
        slot->model = record.model;
        slot->particle = mp::Spawn(e, origin, record.model->numframes, now, random);
        slot->nextPvsCheck = now; // base init: +12 = now, +16 = 1
        slot->inPvs = true;
        ++emitted;
    }
}

void DrawMapParticles(const particles::Frustum& view, const particles::Vec3& camera, float gravity)
{
    if (busy || !engine.pTriAPI || !engine.pfnAngleVectors || !engine.GetLocalPlayer) return;
    Busy guard;
    frustum = view;
    cameraAngles = camera;
    svGravity = gravity;
    auto clock = [] { return float(engine.GetClientTime()); };
    if (!pool.SetEnvironment(gravity, camera, clock)) return;
    Host host{epoch};
    pool.Frame(host);
}

void ResetMapParticles()
{
    ++epoch;
    loadedLevel.clear();
    records.clear();
    pool.Clear();
}

void MapParticlesDiagnostics(std::ostream& out)
{
    out << ",\"mapParticles\":{\"emitters\":" << records.size() << ",\"active\":" << pool.ActiveCount()
        << ",\"emitted\":" << emitted << ",\"unsupported\":" << unsupported << ",\"badSprites\":" << badSprites
        << ",\"messages\":" << messages << ",\"rejected\":" << rejected << ",\"followStops\":" << followStops << '}';
}
}
