// SPDX-License-Identifier: GPL-3.0-or-later
// Compile as x86 C++20 with ReGameDLL's production include paths and defines.
// Link only ammo_enchant_effects_world.cpp and this driver. No server needed.
#include "precompiled.h"
#include "../../native/csol/scenario/custom/enchant_audio.hpp"
#include "../../native/csol/scenario/custom/enchant_stage_files.hpp"
#include "../../native/csol/server/ammo_enchant_effects.h"
#include "../../native/csol/server/ammo_enchant_effects_config.hpp"
#include "../../native/csol/server/ammo_enchant_effects_world.h"
#include "../../native/csol/server/scenario/core/game_rules_gate.h"
#include "../../native/csol/server/scenario/core/scenario_message_scope.h"
#include <goldcraft/precache_protocol.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>

namespace fx = csol::scenario::enchant::fx;
namespace world = fx::world;
namespace sheets = csol::scenario::enchant::stage_files;
using Event = world::Event;
enginefuncs_t g_engfuncs{};
bool g_bAllowedCSBot{};
globalvars_t globals{};
globalvars_t* gpGlobals = &globals;
static bool valid = true;
static fx::Config config;
static fx::Policy policy{&config};
fx::Policy fx::Host::Rules() { return policy; }
CSOLScenarioSdkScope::CSOLScenarioSdkScope() = default;
CSOLScenarioSdkScope::~CSOLScenarioSdkScope() = default;
bool CSOLScenarioSdkScope::Current() const { return valid; }

static int allocations{};
void* operator new(size_t bytes)
{
    ++allocations;
    if (auto* p = std::malloc(bytes ? bytes : 1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, size_t) noexcept { std::free(p); }
void* operator new[](size_t bytes) { return ::operator new(bytes); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete[](void* p, size_t) noexcept { std::free(p); }

namespace
{
#define CHECK(e) do { if (!(e)) { std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #e); std::exit(1); } } while (0)
const Vector source(-227.4f, 80, 2);
const Vector dest(200, -100.125f, 6);
int soundIndex = 555;
int modelIndex = 17;
constexpr int legacy = 6, sheetCount = 32, pieceCount = 5, total = legacy + sheetCount + pieceCount + 3;
const char* modelsByIndex[total]{};
int usage[total]{}, field{-1}, probes{}, extended{}, lastSheet{}, lastScale{}, lastRate{};
float lastCentre{}, lastAnchor{};
bool abortProbe{};
const char* missing{};
int CountSheet(int id) { return usage[legacy + id - 1]; }
int CountPiece(int index) { return usage[legacy + sheetCount + index]; }
int red{}, yellow{}, lastModel{}, lastPitch{};
int models{}, samples{}, lastVolume{}, lastSample{};
bool distinct{};
const char* samplePaths[30]{};
int soundBytes{}, beamWidth{}, beamEndZ{}, beamRgb{};
int departOnStart{};
float lastOrigin[3]{};
bool cold{}, inMessage{}, resetOnStart{}, cancelAtEnd{}, reenter{}, abortPrecache{};
int service{}, length{}, messages{}, tempCount{}, soundCount{}, types[256]{}, first{-1};
float pvs[3]{};
unsigned char wire[64]{};

void AddByte(int byte)
{
    CHECK(inMessage && length < int(sizeof(wire)) && byte >= 0 && byte <= 255);
    wire[length++] = static_cast<unsigned char>(byte);
}
void AddShort(int value)
{
    CHECK(inMessage && service == SVC_TEMPENTITY);
    if (goldcraft::precache::temp_model_field(wire[0], length))
    {
        CHECK(value >= modelIndex && value - modelIndex < models && value > 0);
        CHECK(field < 0);
        field = length;
        lastModel = value;
        ++usage[value - modelIndex];
        if (value >= 65535)
        {
            AddByte(255);
            AddByte(255);
            for (int i = 0; i < 4; ++i) AddByte((value >> (8 * i)) & 255);
            return;
        }
    }
    AddByte(value & 255);
    AddByte((value >> 8) & 255);
}
void Angle(float value)
{
    CHECK(std::isfinite(value) && value >= 0 && value < 360);
    AddByte(int(value * (256.f / 360.f)));
}
void Coord(float value)
{
    CHECK(std::isfinite(value) && std::abs(value) <= 4095.875f);
    const int encoded = int(value * 8);
    AddByte(encoded & 255);
    AddByte((encoded >> 8) & 255);
}
void Begin(int channel, int type, const float* origin, edict_t* edict)
{
    CHECK(csol::scenario::g_scenarioMessageOpen);
    CHECK(!inMessage && channel == MSG_PVS && (type == SVC_SOUND || type == SVC_TEMPENTITY));
    CHECK(!edict && origin);
    for (int i = 0; i < 3; ++i)
    {
        CHECK(std::isfinite(origin[i]) && std::abs(origin[i]) <= 4095.875f);
        pvs[i] = origin[i];
    }
    inMessage = true;
    service = type;
    length = 0;
    field = -1;
    if (departOnStart)
    {
        const int slot = departOnStart;
        departOnStart = 0;
        world::Depart(slot);
    }
    if (resetOnStart) { resetOnStart = false; world::Reset(); }
    if (reenter)
    {
        reenter = false;
        world::Emit(2, 3, Event::Hit, source, dest);
        CHECK(!world::TrySpend(2));
    }
}
int bit{};
unsigned Read(int count)
{
    CHECK(bit + count <= length * 8);
    unsigned value{};
    for (int i = 0; i < count; ++i, ++bit)
        value |= unsigned((wire[bit / 8] >> (bit % 8)) & 1) << i;
    return value;
}
void DecodeSound()
{
    bit = 0;
    const unsigned flags = Read(9);
    lastVolume = Read(8);
    CHECK((flags & ~4u) == 11 && lastVolume > 0);
    CHECK(Read(8) == 24); // 0.375 attenuation, no loop/stop flags
    CHECK(length <= 18);
    soundBytes = length;
    CHECK(Read(3) == CHAN_AUTO && Read(MAX_EDICT_BITS) == 0);
    unsigned index = Read(flags & 4 ? 16 : 8);
    if (index == 65535) index = Read(32);
    CHECK(index >= unsigned(soundIndex) && index - soundIndex < unsigned(distinct ? samples : 1));
    lastSample = int(index - soundIndex);
    const unsigned axes = Read(3);
    for (int i = 0; i < 3; ++i)
    {
        float value = 0;
        if (axes & (1U << i))
        {
            const bool integer = Read(1), fraction = Read(1);
            if (integer || fraction)
            {
                const bool negative = Read(1);
                if (integer) value += Read(12);
                if (fraction) value += Read(3) * .125f;
                if (negative) value = -value;
            }
        }
        CHECK(value == std::trunc(pvs[i]));
        lastOrigin[i] = pvs[i];
    }
    lastPitch = Read(8);
    CHECK(lastPitch > 0);
    CHECK((bit + 7) / 8 == length);
    while (bit < length * 8) CHECK(!Read(1));
}
void End()
{
    CHECK(csol::scenario::g_scenarioMessageOpen);
    CHECK(inMessage && length > 0);
    inMessage = false;
    ++messages;
    if (service == SVC_SOUND)
    {
        ++soundCount;
        DecodeSound();
    }
    else
    {
        ++tempCount;
        // Compare the true extended encoding before normalizing offsets for
        // the remaining standard GoldSrc fields. No packet has two models.
        CHECK((field >= 0) == (wire[0] != TE_DLIGHT));
        if (field >= 0)
        {
            const int prefix = wire[field] + (wire[field + 1] << 8);
            if (prefix == 65535)
            {
                CHECK(length >= field + 6);
                unsigned index = 0;
                for (int j = 0; j < 4; ++j) index |= unsigned(wire[field + 2 + j]) << (8 * j);
                CHECK(index == unsigned(lastModel));
                std::memmove(wire + field + 2, wire + field + 6, length - field - 6);
                length -= 4;
                ++extended;
            }
            else CHECK(prefix == lastModel);
        }
        if (first < 0) first = wire[0];
        ++types[wire[0]];
        switch (wire[0])
        {
        case TE_BEAMPOINTS: case TE_BEAMTORUS: case TE_BEAMCYLINDER:
            CHECK(length == 25 && wire[17] && wire[23] == 240);
            beamWidth = wire[18];
            beamRgb = (wire[20] << 16) | (wire[21] << 8) | wire[22];
            beamEndZ = short(wire[11] | (wire[12] << 8));
            break;
        case TE_BEAMENTS: CHECK(length == 17 && wire[9] && wire[15] == 240); break;
        case TE_EXPLOSION:
        {
            CHECK(field == 7 && length == 12 && wire[11] == 14);
            lastScale = wire[9];
            lastRate = wire[10];
            lastSheet = lastModel - modelIndex - legacy + 1;
            CHECK(lastSheet >= 1 && lastSheet <= 28);
            CHECK(lastScale > 0 && lastScale <= 14);
            CHECK(lastSheet == 24 ? (lastRate == 40 && lastScale == 7 && sheets::SpriteFrames[23] == 3)
                                  : (lastRate >= 17 && lastRate <= 28));
            lastAnchor = pvs[2];
            lastCentre = short(wire[5] | (wire[6] << 8)) * .125f + 10.f +
                4.f * sheets::SpriteFrames[lastSheet - 1] / lastRate;
            break;
        }
        case TE_SMOKE:
        {
            CHECK(field == 7 && length == 11 && wire[9] == 10 && wire[10] == 18);
            CHECK(lastModel - modelIndex == legacy + sheets::Smoke - 1);
            const float start = short(wire[5] | (wire[6] << 8)) * .125f + 20.f;
            CHECK(std::abs(start - (pvs[2] - 3.f)) < .126f);
            break;
        }
        case TE_MODEL:
            CHECK(field == 14 && length == 18 && wire[16] == 0 && wire[17] == 5);
            CHECK(wire[13] == 16 || wire[13] == 80 || wire[13] == 144 || wire[13] == 208);
            CHECK(std::strstr(modelsByIndex[lastModel - modelIndex], ".mdl"));
            break;
        case TE_SPRITE: CHECK(length == 11 && wire[9] && wire[10]); break;
        case TE_GLOWSPRITE: CHECK(length == 12 && wire[9] && wire[10]); break;
        case TE_SPRITETRAIL:
            CHECK(length == 20 && wire[15] == 2 && wire[16] == 3 && wire[18] == 2 && wire[19] == 21);
            break;
        case TE_BUBBLES: CHECK(length == 20 && wire[17] == 3); break;
        case TE_FIREFIELD: CHECK(length == 14 && wire[11] == 2 && wire[13] >= 3); break;
        case TE_DLIGHT: CHECK(length == 13 && wire[7] && wire[11]); break;
        default: CHECK(false);
        }
    }
    if (cancelAtEnd) { cancelAtEnd = false; valid = false; }
}
int FileSize(const char* path)
{
    CHECK(cold && path);
    ++probes;
    if (abortProbe) { abortProbe = false; world::Reset(); }
    return missing && !std::strcmp(path, missing) ? 0 : 4096;
}
int Model(const char* path)
{
    CHECK(cold && path && (std::strstr(path, ".spr") || std::strstr(path, ".mdl")));
    CHECK(models < total && (!missing || std::strcmp(path, missing)));
    modelsByIndex[models] = path;
    if (abortPrecache) { abortPrecache = false; world::Reset(); }
    const int index = modelIndex ? modelIndex + models : 0;
    if (!std::strcmp(path, "sprites/goldcraft/ench/e24.spr")) red = index;
    if (!std::strcmp(path, "sprites/yelflare1.spr")) yellow = index;
    ++models;
    return index;
}
int Sample(const char* path)
{
    CHECK(cold && path && std::strstr(path, ".wav"));
    CHECK(samples < 30);
    const int index = soundIndex + (distinct ? samples : 0);
    samplePaths[samples++] = path;
    return index;
}
void Clear()
{
    length = messages = tempCount = soundCount = 0;
    first = -1;
    for (auto& count : types) count = 0;
    for (auto& count : usage) count = 0;
    probes = extended = lastSheet = lastRate = lastScale = 0;
}
void Time(float seconds)
{
    globals.time = seconds;
    world::Frame();
}
void Map()
{
    Clear();
    policy = {&config};
    valid = true;
    cold = true;
    models = samples = 0;
    world::Precache();
    cold = false;
    Time(10);
}
void Fire(int slot, int id, Event event = Event::Hit)
{
    world::Emit(slot, id, event, source, dest, 42, 57, 140, 1.5f, 4, 1);
}
// Keep the packet-budget stress distinct from spatial voice merging.
void Spread(int slot, int id, Event event = Event::Hit)
{
    const Vector point = dest + Vector(float(slot * 96), 0, 0);
    world::Emit(slot, id, event, source, point, 42, 57, 140, 1.5f, 4, 1);
}
void Coverage()
{
    const Event events[]{
        Event::Hit, Event::Attach, Event::Hit, Event::Hit, Event::Attach, Event::Kill,
        Event::Charge, Event::ProcB, Event::Attach, Event::Attach, Event::Hit, Event::Kill,
        Event::Hit, Event::Attach, Event::Hit, Event::Hit, Event::Hit, Event::Hit,
        Event::Kill, Event::Hit, Event::Charge, Event::Hit, Event::Critical, Event::Attach};
    const int expected[]{
        TE_BEAMENTS, TE_EXPLOSION, TE_EXPLOSION, TE_EXPLOSION, TE_EXPLOSION,
        TE_EXPLOSION, TE_EXPLOSION, TE_BEAMPOINTS, TE_EXPLOSION, TE_EXPLOSION,
        TE_EXPLOSION, TE_EXPLOSION, TE_EXPLOSION, TE_EXPLOSION, TE_EXPLOSION,
        TE_BEAMPOINTS, TE_BEAMPOINTS, TE_BEAMPOINTS, TE_EXPLOSION,
        TE_BEAMPOINTS, TE_EXPLOSION, TE_BEAMPOINTS, TE_EXPLOSION, TE_EXPLOSION};
    for (int id = 1; id <= 24; ++id)
    {
        Map();
        CHECK(probes == total && models == total && samples == 30);
        CHECK(!std::strcmp(modelsByIndex[1], "sprites/smoke_ia.spr"));
        CHECK(!std::strcmp(modelsByIndex[total - 3], "sprites/smoke.spr"));
        CHECK(!std::strcmp(modelsByIndex[total - 2], "sprites/muzzleflash27.spr"));
        CHECK(!std::strcmp(modelsByIndex[total - 1], "sprites/goldcraft/ench/ef_laserfist_laserbeam.spr"));
        for (int i = 0; i < sheetCount; ++i)
        {
            char name[48];
            std::snprintf(name, sizeof(name), "sprites/goldcraft/ench/e%02d.spr", i + 1);
            CHECK(!std::strcmp(modelsByIndex[legacy + i], name));
        }
        for (int i = 0; i < pieceCount; ++i)
            CHECK(!std::strcmp(modelsByIndex[legacy + sheetCount + i], sheets::ModelPaths[i]));
        Fire(1, id, events[id - 1]);
        CHECK(CountSheet(id) == 1);
        constexpr int scales[]{7,7,7,10,8,7,5,7,7,12,8,7,5,7,8,5,5,7,8,1,1,8,10,7};
        CHECK(lastScale == scales[id - 1]);
        for (int i = 1; i <= sheetCount; ++i)
            if (i != id) CHECK(CountSheet(i) == int(id == 4 && i == sheets::Smoke));
        CHECK(first == expected[id - 1] && !inMessage);
        for (int i = 0; i < 10; ++i)
        {
            Time(15.f + i * 3);
            world::Emit(32, id, Event(i), source, dest, 55, 57, 196, 1.7f, 4, 2);
        }
    }
    Map();
    world::Emit(1, 1, Event::Hit, source, dest, MAX_EDICTS, 17);
    CHECK(first == TE_BEAMPOINTS); // no obsolete high attachment bits
    CHECK(soundCount == 1);
    Fire(2, 1, Event::ProcA);
    CHECK(soundCount == 2);
    Map();
    for (int link = 0; link < 4; ++link)
        world::Emit(1, 1, Event::Hit, source, dest, 30 + link, 31 + link, 0, 0, 4, 1);
    Fire(1, 1, Event::ProcA);
    world::FlushSounds();
    CHECK(types[TE_BEAMENTS] == 4 && types[TE_BEAMPOINTS] == 1);
    CHECK(CountSheet(1) == 1 && CountSheet(28) == 1 && tempCount == 7 && soundCount == 1);
    CHECK(lastSheet == 28 && lastAnchor == dest.z);
    CHECK(std::abs(lastCentre - (dest.z + 192.f * 1.3f * .30f)) < .126f);
    Map();
    Fire(1, 23, Event::Critical);
    Fire(1, 23, Event::ProcB);
    CHECK(types[TE_DLIGHT] == 1 && types[TE_BEAMTORUS] == 1 && soundCount == 1);
    for (int i : {1, 255, 256, 65534, 65535, 65536, 2147483647})
    {
        soundIndex = i;
        Map();
        for (const Vector& at : {Vector(0, 0, 0), Vector(-.125f, .33f, 6.2f),
            Vector(-4095.875f, -8192.f, 10000.f), Vector(1234, -3589, .0001f)})
        {
            Time(globals.time + 2);
            world::Emit(1, 12, Event::Kill, source, at);
            if (at.x < -4000 && i >= 65535) CHECK(soundBytes == 18);
        }
        CHECK(soundCount == 4 && tempCount == 8 && CountPiece(3) == 4);
    }
    soundIndex = modelIndex = 0;
    Map();
    Fire(1, 12);
    CHECK(!messages);
    soundIndex = 555;
    modelIndex = 17;
    Map();
    world::Emit(1, 24, Event::Attach, source, dest, 0, 57, 100, 2);
    world::FlushSounds();
    CHECK(lastModel == red && red != yellow && soundCount == 1);
    const int firstPitch = lastPitch;
    Time(10.3f);
    world::Emit(1, 24, Event::Critical, source, dest, 0, 57, 0, 1.7f);
    world::FlushSounds();
    CHECK(lastModel == yellow && soundCount == 2 && lastPitch > firstPitch);
    Time(10.7f);
    world::Emit(1, 24, Event::Pulse, source, dest, 0, 57, 0, 1.3f);
    world::FlushSounds();
    CHECK(lastModel == red && soundCount == 3);
    Map();
    Fire(1, 22, Event::Hit);
    Time(10.6f);
    Fire(1, 22, Event::Pulse);
    Time(11.2f);
    Fire(1, 22, Event::Pulse);
    CHECK(soundCount == 1 && types[TE_BEAMPOINTS] == 3);
    Map();
    Fire(1, 14, Event::Attach);
    CHECK(soundCount == 1 && types[TE_BEAMCYLINDER] == 1);
    for (int level = 1; level <= 4; ++level)
    {
        Time(10.f + level);
        world::Emit(1, 14, Event::Pulse, source, dest, 0, 57, 0, 0, level);
        CHECK(types[TE_GLOWSPRITE] == level - 1);
        CHECK(types[TE_BEAMCYLINDER] == 1 && soundCount == 1);
    }
}
void Audio()
{
    using csol::scenario::enchant::PreviewAudio;
    static_assert(!PreviewAudio(0).path && !PreviewAudio(-1).path && !PreviewAudio(27).path &&
        PreviewAudio(25).sample == 29 && PreviewAudio(26).sample == 29);
    static_assert(PreviewAudio(24).pitch == 100);
    // Derive the public names from the specification, not the implementation.
    // Crossing both wire-index cutoffs also catches model/sample mixups.
    struct Expected { Event event; int volume; bool atSource; };
    constexpr Expected cases[] = {
        {Event::Hit, 201}, {Event::Attach, 196}, {Event::Hit, 190}, {Event::Hit, 220},
        {Event::Attach, 185}, {Event::Kill, 178}, {Event::Kill, 170, true}, {Event::Hit, 178},
        {Event::Attach, 184}, {Event::Attach, 175}, {Event::Hit, 182}, {Event::Kill, 164},
        {Event::Hit, 163}, {Event::Attach, 170}, {Event::Hit, 210}, {Event::Hit, 173, true},
        {Event::Hit, 184, true}, {Event::Hit, 183, true}, {Event::Kill, 187}, {Event::Hit, 200, true},
        {Event::Charge, 176, true}, {Event::Charge, 207, true}, {Event::Critical, 198}, {Event::Attach, 149}
    };
    static_assert(sizeof(cases) / sizeof(*cases) == 24);
    distinct = true;
    for (int base : {250, 65530})
    {
        soundIndex = base;
        Map();
        CHECK(samples == 30 && models == total);
        for (int id = 1; id <= 30; ++id)
        {
            char name[40];
            std::snprintf(name, sizeof(name), "goldcraft/ench/e%02d.wav", id);
            CHECK(!std::strcmp(name, samplePaths[id - 1]));
            if (id > 24) continue;
            const auto& expected = cases[id - 1];
            const auto cue = PreviewAudio(id);
            CHECK(cue.path && !std::strcmp(cue.path, name));
            CHECK(cue.volume == expected.volume && cue.pitch == 100);
            Time(10.f + id * 2);
            world::Emit(1, id, expected.event, source, dest, 42, 57, 140, 2, 3, 0);
            world::FlushSounds();
            CHECK(soundCount == id && lastSample == id - 1);
            constexpr int gain[]{241,247,236,253,204,231,225,210,229,213,217,211,
                227,228,235,216,221,235,227,246,229,245,239,192};
            CHECK(lastVolume == gain[id - 1] && lastVolume > cue.volume && lastPitch == cue.pitch);
            const auto& origin = expected.atSource ? source : dest;
            for (int i = 0; i < 3; ++i) CHECK(lastOrigin[i] == origin[i]);
        }
        Time(61);
        Fire(1, 24, Event::End);
        CHECK(soundCount == 25 && lastSample == 24 && lastVolume == 250 && lastPitch == 100);
        Time(62);
        Fire(2, 5, Event::End);
        CHECK(soundCount == 26 && lastSample == 25 && lastVolume == 252 && lastPitch == 100);
        Time(63);
        Fire(3, 9, Event::ProcB);
        CHECK(soundCount == 27 && lastSample == 26 && lastVolume == 249 && lastPitch == 100);
        Time(64);
        Fire(4, 1, Event::ProcA);
        CHECK(soundCount == 28 && lastSample == 27 && lastVolume == 251 && lastPitch == 100);
        Time(65);
        Fire(1, 3, Event::Critical);
        CHECK(soundCount == 29 && lastSample == 28 && lastVolume == 253 && lastPitch == 100);
        CHECK(lastScale == 14 && lastSheet == 3 && lastOrigin[0] == dest.x);
        CHECK(beamRgb == 0x9dff36 && beamWidth == 24);
        CHECK(std::abs((beamEndZ * .125f - dest.z) * .3f - 140.f) < .05f);
        Time(66);
        const int visuals = tempCount;
        Fire(1, 25);
        Fire(1, 25, Event::ProcA);
        Time(66.3f);
        Fire(1, 25, Event::ProcA);
        CHECK(soundCount == 30 && lastSample == 29 && lastVolume == 228 && lastPitch == 100);
        CHECK(tempCount == visuals && lastOrigin[0] == source.x);
        Time(67);
        Fire(1, 26);
        Fire(1, 26, Event::ProcB);
        CHECK(soundCount == 31 && lastSample == 29 && lastVolume == 228 && lastPitch == 100);
        CHECK(tempCount == visuals && lastOrigin[0] == source.x);
    }
    distinct = false;
    soundIndex = 555;
    Map();
    Fire(1, 2);
    Fire(2, 3, Event::ProcB);
    Fire(3, 9, Event::Pulse);
    Fire(4, 5, Event::Pulse);
    Fire(5, 8, Event::Self);
    Fire(6, 9, Event::Kill);
    Fire(7, 10, Event::Pulse);
    Fire(8, 17, Event::ProcA);
    Fire(9, 17, Event::Pulse);
    Fire(10, 21);
    world::FlushSounds();
    CHECK(!soundCount);

    // A held trigger stays quiet across the visual cap and temporary
    // audio starvation. Replay or a backwards clock renews the stream.
    for (int id : {8, 17, 21})
    {
        const Event event = id == 21 ? Event::Charge : Event::Hit;
        Map();
        Fire(1, id, event);
        CHECK(soundCount == 1);
        for (int i = 1; i <= 50; ++i)
        {
            Time(10 + i * .1f);
            Fire(1, id, event);
        }
        CHECK(soundCount == 1);
        Fire(32, id, event);
        CHECK(soundCount == 2);
        Time(17);
        Fire(1, id, event);
        CHECK(soundCount == 3);
        Time(17.3f);
        world::Reset();
        world::Frame();
        Fire(1, id, event);
        CHECK(soundCount == 4);
        Time(2);
        Fire(1, id, event);
        CHECK(soundCount == 5);
    }
    Map();
    config.overclock.timeout = 2;
    Fire(1, 21, Event::Charge);
    Time(10.3f);
    Fire(1, 3);
    world::FlushSounds();
    Time(10.6f);
    Fire(1, 17);
    CHECK(soundCount == 3);
    Time(12);
    Fire(1, 21, Event::Charge);
    CHECK(soundCount == 3); // timeout uses a strict greater-than test
    Time(14.01f);
    Fire(1, 21, Event::Charge);
    CHECK(soundCount == 4);
    config.overclock.timeout = fx::Config{}.overclock.timeout;
    Map();
    Fire(1, 3);
    world::FlushSounds();
    Time(10.5f);
    for (int i = 2; i <= 5; ++i) Spread(i, 12);
    CHECK(world::TrySpend(1, 7) && soundCount == 5);
    Fire(1, 3);
    Time(11);
    Fire(1, 3);
    world::FlushSounds();
    CHECK(soundCount == 6); // one fresh wet hit after a saturated frame
    Time(11.7f);
    Fire(1, 3);
    world::FlushSounds();
    CHECK(soundCount == 7);
    std::puts("PASS 30 indexed PVS voices, 26 preview paths, volumes, pitches, origins and continuous streams.");
}
void Cadence()
{
    distinct = true;
    soundIndex = 65530;
    // Flush at the same boundary as the outer weapon scope. A hit from
    // the first pellet never obscures a rupture from the last pellet.
    Map();
    Fire(32, 3);
    CHECK(!soundCount);
    Fire(32, 3, Event::Critical);
    world::FlushSounds();
    CHECK(soundCount == 1 && lastSample == 28 && lastVolume == 253);
    for (int ms : {50, 58, 63, 75, 80, 90, 100, 103, 112, 120, 130, 160, 200, 330, 500})
    {
        Map();
        for (int n = 0; n < 40; ++n)
        {
            Time(10.f + (n * ms) * .001f);
            const bool blast = n % 5 == 4;
            const int before = soundCount, sheetsBefore = CountSheet(3);
            Fire(1, 3, blast ? Event::Critical : Event::Hit);
            world::FlushSounds();
            if (!blast) continue;
            CHECK(soundCount == before + 1 && lastSample == 28);
            CHECK(lastVolume >= 160 && (ms < 75 || ms > 130 || lastVolume >= 230));
            CHECK(CountSheet(3) == sheetsBefore + 1 && lastScale == 14);
        }
        // At 20 shots/s the initial splash takes one of eight packets.
        CHECK(types[TE_BEAMCYLINDER] >= (ms == 50 ? 7 : 8));
    }
    for (int reset = 0; reset < 4; ++reset)
    {
        Map();
        Fire(32, 3);
        world::FlushSounds();
        Time(10.02f);
        Fire(32, 3, Event::Critical);
        if (reset == 0) world::Depart(32);
        if (reset == 1) { world::Reset(); world::Frame(); }
        if (reset == 2) Time(1);
        if (reset == 3) { Time(10.08f); world::FlushSounds(); }
        CHECK(soundCount == 1);
        Time(10.082f);
        world::FlushSounds();
        CHECK(soundCount == (reset == 3 ? 2 : 1));
        if (reset == 3) CHECK(lastSample == 28 && lastVolume >= 230);
    }
    // Independent live targets with staggered two-second fuses. Count
    // the primary blast separately from optional flash/ring traffic.
    for (int spacing : {20, 35, 50})
    {
        Map();
        int next[12]{}, blasts = 0;
        bool yellowPulse[12]{};
        for (int tick = 0; tick < spacing * 12 + 220; ++tick)
        {
            Time(10.f + tick * .01f);
            const int before = soundCount;
            for (int n = 0; n < 12; ++n)
            {
                const int age = tick - spacing * n;
                if (age < 0 || age > 200) continue;
                const Vector at = dest + Vector(float(n % 3 * 64), float(n / 3 % 2 * 48), 0);
                if (!age)
                {
                    world::Emit(1, 24, Event::Attach, source, at, 0, 40 + n, 150, 2.f);
                    next[n] = 30;
                }
                else if (age == 200)
                    world::Emit(1, 24, Event::End, at, at, 0, 40 + n, 150);
                else if (age >= next[n])
                {
                    yellowPulse[n] = !yellowPulse[n];
                    world::Emit(1, 24, yellowPulse[n] ? Event::Critical : Event::Pulse,
                        at, at, 0, 40 + n, 0, .01f * (200 - age));
                    next[n] = age + std::clamp((200 - age + 3) / 4, 8, 45);
                }
            }
            world::FlushSounds();
            CHECK(soundCount <= before + 1);
            if (soundCount != before && lastSample == 24)
            {
                const int delay = tick - 200 - spacing * blasts;
                CHECK(delay >= 0 && delay <= 9 && lastVolume >= 120);
                ++blasts;
            }
        }
        CHECK(blasts == 12 && CountSheet(25) == 12);
    }
    distinct = false;
    soundIndex = 555;
    std::puts("PASS 15 acid cadences, grouped pellets, release cancellation and 36 staggered bombs.");
}
void Priority()
{
    distinct = true;
    soundIndex = 65530;
    Map();
    for (int i = 0; i <= 50; ++i)
    {
        Time(10.f + i * .1f);
        Fire(1, 3);
        world::FlushSounds();
    }
    CHECK(soundCount == 11 && lastSample == 2); // steady wet contact, not one per bullet
    Map();
    Fire(32, 3);
    world::FlushSounds();
    Time(10.02f);
    Fire(32, 3, Event::Critical);
    world::FlushSounds();
    CHECK(soundCount == 1 && lastSample == 2 && lastScale == 14);
    Time(10.081f);
    world::FlushSounds();
    CHECK(soundCount == 2 && lastSample == 28);
    Time(10.4f);
    Fire(32, 3, Event::ProcB);
    CHECK(soundCount == 2 && lastScale == 9 && types[TE_FIREFIELD] == 1);
    Map();
    Fire(32, 3);
    world::FlushSounds();
    Fire(32, 3, Event::Critical);
    world::Depart(32);
    Time(10.1f);
    world::FlushSounds();
    CHECK(soundCount == 1);
    Map();
    CHECK(world::TrySpend(1, 8));
    Fire(1, 3, Event::Critical);
    CHECK(soundCount == 1 && lastSample == 28 && !tempCount);
    Map();
    config.beam.width.third = 100;
    world::Emit(1, 22, Event::Hit, source, dest, 0, 42, 0, 0, 3);
    CHECK(beamWidth == 255 && beamRgb == 0x23ffda);
    config.beam.width = fx::Config{}.beam.width;
    // Multiple links can arrive before ProcA. Keep the first point if there
    // is no strike, otherwise use the primary cue and its own origin only.
    Map();
    Fire(1, 1);
    Fire(1, 1);
    CHECK(!soundCount);
    world::Emit(1, 1, Event::ProcA, dest, source, 0, 42, 140, 0, 4, 1);
    world::FlushSounds();
    CHECK(soundCount == 1 && lastSample == 27 && lastOrigin[0] == source.x);
    Map();
    Fire(32, 1);
    world::Emit(32, 1, Event::Hit, dest, source, 57, 42, 140, 2, 4, 1);
    world::FlushSounds();
    world::FlushSounds();
    CHECK(soundCount == 1 && lastSample == 0 && lastOrigin[0] == dest.x);
    Map();
    world::Emit(1, 9, Event::Attach, source, dest, 0, 42, 0, 2, 4, 2);
    Fire(1, 9, Event::ProcB);
    world::FlushSounds();
    CHECK(soundCount == 1 && lastSample == 26);
    Map();
    world::Emit(1, 9, Event::Attach, source, dest, 0, 42, 0, 2, 4, 2);
    world::FlushSounds();
    CHECK(soundCount == 1 && lastSample == 8);
    Map();
    Fire(1, 20);
    Fire(1, 20, Event::ProcA);
    world::FlushSounds();
    CHECK(soundCount == 1 && lastSample == 19 && lastOrigin[0] == dest.x);
    Map();
    Fire(1, 24, Event::Attach);
    Fire(1, 24, Event::End);
    Fire(1, 24, Event::Attach);
    world::FlushSounds();
    CHECK(soundCount == 1 && lastSample == 24);
    Map();
    Fire(1, 24, Event::Attach);
    world::FlushSounds();
    CHECK(soundCount == 1 && lastSample == 23);
    Time(10.02f);
    CHECK(world::TrySpend(1, 7));
    Fire(1, 24, Event::End);
    world::FlushSounds();
    Time(10.079f);
    world::FlushSounds();
    CHECK(soundCount == 1);
    Time(10.081f);
    world::FlushSounds();
    CHECK(soundCount == 2 && lastSample == 24);
    Map();
    world::Emit(1, 24, Event::Critical, source, dest, 0, 57, 0, .081f);
    Time(10.01f);
    world::FlushSounds();
    CHECK(!soundCount); // a late beep would collide with the explosion
    Fire(1, 24, Event::End);
    CHECK(soundCount == 1 && lastSample == 24);
    Map();
    for (int slot = 1; slot <= 32; ++slot) Spread(slot, 1);
    Fire(32, 1, Event::ProcA);
    CHECK(soundCount == 1 && lastSample == 27);
    world::FlushSounds();
    CHECK(soundCount == 4);
    Time(10.01f);
    world::FlushSounds();
    CHECK(soundCount == 4); // saturated fallbacks never build up a backlog

    for (int stop = 0; stop < 9; ++stop)
    {
        Map();
        Fire(1, 1);
        switch (stop)
        {
        case 0: world::Reset(); world::Frame(); break;
        case 1: Time(2); break;
        case 2: Time(10.1f); break;
        case 3: Time(std::numeric_limits<float>::infinity()); Time(10); break;
        case 4: world::Depart(1); break;
        case 5: valid = false; break;
        case 6: policy.perFrame = 0; break;
        case 7: policy.effects = nullptr; break;
        case 8: Map(); break;
        }
        world::FlushSounds();
        policy = {&config};
        valid = true;
        world::FlushSounds();
        CHECK(!soundCount);
    }
    Map();
    Fire(1, 1);
    Fire(32, 1);
    departOnStart = 32;
    world::FlushSounds();
    CHECK(soundCount == 1 && !inMessage);
    Map();
    departOnStart = 1;
    Fire(1, 1);
    world::FlushSounds();
    CHECK(!soundCount); // owner disappeared in the first visual callback
    Map();
    Fire(1, 1);
    Fire(32, 1);
    resetOnStart = true;
    world::FlushSounds();
    Time(10.02f);
    world::FlushSounds();
    CHECK(soundCount == 1 && !inMessage);
    Map();
    Fire(1, 1);
    {
        const csol::scenario::ScenarioMessageScope hostPacket;
        world::FlushSounds();
        CHECK(!soundCount);
    }
    world::FlushSounds();
    CHECK(soundCount == 1);
    distinct = false;
    soundIndex = 555;
    std::puts("PASS primary sounds, fuse gaps, cancellation, stale events, slot 32 and reentrant hooks.");
}
void Mix()
{
    distinct = true;
    soundIndex = 65530;
    const auto strike = [](int slot, float distance) {
        world::Emit(slot, 1, Event::ProcA, source, dest + Vector(distance, 0, 0));
    };
    Map();
    strike(1, 0);
    CHECK(soundCount == 1 && lastVolume == 251 && lastSample == 27);
    strike(2, 0);
    strike(3, 64);
    CHECK(soundCount == 1 && tempCount == 6);
    strike(4, 65);
    CHECK(soundCount == 2 && lastVolume == 76 && lastOrigin[0] == dest.x + 65);
    strike(5, 1600);
    CHECK(soundCount == 3 && lastVolume == 251);
    Fire(6, 24, Event::End);
    CHECK(soundCount == 4 && lastSample == 24);
    Map();
    strike(1, 0);
    Time(10.079f);
    strike(2, 0);
    CHECK(soundCount == 1);
    Time(10.081f);
    strike(3, 0);
    CHECK(soundCount == 2);
    strike(2, 320);
    CHECK(soundCount == 2); // already heard a merged strike, preserve the owner gate
    Time(10.41f);
    strike(4, 20);
    CHECK(soundCount == 3 && lastVolume == 152);
    Map();
    // Reference gains from the measured 30-sample peak table.
    constexpr int bolts[]{251, 76, 2, 0};
    for (int n = 0; n < 4; ++n)
    {
        strike(n + 1, float(n * 68));
        if (bolts[n]) CHECK(soundCount == n + 1 && lastVolume == bolts[n]);
        else CHECK(soundCount == n);
    }
    Map();
    constexpr int bursts[]{250, 76, 3, 0, 0, 0, 0, 0, 4, 0, 0, 0, 0, 0, 0, 0};
    int audible = 0;
    for (int n = 0; n < 16; ++n)
    {
        Time(10.f + .025f * float(n / 4));
        world::Emit(n + 1, 24, Event::End, source,
            dest + Vector(float(n % 4 * 68), float(n / 4 * 68), 0));
        if (bursts[n])
        {
            ++audible;
            CHECK(lastSample == 24 && lastVolume == bursts[n]);
        }
        CHECK(soundCount == audible); // zero-gain sounds consume no packet
    }
    strike(32, 1600);
    CHECK(soundCount == 5 && lastVolume == 251); // local pressure stays local
    Map();
    Fire(1, 5, Event::Attach);
    Fire(2, 5, Event::Attach);
    Spread(3, 5, Event::Attach);
    CHECK(soundCount == 2);
    Time(11.1f);
    strike(4, 0);
    CHECK(soundCount == 3 && lastVolume == 46); // e05 is still active at 1.1 s
    Map();
    Fire(1, 5, Event::Attach);
    Spread(3, 5, Event::Attach);
    Time(11.25f);
    strike(4, 0);
    CHECK(soundCount == 3 && lastVolume == 251);
    Map();
    Fire(32, 24, Event::Attach);
    world::FlushSounds();
    Time(10.01f);
    Fire(32, 24, Event::End);
    Time(10.09f);
    for (int i = 1; i <= 4; ++i) Spread(i, 1);
    world::FlushSounds();
    CHECK(soundCount == 4 && lastSample == 0 && lastOrigin[0] == dest.x + 192);
    CHECK(lastVolume == 5); // detonation took priority over more arcs at the same point
    // A short fuse never suppresses the primary explosion at minimum spacing.
    Map();
    for (int i = 0; i < 5; ++i)
    {
        Time(10.f + i * .081f);
        world::Emit(1, 24, Event::Critical, source, dest, 0, 57, 0, .405f - i * .081f);
        world::FlushSounds();
        CHECK(soundCount == i + 1 && lastSample == 23 && lastVolume == 192);
    }
    Time(10.405f);
    Fire(1, 24, Event::End);
    CHECK(soundCount == 6 && lastSample == 24 && lastVolume == 250);
    Map();
    Fire(1, 24, Event::Attach);
    world::FlushSounds();
    Time(10.1f);
    Fire(1, 24, Event::End);
    CHECK(soundCount == 2 && lastSample == 24 && lastVolume == 250);
    Map();
    Fire(1, 24, Event::Attach);
    world::FlushSounds();
    Time(10.01f);
    Fire(1, 24, Event::End);
    Time(10.09f);
    Fire(1, 12);
    world::FlushSounds();
    CHECK(soundCount == 2 && lastSample == 24);
    Map();
    strike(1, 0);
    world::Reset();
    Time(10.01f);
    strike(2, 0);
    CHECK(soundCount == 2 && lastVolume == 251); // no spatial merge across replay
    distinct = false;
    soundIndex = 555;
    std::puts("PASS isolated gain, spatial merging, independent origins, 4x4 burst, time and reset boundaries.");
}
void Limits()
{
    Map();
    for (int i = 0; i < 12; ++i) Fire(1, 3);
    world::FlushSounds();
    CHECK(tempCount == 1 && CountSheet(3) == 1);
    for (int i = 0; i < 7; ++i) Fire(1, 19, Event::Kill);
    CHECK(tempCount == 8 && soundCount == 1 && !world::TrySpend(1, 1));
    Time(10.99f);
    Fire(1, 3);
    world::FlushSounds();
    CHECK(tempCount == 8 && soundCount == 2); // audio remains independent of the full TE window
    Time(11);
    CHECK(world::TrySpend(1, 6) && !world::TrySpend(1, 3));
    CHECK(world::TrySpend(1, 2));
    CHECK(!world::TrySpend(0) && !world::TrySpend(33) && !world::TrySpend(2, -1));
    CHECK(!world::TrySpend(2, 0) && !world::TrySpend(2, 2147483647));
    for (int i = 2; i <= 32; ++i)
    {
        globals.time += .17f; // simulated weapon command time
        Spread(i, 3);
    }
    world::FlushSounds();
    CHECK(tempCount == 16 && soundCount == 6 && !world::TrySpend(32));
    Time(11); // no double renewal in one frame
    CHECK(!world::TrySpend(32));
    Time(11.01f);
    CHECK(world::TrySpend(32));
    policy.perFrame = 3;
    policy.perSecond = 2;
    CHECK(world::TrySpend(32) && !world::TrySpend(32));
    CHECK(!world::TrySpend(31, 2) && world::TrySpend(31));
    Time(13);
    policy.perFrame = 0;
    Fire(2, 11);
    CHECK(tempCount == 16);
    policy.perFrame = 16;
    policy.perSecond = 0;
    Fire(2, 12);
    CHECK(tempCount == 16 && soundCount == 6);
    policy.perSecond = 8;
    policy.effects = nullptr;
    Fire(1, 4);
    CHECK(tempCount == 16 && soundCount == 6 && !world::TrySpend(1));
    Map();
    CHECK(world::TrySpend(1, 5));
    Fire(1, 4);
    CHECK(types[TE_EXPLOSION] == 1 && !types[TE_SMOKE] && soundCount == 1);
    Map();
    Fire(1, 4, Event::ProcA);
    CHECK(types[TE_EXPLOSION] == 1 && !types[TE_MODEL] && !types[TE_SMOKE]);
    Map();
    for (int i = 1; i <= 5; ++i) Fire(i, 9);
    CHECK(types[TE_DLIGHT] == 4 && types[TE_EXPLOSION] == 5);
    Time(10.49f);
    Fire(6, 9);
    CHECK(types[TE_DLIGHT] == 4);
    Time(10.51f);
    policy.lights = 1;
    Fire(7, 9);
    Fire(8, 9);
    CHECK(types[TE_DLIGHT] == 5);
    world::Reset();
    Fire(9, 9);
    CHECK(types[TE_DLIGHT] == 5 && types[TE_EXPLOSION] == 8);
    Time(10.52f);
    Fire(9, 9);
    CHECK(types[TE_DLIGHT] == 5 && types[TE_EXPLOSION] == 9);
    policy.lights = 0;
    Time(14);
    Fire(10, 9);
    CHECK(types[TE_DLIGHT] == 5);
    Map();
    for (int i = 1; i <= 12; ++i) Spread(i, 12);
    CHECK(soundCount == 4);
    for (int i = 0; i < 4; ++i)
    {
        Time(10.01f + i * .01f);
        for (int j = 1; j <= 4; ++j) Spread(j + i * 4 + 4, 12);
    }
    CHECK(soundCount == 16);
}
void NativeMedia()
{
    struct Trigger { int id; Event event; int sheet; int piece; };
    constexpr Trigger cases[]{
        {2, Event::Kill, 2, 0}, {4, Event::Hit, 4, 4}, {6, Event::Kill, 6, 2},
        {12, Event::Kill, 12, 3}, {15, Event::Critical, 15, 4},
        {16, Event::Hit, 16, 1}, {18, Event::Hit, 18, 1},
        {24, Event::End, 25, -1}, {5, Event::End, 26, -1},
        {9, Event::ProcB, 27, -1}, {1, Event::ProcA, 28, -1}
    };
    for (int base : {17, 65535 - legacy - 1, 65535 - legacy, 65536, 2147483647 - total + 1})
    {
        modelIndex = base;
        Map();
        for (const auto& t : cases)
        {
            Time(globals.time + 1.1f);
            Clear();
            Fire(1, t.id, t.event);
            CHECK(lastSheet == t.sheet && CountSheet(t.sheet) == 1);
            CHECK(types[TE_MODEL] == int(t.piece >= 0));
            CHECK(types[TE_SMOKE] == int(t.id == 4));
            if (t.piece >= 0) CHECK(CountPiece(t.piece) == 1);
            if (base >= 65535) CHECK(extended == tempCount);
            if (base == 17) CHECK(!extended);
        }
        Clear();
        Time(globals.time + 2);
        Fire(1, 1);
        CHECK(extended == int(base >= 65535) + int(base + legacy >= 65535));
    }
    modelIndex = 17;
    Map();
    for (int i = 0; i < 5; ++i) Fire(1, 18);
    CHECK(types[TE_BEAMPOINTS] == 5 && CountSheet(18) == 1 && CountPiece(1) == 1 && tempCount == 7);
    Map();
    for (int i = 0; i < 32; ++i) Fire(1, 21, Event::Charge);
    CHECK(CountSheet(21) == 1 && types[TE_BEAMPOINTS] == 1 && soundCount == 1);
    Map();
    for (int i = 1; i <= 32; ++i) Fire(i, 7, Event::Kill);
    CHECK(types[TE_SPRITETRAIL] == 4);
    Time(10.99f);
    Fire(32, 7, Event::Kill);
    CHECK(types[TE_SPRITETRAIL] == 4);
    Time(11);
    Fire(31, 7, Event::Kill);
    CHECK(types[TE_SPRITETRAIL] == 5);

    // The underlying anchor is used for PVS even when the wire origin is
    // vertically adjusted for native drift and for a bottom-weighted sheet.
    Map();
    for (int id : {2, 9, 10})
    {
        Clear();
        world::Emit(id, id, Event::Attach, source, dest, 0, 57, 90, .01f);
        const float offset = id == 2 ? .21f : id == 9 ? .25f : .15f;
        CHECK(lastSheet == id && lastAnchor == dest.z);
        CHECK(std::abs(lastCentre - (dest.z + offset * 128 * lastScale * .1f)) < .126f);
        if (id == 2) CHECK(types[TE_FIREFIELD] == 1);
        if (id == 9) CHECK(lastRate == 17 && types[TE_DLIGHT] == 1);
        if (id == 10) CHECK(lastRate == 20 && types[TE_BUBBLES] == 1);
    }
    Map();
    for (int id : {5, 9, 10})
    {
        world::Emit(id, id, Event::Pulse, dest, dest, 0, 0, 150, .45f);
        CHECK(lastSheet == id && sheets::SpriteFrames[id - 1] * 2 == lastRate);
    }
    Map();
    Fire(1, 8, Event::Self);
    CHECK(!messages);
    Fire(1, 8);
    CHECK(CountSheet(8) == 1);
    world::Depart(1);
    Fire(1, 8);
    CHECK(CountSheet(8) == 2); // a replacement connection has a new visual stream
    Map();
    Fire(1, 24, Event::Attach);
    Fire(1, 24, Event::Critical);
    CHECK(types[TE_SPRITE] == 1 && types[TE_EXPLOSION] == 1 && !types[TE_GLOWSPRITE]);
    CHECK(CountSheet(24) == 1 && lastModel == yellow && tempCount == 2);
    // Even a full client-visible group budget cannot consume a primary hit.
    // A same-map replay retains groups. Clock rollback and a new map clear them.
    Map();
    for (int batch = 0; batch < 2; ++batch)
    {
        Time(10.f + batch * .02f);
        for (int n = 1; n <= 8; ++n) Fire(n + 8 * batch, 2, Event::Attach);
    }
    CHECK(types[TE_FIREFIELD] == 16 && CountSheet(2) == 16);
    world::Reset();
    Time(10.04f);
    Fire(30, 10, Event::Pulse);
    CHECK(!types[TE_BUBBLES] && CountSheet(10) == 1);
    Time(11.99f);
    Fire(29, 2, Event::Attach);
    CHECK(types[TE_FIREFIELD] == 16 && CountSheet(2) == 17);
    Time(12.01f);
    Fire(30, 10, Event::Pulse);
    CHECK(types[TE_BUBBLES] == 1 && CountSheet(10) == 2);
    Time(2);
    Fire(31, 2, Event::Attach);
    CHECK(types[TE_FIREFIELD] == 17);
    Map();
    for (int batch = 0; batch < 2; ++batch)
    {
        Time(10.f + batch * .02f);
        for (int n = 1; n <= 8; ++n) Fire(n + 8 * batch, 10, Event::Pulse);
    }
    Time(10.49f);
    Fire(31, 10, Event::Pulse);
    CHECK(types[TE_BUBBLES] == 16 && CountSheet(10) == 17);
    Time(10.501f);
    Fire(32, 10, Event::Pulse);
    CHECK(types[TE_BUBBLES] == 17 && CountSheet(10) == 18);
    std::puts("PASS 32 sheets, five silent physics models, extended wire IDs, anchors and bounded bursts.");
}
void Finishers()
{
    // Two targets pulled per tick should not consume the final shockwave.
    for (int tenths : {12, 18, 22})
    {
        Map();
        world::Emit(1, 5, Event::Attach, dest, dest, 0, 0, 150, tenths * .1f);
        for (int tick = 1; tick < tenths; ++tick)
        {
            Time(10 + tick * .1f);
            if (!(tick % 5))
                world::Emit(1, 5, Event::Pulse, dest, dest, 0, 0, 150, (tenths - tick) * .1f);
            for (int entity : {51, 52})
                world::Emit(1, 5, Event::Pulse, source, dest, entity, 0, 150, (tenths - tick) * .1f);
        }
        Time(10 + tenths * .1f);
        const int before = tempCount;
        Fire(1, 5, Event::End);
        CHECK(tempCount == before + 2 && types[TE_BEAMCYLINDER] == 1 && soundCount == 2);
    }
    // Accelerating beeps reach eight events in the final second. The blast
    // must still fit both the temporary-entity and per-owner audio limits.
    Map();
    world::Emit(1, 24, Event::Attach, source, dest, 0, 57, 150, 2);
    world::FlushSounds();
    bool isYellow = false;
    for (float elapsed = .3f; elapsed < 2; elapsed += std::clamp((2 - elapsed) * .25f, .08f, .45f))
    {
        Time(10 + elapsed);
        isYellow = !isYellow;
        world::Emit(1, 24, isYellow ? Event::Critical : Event::Pulse, source, dest, 0, 57, 0, 2 - elapsed);
        world::FlushSounds();
    }
    Time(12);
    const int beeps = soundCount;
    Fire(1, 24, Event::End);
    CHECK(CountSheet(24) >= 2 && types[TE_SPRITE] >= 2 && lastScale == 11);
    CHECK(types[TE_EXPLOSION] == CountSheet(24) + 1 && CountSheet(25) == 1 && lastSheet == 25);
    CHECK(types[TE_BEAMCYLINDER] == 1 && soundCount == beeps + 1);
}
void Lifecycle()
{
    Map();
    {
        const csol::scenario::ScenarioMessageScope hostPacket;
        Fire(1, 4);
        CHECK(!world::TrySpend(1, 3) && !messages);
    }
    CHECK(!csol::scenario::g_scenarioMessageOpen);
    world::Emit(1, 4, Event::Hit, source, {0, 0, std::numeric_limits<float>::quiet_NaN()});
    Fire(1, 27);
    Fire(33, 4);
    CHECK(!messages);
    resetOnStart = true;
    Fire(1, 4);
    CHECK(messages == 1 && !inMessage && !csol::scenario::g_scenarioMessageOpen);
    Fire(1, 4);
    CHECK(messages == 1);
    Time(11);
    reenter = true;
    Fire(1, 4);
    CHECK(messages == 5 && !inMessage && types[TE_SMOKE] == 1);
    cancelAtEnd = true;
    Fire(1, 4);
    CHECK(messages == 6);
    Fire(1, 4);
    CHECK(messages == 6);
    CHECK(!world::TrySpend(1));
    valid = true;
    Time(std::numeric_limits<float>::infinity());
    CHECK(!world::TrySpend(1));
    g_engfuncs.pfnWriteCoord = nullptr;
    Map();
    Fire(1, 12);
    CHECK(!messages && !models && !samples);
    g_engfuncs.pfnWriteCoord = Coord;
    abortPrecache = true;
    Map();
    Fire(1, 12);
    CHECK(!messages && models == 1 && samples == 0);
    abortProbe = true;
    Map();
    Fire(1, 12);
    CHECK(!messages && probes == 1 && !models && !samples);
    missing = sheets::SpritePaths[sheets::Smoke - 1];
    Map();
    Fire(1, 4);
    CHECK(models == total - 1 && soundCount == 1 && types[TE_EXPLOSION] == 1 &&
          types[TE_MODEL] == 1 && !types[TE_SMOKE]);
    missing = "sprites/goldcraft/ench/e12.spr";
    Map();
    Fire(1, 12);
    CHECK(models == total - 1 && soundCount == 1 && !types[TE_EXPLOSION] && types[TE_MODEL] == 1);
    missing = "models/goldcraft/ench/coin.mdl";
    Map();
    Fire(1, 12);
    CHECK(models == total - 1 && soundCount == 1 && CountSheet(12) == 1 && !types[TE_MODEL]);
    missing = nullptr;
    g_engfuncs.pfnWriteAngle = nullptr;
    Map();
    Fire(1, 12);
    CHECK(CountSheet(12) == 1 && !types[TE_MODEL] && soundCount == 1);
    g_engfuncs.pfnWriteAngle = Angle;
    g_engfuncs.pfnGetFileSize = nullptr;
    Map();
    Fire(1, 12);
    CHECK(!models && !tempCount && soundCount == 1);
    g_engfuncs.pfnGetFileSize = FileSize;
}
void Stress()
{
    using Clock = std::chrono::steady_clock;
    constexpr int frames = 6000, iterations = 32 * 8;
    static double us[frames];
    Map();
    const int oldAlloc = allocations;
    for (int i = 0; i < frames; ++i)
    {
        const int start = tempCount;
        const auto before = Clock::now();
        Time(10.f + float(i) * .01f);
        for (int j = 0; j < iterations; ++j)
        {
            constexpr int ids[]{1, 4, 5, 9};
            Fire(1 + j % 32, ids[(i + j) % 4], Event::Pulse);
        }
        us[i] = std::chrono::duration<double, std::micro>(Clock::now() - before).count();
        CHECK(tempCount - start <= 16 && !inMessage);
    }
    CHECK(allocations == oldAlloc);
    CHECK(tempCount > 10000 && tempCount <= 32 * 8 * 60 && soundCount <= 16 * 60);
    std::sort(us, us + frames);
    std::printf("PASS 26 ids, PVS packets, indexed audio, cancellation, 8/16/4 limits.\n");
    std::printf("Synthetic 60s, %d 32-slot frames, %d emits, %d TE, %d sound, "
        "0 operator new calls, us/frame median=%.3f p95=%.3f p99=%.3f.\n",
        frames, frames * iterations, tempCount, soundCount, us[frames/2], us[frames*95/100], us[frames*99/100]);
}
}

int main()
{
    g_engfuncs.pfnMessageBegin = Begin;
    g_engfuncs.pfnMessageEnd = End;
    g_engfuncs.pfnWriteByte = AddByte;
    g_engfuncs.pfnWriteShort = AddShort;
    g_engfuncs.pfnWriteCoord = Coord;
    g_engfuncs.pfnGetFileSize = FileSize;
    g_engfuncs.pfnWriteAngle = Angle;
    g_engfuncs.pfnPrecacheModel = Model;
    g_engfuncs.pfnPrecacheSound = Sample;
    Coverage();
    Audio();
    Priority();
    Cadence();
    Mix();
    Limits();
    NativeMedia();
    Finishers();
    Lifecycle();
    Stress();
    return 0;
}
