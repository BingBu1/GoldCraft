// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "ammo_enchant_effects.h"
#include "ammo_enchant_effects_config.hpp"
#include "ammo_enchant_effects_world.h"
#include "scenario/core/game_rules_gate.h"
#include "scenario/core/scenario_message_scope.h"
#include "../scenario/custom/enchant_audio.hpp"
#include "../scenario/custom/ammo_enchant.hpp"
#include "../scenario/custom/enchant_stage_files.hpp"
#include "../scenario/monsters/frozen_smoke.hpp"
#include <goldcraft/precache_protocol.hpp>
#include <bit>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <string_view>

namespace csol::scenario::enchant::fx::world
{
namespace
{
using Effect = EffectId;

// The combat client and preview share 32 IDSP sheets and five static models.
// Keep only the original textures used by native beams, fog, trails and glows.
enum Sprite { Laser, Frost, Acid, Mist, Blood, Yellow };
constexpr const char* Sprites[] = {
    "sprites/laserbeam.spr", frozen_smoke::SmokeSprite, "sprites/cnt1.spr",
    "sprites/ef_smoke_poison.spr", "sprites/laserdot.spr", "sprites/yelflare1.spr"
};
enum Fragment { Ice, Fleck, Brass, Coin, Stone };
// Sheet numbers 1..24 match EffectId. The next four are follow-up events.
// 31 is index-alpha smoke. The other three helpers are for the preview.
enum FollowUp { BombBlast = 25, Collapse, Ignite, Thunder };
static_assert(int(Effect::DeathRayRound) == audio::LastId && int(Effect::Bomb) + 1 == BombBlast);
static_assert(std::size(stage_files::SpritePaths) == 32 && std::size(stage_files::ModelPaths) == 5);
static_assert(std::size(stage_files::SpriteFrames) == std::size(stage_files::SpritePaths));
static_assert(std::size(stage_files::SpriteHeights) == std::size(stage_files::SpritePaths));
using stage_files::FuseRate;
static_assert(stage_files::SpriteFrames[int(Effect::Bomb) - 1] * 1000 <= 80 * FuseRate);
struct Media
{
    int sprites[std::size(Sprites)]{}, sounds[audio::SampleCount]{};
    int sheets[std::size(stage_files::SpritePaths)]{}, pieces[std::size(stage_files::ModelPaths)]{};
    bool ready{};
} media;

// Check the Nth most recent timestamp in O(1), even after lowering a limit.
// A multi-packet reservation either fits in both budgets or changes neither.
template<int Capacity>
struct Window
{
    static_assert((Capacity & (Capacity - 1)) == 0);
    float stamps[Capacity]{};
    int next{}, size{};

    bool Fits(float now, int limit, int count) const noexcept
    {
        if (count < 1 || count > limit || limit > Capacity) return false;
        const int recent = limit - count + 1;
        return size < recent || now - stamps[(next + Capacity - recent) & (Capacity - 1)] >= 1.f;
    }
    void Add(float now, int count = 1) noexcept
    {
        for (int i = 0; i < count; ++i)
        {
            stamps[next] = now;
            next = (next + 1) & (Capacity - 1);
            if (size < Capacity) ++size;
        }
    }
};

// Continuous cues use a separate gate from the per-owner sound budget.
// Ordinary acid hits can recur, but a full stack has its own event.
struct Streams
{
    float acid{}, fuse{}, pact{}, pierce{}, overclock{};

    bool Start(Effect id, float now, float timeout)
    {
        if (id == Effect::Acid)
        {
            if (now < acid) return false;
            acid = now + .5f;
            return true;
        }
        float& until = id == Effect::Pact ? pact : id == Effect::Pierce ? pierce : overclock;
        const bool start = until == 0 || now > until;
        until = now + (id == Effect::Overclock ? timeout : .60f);
        return start;
    }
};

// One copied point per owner. Never retain an edict, SDK object or policy.
// Work is proportional to the pending bit count, including a zero-work idle path.
struct PendingSound
{
    Vector origin;
    audio::Cue cue;
    float gap, expires;
};

constexpr std::uint32_t OwnerBit(int slot) { return std::uint32_t{1} << (slot - 1); }

// Upper 8x true-peak envelopes of e01..e30, rounded up in 1/255 units.
// Each column bounds the tail after 0, 20, 40, 80, 160, 320 or 640 ms.
// Include pitch resampling in the e24 bound. Re-measure if the WAVs change.
constexpr unsigned char Peaks[][7] = {
    {174, 174, 171, 168, 163, 152,   1},  // e01
    {174, 147, 147, 147, 132, 132,   2},  // e02
    {174, 140, 140,  66,  36,   3,   3},  // e03
    {174, 174, 174, 174, 159,  66,  18},  // e04
    {174, 174, 174, 174, 174, 174, 162},  // e05
    {174, 157, 157, 157, 110,  17,   1},  // e06
    {174, 174, 174, 174, 174, 117,  20},  // e07
    {174, 174, 169, 169, 142,  19,   1},  // e08
    {174, 174, 174, 174, 174, 174,  15},  // e09
    {174, 174, 174, 174, 174, 153,  78},  // e10
    {174, 173, 165, 158, 146,  91,  11},  // e11
    {174, 154, 143, 143, 136,  88,   2},  // e12
    {174, 174, 137, 129,  95,  58,   1},  // e13
    {174, 174, 174, 150,  59,   3,   2},  // e14
    {174, 174, 174, 167, 152,  90,  20},  // e15
    {174, 153, 139, 139,  94,  47,   1},  // e16
    {174, 166, 166, 151, 103,   8,   1},  // e17
    {174, 154, 154, 108,  71,  14,   1},  // e18
    {174, 173, 173, 156, 113,  43,   1},  // e19
    {174, 165, 165, 132, 132,  53,   1},  // e20
    {174, 174, 174, 174, 171,  67,   1},  // e21
    {174, 162, 162, 146, 131,  74,  13},  // e22
    {174, 174, 168, 140, 138, 100,  30},  // e23
    {200, 188,  83,  10,  10,   2,   2},  // e24
    {174, 174, 172, 155,  72,  29,   9},  // e25
    {174, 174, 173, 136, 119,  87,   3},  // e26
    {175, 175, 175, 175, 169,  73,  17},  // e27
    {174, 174, 174, 126, 126,  76,  21},  // e28
    {174, 168, 167, 166,  80,  45,  12},  // e29
    {175, 163, 163, 138,  85,   4,   4},  // e30
};
static_assert(sizeof(Peaks) / sizeof(*Peaks) == audio::SampleCount);

// Combat is mixed against gunfire. Keep the separate, unmasked catalogue
// gain in audio::Cue. A short contact sits below either detonation.
constexpr unsigned char CombatGain[] = {
    241, 247, 236, 253, 204, 231, 225, 210, 229, 213,
    217, 211, 227, 228, 235, 216, 221, 235, 227, 246,
    229, 245, 239, 192, 250, 252, 249, 251, 253, 228
};
constexpr int MixKnee = 45056;
static_assert(std::size(CombatGain) == audio::SampleCount);
static_assert([] {
    for (int i = 0; i < audio::SampleCount; ++i)
        if (CombatGain[i] * Peaks[i][0] > MixKnee) return false;
    return true;
}());

constexpr bool Finisher(audio::Sample id)
{
    return id == audio::BombBlast || id == audio::AcidBlast;
}

struct Voice
{
    Vector origin;
    float stamp;
    audio::Sample sample;
    unsigned char volume;
};

struct Budget
{
    // At most two 16-packet windows overlap the 1.25 s tail of e05.
    Voice history[32]{};
    int head{}, used{};
    PendingSound voices[33]{};
    std::uint32_t pending{}, urgent{}, contacts{}, connection[33]{};
    Streams streams[33]{};
    Window<8> player[33]{};
    Window<16> audio{};
    float nextSound[33]{}, nextSpark[33]{}, nextPull[33]{}, lights[4]{};
    // Independent of audio. Multiple pellets can still draw their individual
    // paths without repeating the same impact animation on every endpoint.
    float nextImpact[33][audio::LastId]{};
    Window<4> trails{};
    float groupEnd[16]{};
    int packets{}, sounds{};
    float now{};
    bool live{};

    bool Fits(int slot, const Policy& policy, int count) const noexcept
    {
        return live && policy.effects && slot >= 1 && slot <= 32 &&
            count >= 1 && count <= 8 && packets + count <= policy.perFrame &&
            packets + count <= 16 && player[slot].Fits(now, policy.perSecond, count);
    }
    bool CanPlay(int slot) const noexcept
    {
        return sounds < 4 && now >= nextSound[slot] && audio.Fits(now, 16, 1);
    }
    bool Spend(int slot, const Policy& policy, int count) noexcept
    {
        if (!Fits(slot, policy, count)) return false;
        packets += count;
        player[slot].Add(now, count);
        return true;
    }
    int FreeLight(int limit) const noexcept
    {
        int active = 0, available = -1;
        for (int i = 0; i < 4; ++i)
        {
            if (lights[i] > now) ++active;
            else available = i;
        }
        return active < limit ? available : -1;
    }
} budget;

std::uint64_t epoch{};

bool Finite(const Vector& v)
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}
float Wire(float f)
{
    // GoldSrc WRITE_COORD is signed, in eighths of a unit. Long rays can
    // terminate beyond the world. Never fold one across the map by wrapping.
    return f > 4095.875f ? 4095.875f : f < -4095.875f ? -4095.875f : f;
}
Vector Point(const Vector& v) { return {Wire(v.x), Wire(v.y), Wire(v.z)}; }
void Position(const Vector& p)
{
    WRITE_COORD(Wire(p.x));
    WRITE_COORD(Wire(p.y));
    WRITE_COORD(Wire(p.z));
}
void Color(unsigned rgb)
{
    WRITE_BYTE(rgb >> 16);
    WRITE_BYTE((rgb >> 8) & 255);
    WRITE_BYTE(rgb & 255);
}

// SV_BuildSoundMsg normally does a name lookup followed by PAS multicast.
// Encode its indexed, single-play CHAN_AUTO variant directly for MSG_PVS.
// No static sound channels, custom client messages or per-shot path strings.
// Maximum 9+8+8+3+11+48+3+3*15+8 = 143 bits. Padding is always zero.
struct SoundBits
{
    std::uint8_t bytes[18]{};
    int bits{};

    void Put(unsigned value, int count)
    {
        while (count > 0)
        {
            const int offset = bits & 7;
            const int take = count < 8 - offset ? count : 8 - offset;
            bytes[bits >> 3] |= std::uint8_t((value & ((1u << take) - 1)) << offset);
            value >>= take;
            count -= take;
            bits += take;
        }
    }
    void Encode(int index, const Vector& origin, int volume, int pitch)
    {
        static_assert(MAX_EDICT_BITS == 11 && CHAN_AUTO == 0);
        const bool large = index > 255;
        Put(1 | 2 | 8 | (large ? 4 : 0), 9); // volume, attenuation, pitch, optional large index
        Put(volume, 8);
        Put(24, 8); // 0.375 * 64, still spatial and restricted to the impact PVS
        Put(CHAN_AUTO, 3);
        Put(0, MAX_EDICT_BITS); // static world origin for this one-shot sound
        if (unsigned(index) >= goldcraft::precache::media_escape)
        {
            Put(goldcraft::precache::media_escape, 16);
            Put(index, 32);
        }
        else Put(index, large ? 16 : 8);
        const float axes[]{origin.x, origin.y, origin.z};
        for (float f : axes) Put(std::fabs(f) >= .125f, 1);
        for (float f : axes)
        {
            if (std::fabs(f) < .125f) continue;
            // Match ReHLDS MSG_WriteBitCoord: truncate before multiplying by 8.
            const int integer = int(std::fabs(f));
            Put(integer != 0, 1);
            Put(0, 1); // fractional part absent
            if (integer)
            {
                Put(f < 0, 1);
                Put(integer, 12);
            }
        }
        Put(pitch, 8);
    }
};

struct Display
{
    const CSOLScenarioSdkScope& sdk;
    const Policy& policy;
    std::uint64_t token;
    int slot;
    Vector from, to;

    std::uint32_t owner = budget.connection[slot];

    bool Current() const
    {
        return epoch == token && budget.live && owner == budget.connection[slot] && sdk.Current();
    }

    // Leave room in this owner's sliding window for the final ring and flash.
    // Do not reserve future frame capacity or block deliberately low limits.
    bool CanRefresh() const
    {
        return policy.perSecond < 3 || budget.player[slot].Fits(budget.now, policy.perSecond, 3);
    }

    bool Accent(int id, float gap) const
    {
        auto& next = budget.nextImpact[slot][id - 1];
        if (budget.now < next || !Current() || !budget.Fits(slot, policy, 1)) return false;
        next = budget.now + gap;
        return true;
    }

    template<typename Write>
    void Temp(int type, const Vector& origin, Write write) const
    {
        if (!Current() || !budget.Spend(slot, policy, 1)) return;
        const Vector center = Point(origin);
        MESSAGE_BEGIN(MSG_PVS, SVC_TEMPENTITY, center);
        WRITE_BYTE(type);
        write(); // Only copied data here. Finish this message even if a hook revokes the map.
        MESSAGE_END();
    }
    // Links precede the headshot strike, final tracers precede the blast,
    // and a fuse or a wet contact can detonate in the same shot.
    // Hold only these lower-priority cues until the enclosing batch closes.
    void Fallback(audio::Cue cue, const Vector& origin, float gap = .20f, float lifetime = .08f) const
    {
        const auto bit = OwnerBit(slot);
        if (!Current() || !budget.CanPlay(slot) || media.sounds[cue.sample] <= 0 || lifetime < 0) return;
        if ((budget.pending & bit) && budget.now <= budget.voices[slot].expires) return;
        budget.urgent &= ~bit;
        budget.voices[slot] = {origin, cue, gap, budget.now + lifetime};
        budget.pending |= bit;
    }
    // Keep an isolated shot at its combat gain. Merge simultaneous nearby
    // copies before encoding, never changing the PVS origin of a sent voice.
    int Volume(audio::Cue cue, const Vector& origin) const
    {
        // Leave approximately 1 dB for the local enchantment mix. Retain
        // full gain below the knee, then use only the remaining peak budget.
        constexpr int ceiling = 57344;
        int remaining = ceiling;
        for (int i = 1; i <= budget.used; ++i)
        {
            const auto& old = budget.history[(budget.head + 32 - i) & 31];
            const float age = budget.now - old.stamp;
            if (age >= 1.25f) break;
            if (age >= 1.f && old.sample != audio::Pull) continue;
            const auto d = origin - old.origin;
            const float distance2 = d.x*d.x + d.y*d.y + d.z*d.z;
            if (distance2 > 512.f * 512.f) continue;
            if (old.sample == cue.sample && budget.now < old.stamp + .08f && distance2 <= 64.f * 64.f)
                return 0;
            const int column = age < .08f ? (age < .02f ? 0 : age < .04f ? 1 : 2) :
                age < .16f ? 3 : age < .32f ? 4 : age < .64f ? 5 : 6;
            remaining -= Peaks[old.sample][column] * old.volume;
            if (remaining <= 0) return 0;
        }
        const int gain = CombatGain[cue.sample];
        return remaining >= MixKnee ? gain : gain * remaining / MixKnee;
    }
    void Sound(audio::Cue cue, const Vector& origin, float gap = .20f) const
    {
        const int index = media.sounds[cue.sample];
        if (index <= 0 || !Current()) return;
        const auto bit = OwnerBit(slot);
        if (!budget.CanPlay(slot))
        {
            // A fuse or an acid hit can immediately precede a detonation.
            // Keep one short release window, never a backlog.
            if (Finisher(cue.sample) && (budget.contacts & bit) &&
                budget.now < budget.nextSound[slot] && !(budget.pending & bit))
            {
                budget.voices[slot] = {origin, cue, gap, budget.nextSound[slot] + .08f};
                budget.pending |= bit;
                budget.urgent |= bit;
            }
            return;
        }
        if ((budget.urgent & bit) && budget.now <= budget.voices[slot].expires &&
            !Finisher(cue.sample)) return;
        budget.pending &= ~bit;
        budget.urgent &= ~bit;
        if (cue.sample == audio::Beep || cue.sample == audio::Acid) budget.contacts |= bit;
        else budget.contacts &= ~bit;
        budget.nextSound[slot] = budget.now + gap;
        const int volume = Volume(cue, origin);
        if (!volume) return;
        budget.history[budget.head] = {origin, budget.now, cue.sample, static_cast<unsigned char>(volume)};
        budget.head = (budget.head + 1) & 31;
        if (budget.used < 32) ++budget.used;
        ++budget.sounds;
        budget.audio.Add(budget.now);
        SoundBits packet;
        packet.Encode(index, origin, volume, cue.pitch);
        MESSAGE_BEGIN(MSG_PVS, SVC_SOUND, origin);
        for (int i = 0; i < (packet.bits + 7) / 8; ++i) WRITE_BYTE(packet.bytes[i]);
        MESSAGE_END();
    }
    void Light(unsigned rgb, int size, int ticks) const
    {
        const int idx = budget.FreeLight(policy.lights);
        if (idx < 0 || !Current() || !budget.Fits(slot, policy, 1)) return;
        // Reserve before crossing a message hook that could install a new map.
        budget.lights[idx] = budget.now + float(ticks) * .1f;
        Temp(TE_DLIGHT, to, [&] {
            Position(to);
            WRITE_BYTE(size);
            Color(rgb);
            WRITE_BYTE(ticks);
            WRITE_BYTE(0);
        });
    }
    void Beam(const Vector& a, const Vector& b, unsigned rgb, int width, int ticks, int noise = 0,
        int start = 0, int end = 0, int type = TE_BEAMPOINTS) const
    {
        const int model = media.sprites[Laser];
        if (model <= 0) return;
        if (start > 0 && end > 0 && start != end && start < MAX_EDICTS && end < MAX_EDICTS)
            type = TE_BEAMENTS;
        Temp(type, to, [&] {
            if (type == TE_BEAMENTS)
            {
                WRITE_SHORT(start);
                WRITE_SHORT(end);
            }
            else
            {
                Position(a);
                Position(b);
            }
            WRITE_SHORT(model);
            WRITE_BYTE(0);
            WRITE_BYTE(0);
            WRITE_BYTE(ticks);
            // Thicken spatial lines and rings, preserving the close-range
            // overclock spark and the ring speed that encodes its radius.
            const int expanded = width > 6 ? width + (width + 1) / 3 : width;
            WRITE_BYTE(expanded > 255 ? 255 : expanded);
            WRITE_BYTE(noise);
            Color(rgb);
            WRITE_BYTE(240);
            WRITE_BYTE(24);
        });
    }
    void Ring(unsigned rgb, float radius, int ticks = 3, int width = 14, int type = TE_BEAMCYLINDER) const
    {
        // Beam-cylinder Z delta encodes expansion speed over the beam lifetime.
        const float speed = radius * (10.f / float(ticks));
        const float z = to.z + speed > 4095.875f ? to.z - speed : to.z + speed;
        Beam(to, {to.x, to.y, z}, rgb, width, ticks, 0, 0, 0, type);
    }
    Vector Muzzle() const
    {
        // Shot origin may be the camera. Move the tiny cue along the actual
        // shot and down from the reticle, never beyond the first impact.
        const Vector ray = to - from;
        const float length = ray.Length();
        return (length > 35.f ? from + ray * (35.f / length) : to) - Vector(0, 0, 6);
    }
    // GoldSrc plays TE_SPRITE at 10 fps and TE_GLOWSPRITE shows only frame
    // zero. For complete, fast cycles use the native additive sprite player
    // without automatic lights, particles or blast audio. The engine adds
    // 10 to Z and drifts up 8 units/s. Centre the drift on the artwork's
    // anchor, preserving the actual hit point for visibility routing.
    void Play(int sheet, const Vector& at, int scale, int fps, float anchor = .5f) const
    {
        const int model = media.sheets[sheet - 1];
        if (model <= 0) return;
        Temp(TE_EXPLOSION, at, [&] {
            const float offset = (anchor - .5f) * stage_files::SpriteHeights[sheet - 1] * (.1f * scale);
            const float travel = 4.f * stage_files::SpriteFrames[sheet - 1] / fps;
            Position({at.x, at.y, at.z + offset - 10.f - travel});
            WRITE_SHORT(model);
            WRITE_BYTE(scale);
            WRITE_BYTE(fps);
            WRITE_BYTE(TE_EXPLFLAG_NODLIGHTS | TE_EXPLFLAG_NOSOUND | TE_EXPLFLAG_NOPARTICLES);
        });
    }
    void Flash(int model, const Vector& at, int scale, int brightness, int lifetime = 0) const
    {
        if (model <= 0) return;
        Temp(lifetime ? TE_GLOWSPRITE : TE_SPRITE, at, [&] {
            Position(at);
            WRITE_SHORT(model);
            if (lifetime) WRITE_BYTE(lifetime);
            WRITE_BYTE(scale);
            WRITE_BYTE(brightness);
        });
    }
    // HL10210 applies +20 Z, +30 Z/s and an engine-selected grey tint to
    // SPR_INDEXALPHA. Keep the fire and the physical chip ahead of the smoke
    // when the observer's frame or shooter's one-second window is tight.
    void Smoke() const
    {
        const int model = media.sheets[stage_files::Smoke - 1];
        if (model <= 0 || !CanRefresh()) return;
        Temp(TE_SMOKE, to, [&] {
            Position({to.x, to.y, to.z - 23.f});
            WRITE_SHORT(model);
            WRITE_BYTE(10);
            WRITE_BYTE(18);
        });
    }
    void Chip(Fragment piece, const Vector& at, float lift) const
    {
        const int model = media.pieces[piece];
        if (model <= 0 || !g_engfuncs.pfnWriteAngle || !CanRefresh()) return;
        // One physical chip, never a random-sized shower. No game RNG or
        // server entity. The client supplies gravity and world collision.
        constexpr float xy[][2]{{61, 27}, {-31, 67}, {-59, -33}, {37, -56}};
        const int direction = (slot + budget.packets) & 3;
        Temp(TE_MODEL, at, [&] {
            Position(at);
            Position({xy[direction][0], xy[direction][1], lift});
            WRITE_ANGLE(22.5f + 90.f * direction);
            WRITE_SHORT(model);
            WRITE_BYTE(0); // no bounce sound
            WRITE_BYTE(5);
        });
    }
    void Siphon(const Vector& start, const Vector& end) const
    {
        // SPRITETRAIL can add up to four seconds plus a two-second fade.
        // Limit these long-lived particles separately even with 32 shooters.
        const int model = media.sprites[Blood];
        if (model <= 0 || !Current() || !budget.Fits(slot, policy, 1) ||
            !budget.trails.Fits(budget.now, 4, 1)) return;
        budget.trails.Add(budget.now);
        Temp(TE_SPRITETRAIL, start, [&] {
            Position(start);
            Position(end);
            WRITE_SHORT(model);
            WRITE_BYTE(2);
            WRITE_BYTE(3);
            WRITE_BYTE(1);
            // HL10210 reads scatter before directed speed.
            WRITE_BYTE(2);
            WRITE_BYTE(21);
        });
    }
    // One packet can allocate several sprites on every observing client.
    // Reserve at most sixteen simultaneous cloud/bubble groups (48 sprites).
    // Like lights, active groups survive replay until their native expiry.
    bool Group(float duration) const
    {
        if (!Current() || !budget.Fits(slot, policy, 1)) return false;
        for (float& end : budget.groupEnd)
        {
            if (end > budget.now) continue;
            end = budget.now + duration;
            return true;
        }
        return false;
    }
    void Cloud(Sprite image, int radius, int ticks) const
    {
        // FIREFIELD adjusts individual lifetimes by -.25 to +.5 seconds.
        if (ticks < 3) ticks = 3;
        const int model = media.sprites[image];
        if (model <= 0 || !Group(ticks * .1f + .5f)) return;
        Temp(TE_FIREFIELD, to, [&] {
            Position(to);
            WRITE_SHORT(radius);
            WRITE_SHORT(model);
            WRITE_BYTE(2);
            WRITE_BYTE(TEFIRE_FLAG_PLANAR | TEFIRE_FLAG_ALPHA | TEFIRE_FLAG_ALLFLOAT);
            WRITE_BYTE(ticks);
        });
    }
    void Bubbles(float radius) const
    {
        // At height 45 and vertical speed 80..140 the native lifetime
        // (remaining height / speed - .1) stays below half a second.
        const int model = media.sprites[Acid];
        if (model <= 0 || !Group(.5f)) return;
        Temp(TE_BUBBLES, to, [&] {
            Position(to - Vector(radius, radius, 0));
            Position(to + Vector(radius, radius, 6));
            WRITE_COORD(45);
            WRITE_SHORT(model);
            WRITE_BYTE(3);
            WRITE_COORD(9);
        });
    }
};

int Ticks(float seconds, int fallback)
{
    return seconds <= 0 ? fallback : seconds >= 25.5f ? 255 : int(std::ceil(seconds * 10));
}
} // namespace

void Reset()
{
    ++epoch;
    budget.live = false;
    budget.pending = budget.urgent = budget.contacts = 0;
    budget.used = 0;
    for (auto& stream : budget.streams) stream = {};
    for (auto& owner : budget.nextImpact)
        for (auto& next : owner) next = 0;
    // The client still sees packets sent just before a same-map replay.
    // Keep their rolling timestamps and lamp expiry times until they age out.
}

void Precache()
{
    Reset();
    media = {};
    budget = {};
    CSOLScenarioSdkScope sdk;
    if (!sdk.Current() || !g_engfuncs.pfnPrecacheModel || !g_engfuncs.pfnPrecacheSound ||
        !g_engfuncs.pfnMessageBegin || !g_engfuncs.pfnMessageEnd || !g_engfuncs.pfnWriteByte ||
        !g_engfuncs.pfnWriteShort || !g_engfuncs.pfnWriteCoord) return;
    const auto token = epoch;
    Media pending;
    // A partial update must not pass a missing custom model to the engine.
    // A missing graphic never prevents sounds or unrelated effects.
    auto load = [&](const auto& paths, auto& indices) {
        for (std::size_t i = 0; i < std::size(paths); ++i)
        {
            const bool found = g_engfuncs.pfnGetFileSize && g_engfuncs.pfnGetFileSize(paths[i]) > 0;
            if (epoch != token || !sdk.Current()) return false;
            if (!found) continue;
            indices[i] = PRECACHE_MODEL(paths[i]);
            if (epoch != token || !sdk.Current()) return false;
        }
        return true;
    };
    if (!load(Sprites, pending.sprites) || !load(stage_files::SpritePaths, pending.sheets) ||
        !load(stage_files::ModelPaths, pending.pieces)) return;
    // Frost already includes the exact impact sprite. Older clients alone
    // still consume LaserSprite. Never precache in an attack or frame.
    static_assert(std::string_view(frozen_smoke::SmokeSprite) == ray::Impact);
    for (const auto* sprite : {ray::Beam, ray::Muzzle, LaserSprite})
    {
        const bool found = g_engfuncs.pfnGetFileSize && g_engfuncs.pfnGetFileSize(sprite) > 0;
        if (epoch != token || !sdk.Current()) return;
        if (found) PRECACHE_MODEL(sprite);
        if (epoch != token || !sdk.Current()) return;
    }
    if (epoch != token || !sdk.Current()) return;
    for (int i = 0; i < audio::SampleCount; ++i)
    {
        pending.sounds[i] = PRECACHE_SOUND(audio::Paths[i]);
        if (epoch != token || !sdk.Current()) return;
    }
    pending.ready = true;
    media = pending;
}

void Frame()
{
    // Do not derive frame boundaries from an individual player's usercmd time.
    if (!media.ready || !gpGlobals || !std::isfinite(gpGlobals->time))
    {
        budget.live = false;
        budget.pending = budget.urgent = budget.contacts = 0;
        return;
    }
    const float now = gpGlobals->time;
    if (now < budget.now)
    {
        ++epoch;
        budget = {};
    }
    if (now != budget.now)
    {
        budget.now = now;
        budget.packets = budget.sounds = 0;
    }
    budget.live = true;
}

void Depart(int slot) noexcept
{
    if (slot < 1 || slot > MAX_CLIENTS) return;
    ++budget.connection[slot];
    budget.pending &= ~OwnerBit(slot);
    budget.urgent &= ~OwnerBit(slot);
    budget.contacts &= ~OwnerBit(slot);
    budget.streams[slot] = {};
    for (auto& next : budget.nextImpact[slot]) next = 0;
    budget.nextSound[slot] = budget.nextSpark[slot] = budget.nextPull[slot] = 0;
}

void FlushSounds()
{
    if (!budget.pending || g_scenarioMessageOpen) return;
    const auto token = epoch;
    const ScenarioMessageScope scope;
    const CSOLScenarioSdkScope sdk;
    if (epoch != token) return;
    const Policy policy = sdk.Current() ? Host::Rules() : Policy{};
    if (epoch != token) return;
    if (!budget.live || !media.ready || !gpGlobals || !std::isfinite(gpGlobals->time) ||
        !sdk.Current() || !policy.effects || policy.perSecond <= 0 || policy.perFrame <= 0)
    {
        budget.pending = budget.urgent = 0;
        return;
    }
    // Release delayed detonations before ordinary links even for slot 32.
    for (auto bits = budget.pending; bits;)
    {
        if (epoch != token) return;
        const auto urgent = bits & budget.urgent;
        const int slot = std::countr_zero(urgent ? urgent : bits) + 1;
        const auto bit = OwnerBit(slot);
        bits &= ~bit;
        if (!(budget.pending & bit)) continue; // disconnected from a previous message hook
        const auto voice = budget.voices[slot];
        if (Finisher(voice.cue.sample) && budget.now < budget.nextSound[slot])
            continue;
        budget.pending &= ~bit;
        budget.urgent &= ~bit;
        if (budget.now > voice.expires || !budget.CanPlay(slot)) continue;
        const Display fx{sdk, policy, token, slot, voice.origin, voice.origin};
        fx.Sound(voice.cue, voice.origin, voice.gap);
    }
}

bool TrySpend(int ownerSlot, int count) noexcept
{
    if (g_scenarioMessageOpen || !budget.live) return false;
    const CSOLScenarioSdkScope sdk;
    return sdk.Current() && budget.Spend(ownerSlot, Host::Rules(), count);
}

void Emit(int ownerSlot, int id, Event event, const Vector& from, const Vector& to,
    int sourceIndex, int destIndex, float radius, float duration, int level, int branch)
{
    if (g_scenarioMessageOpen || !budget.live || ownerSlot < 1 || ownerSlot > MAX_CLIENTS ||
        id < int(Effect::Arc) || id > int(Effect::DeathRayRound)) return;
    const Policy policy = Host::Rules();
    if (!policy.effects || policy.perSecond <= 0 || policy.perFrame <= 0) return;
    // Count valid continuous hits even in a saturated frame. Otherwise
    // an unrelated packet burst can make a held trigger sound fresh again.
    const Effect effect = Effect(id);
    const bool stream = (event == Event::Hit && (effect == Effect::Acid ||
        effect == Effect::Pact || effect == Effect::Pierce)) ||
        (effect == Effect::Overclock && event == Event::Charge);
    const bool detonation = (effect == Effect::Bomb && event == Event::End) ||
        (effect == Effect::Acid && event == Event::Critical);
    const bool afterContact = detonation && (budget.contacts & OwnerBit(ownerSlot)) &&
        budget.now < budget.nextSound[ownerSlot];
    const bool full = !budget.Fits(ownerSlot, policy, 1) && !budget.CanPlay(ownerSlot) && !afterContact;
    if (full && !stream) return;
    if (!Finite(from) || !Finite(to) || !std::isfinite(radius) || !std::isfinite(duration)) return;
    const ScenarioMessageScope scope;
    const CSOLScenarioSdkScope sdk;
    if (!sdk.Current()) return;
    const bool onset = stream && budget.streams[ownerSlot].Start(effect, budget.now, policy.effects->overclock.timeout);
    if (full) return;
    const Display fx{sdk, policy, epoch, ownerSlot, Point(from), Point(to)};
    const auto cue = audio::Cues[id];
    const auto& a = fx.from;
    const auto& b = fx.to;
    const Vector up(0, 0, 1);
    if (radius < 0) radius = 0;
    if (radius > 1000) radius = 1000;
    switch (effect)
    {
    case Effect::LaserRound:
    case Effect::DeathRayRound:
        // Dedicated packets own both beams. Sheets 25 and 26 are unrelated explosions.
        if (event == Event::Hit) fx.Sound(cue, a, .28f);
        break;
    case Effect::Arc: // Arc lightning. Entity endpoints follow the actual linked targets.
        if (event == Event::ProcA)
        {
            const float height = a.z > b.z ? a.z : b.z + 300;
            fx.Play(Thunder, b, 13, 26, .80f);
            fx.Beam({b.x, b.y, height}, b, 0xd8faff, 22, 2, 42);
            fx.Sound(audio::Strike, b, .7f);
        }
        else
        {
            // Coalesce impact sparks across one chain so all four links and
            // the headshot bolt fit into a fresh eight-packet allowance.
            const bool sparks = budget.now >= budget.nextSpark[ownerSlot];
            if (sparks) budget.nextSpark[ownerSlot] = budget.now + .1f;
            fx.Beam(a, b, 0x61dcff, 14, 2, 34, sourceIndex, destIndex);
            if (sparks) fx.Play(id, b, 7, 27);
            if (event == Event::Hit)
            {
                if (level >= 4 && branch == 1) fx.Fallback(cue, b);
                else fx.Sound(cue, b);
            }
        }
        break;
    case Effect::Cryo:
        if (event == Event::Kill)
        {
            fx.Play(id, b, 8, 26, .71f);
            fx.Ring(0xa9f5ff, radius > 0 ? radius : 140);
            fx.Chip(Ice, b, 176);
        }
        else if (event == Event::Attach)
        {
            fx.Play(id, b, 7, 21, .71f);
            fx.Cloud(Frost, 14, Ticks(duration, 18));
            fx.Sound(cue, b, .45f);
        }
        else if (fx.Accent(id, .24f) && fx.CanRefresh()) fx.Play(id, b, 3, 28, .71f);
        break;
    case Effect::Acid:
        if (event == Event::Critical)
        {
            // The spray already includes the wet contact. A fresh splash
            // during its peak would displace the next burst in a held spray.
            budget.streams[ownerSlot].acid = budget.now + .64f;
            budget.nextImpact[ownerSlot][id - 1] = budget.now + .32f;
            fx.Play(id, b, 14, 21);
            fx.Sound(audio::Rupture, b, .18f);
            if (radius > 0) fx.Ring(0x9dff36, radius, 3, 18);
        }
        else if (event == Event::ProcB || event == Event::Kill)
        {
            if (fx.CanRefresh()) fx.Play(id, b, 9, 21);
            if (fx.CanRefresh()) fx.Cloud(Mist, 40, 8);
        }
        else
        {
            if (fx.Accent(id, .22f) && fx.CanRefresh()) fx.Play(id, b, 7, 26);
            // Keep the release beyond the 80 ms peak boundary even if
            // subtracting two float game times rounds down by one ULP.
            if (onset) fx.Fallback(cue, b, .081f);
        }
        break;
    case Effect::Blast:
        fx.Play(id, b, event == Event::ProcA ? 5 : 10, 27);
        fx.Sound(cue, b, .45f);
        if (event != Event::ProcA)
        {
            fx.Chip(Stone, b, 172);
            fx.Smoke();
        }
        break;
    case Effect::Gravity:
        if (event == Event::End)
        {
            fx.Play(Collapse, b, 10, 24);
            fx.Ring(0xe6acff, radius > 0 ? radius : 150, 4, 21);
            fx.Sound(audio::Collapse, b, .55f);
        }
        else if (event == Event::Pulse && sourceIndex > 0)
        {
            if (budget.now >= budget.nextPull[ownerSlot] && fx.CanRefresh())
            {
                budget.nextPull[ownerSlot] = budget.now + .5f;
                fx.Beam(a, b + up * 14, 0x9e49ff, 9, 2, 18);
            }
        }
        else
        {
            // ZoneTick supplies the next half-second loop. Pull events above
            // already know the actual moving targets, so no orbiting fake ray.
            const Vector center = b + up * 14;
            fx.Play(id, center, 8, 20);
            if (event == Event::Attach)
            {
                fx.Sound(cue, b, duration > 0 && duration < .20f ? duration : .20f);
            }
        }
        break;
    case Effect::Behead:
        if (event == Event::ProcA) fx.Beam(a, b, 0xffdf92, 16, 2);
        else
        {
            fx.Play(id, b, 7, 25);
            if (radius > 0) fx.Ring(0xff2e4c, radius, 2, 12);
            fx.Chip(Brass, b, 124);
            fx.Sound(cue, b);
        }
        break;
    case Effect::Fury:
        if (fx.Accent(id, .20f))
        {
            fx.Play(id, b, 5, 24);
            fx.Siphon(b, b + (a - b) * .23f);
        }
        if (event == Event::Charge || event == Event::Kill || event == Event::ProcA)
            fx.Sound(cue, a, .45f);
        break;
    case Effect::Pact:
        // Self damage is a private HUD cue. Never tint another player's screen.
        if (event == Event::ProcB)
        {
            fx.Beam(a, b, 0xcc1733, 20, 3, 5);
            fx.Play(id, b, 7, 24);
            fx.Sound(cue, b, .45f);
        }
        else if (event != Event::Self)
        {
            if (fx.Accent(id, .25f) && fx.CanRefresh())
            {
                fx.Beam(a, b, 0x9e0b1c, 9, 1);
                fx.Play(id, b, 5, 27);
            }
            if (onset) fx.Sound(cue, b);
        }
        break;
    case Effect::Fire:
        if (event == Event::Kill) fx.Play(id, b, 8, 28, .75f);
        else if (event == Event::ProcB)
        {
            fx.Play(Ignite, b, 10, 25);
            fx.Sound(audio::Detonation, b, .45f);
        }
        else
        {
            // Target burns update every .7 s, fire patches every .5 s.
            const bool patch = event == Event::ProcA || (event == Event::Pulse && !destIndex);
            fx.Play(id, b, patch ? 11 : 7, patch ? 24 : 17, .75f);
            if (fx.CanRefresh()) fx.Light(0xff7324, 9, 5);
            if (event == Event::Attach)
            {
                if (level >= 4 && branch == 2) fx.Fallback(cue, b);
                else fx.Sound(cue, b);
            }
        }
        break;
    case Effect::Plague:
        if (event == Event::ProcB)
        {
            fx.Play(id, b, 10, 26, .65f);
            fx.Cloud(Mist, 36, 8);
            fx.Ring(0x99ff66, radius > 0 ? radius : 100);
        }
        else
        {
            const float reach = radius > 0 ? radius : 110;
            fx.Play(id, b, 12, 20, .65f);
            if (event == Event::Attach) fx.Ring(0x40d463, reach, 6, 9);
            if (fx.CanRefresh()) fx.Bubbles(reach * .56f);
            if (event == Event::Attach) fx.Sound(cue, b, .55f);
        }
        break;
    case Effect::Holy:
        if (duration <= 0) duration = policy.effects->holy.light[level];
        fx.Play(id, b, 8, 26);
        fx.Light(0xffffff, 28, Ticks(duration, 1));
        fx.Ring(0xfff2a6, radius > 0 ? radius : 150, 3, 17, TE_BEAMTORUS);
        if (event == Event::Hit) fx.Sound(cue, b, .55f);
        break;
    case Effect::Midas:
        fx.Play(id, b, 7, 26);
        fx.Chip(Coin, b, 157);
        fx.Sound(cue, b);
        break;
    case Effect::Nano:
        if (event == Event::ProcA || event == Event::Pulse)
        {
            fx.Play(id, b + up * 14, 10, 20);
            if (event == Event::ProcA) fx.Ring(0x2effc6, radius > 0 ? radius : 52, 4, 10);
        }
        else
        {
            fx.Play(id, b, 5, 26);
            fx.Sound(cue, b, .55f);
        }
        break;
    case Effect::Mark: // Persistent marking is owned by the monster's current lease.
        if (event == Event::Pulse)
        {
            // The host supplies the marker point only during the night phase.
            if (level >= 2) fx.Flash(media.sprites[Yellow], b, 6, 174, 5);
            break;
        }
        fx.Play(id, b, 7, 24);
        fx.Ring(0xff7a00, 34, 2, 9);
        fx.Sound(cue, b, .45f);
        break;
    case Effect::Shock:
        fx.Play(id, b, 8, 26);
        fx.Ring(0xb8d4ff, radius > 0 ? radius : 106, 3, 14);
        if (event == Event::Critical || event == Event::Kill) fx.Chip(Stone, b, 138);
        fx.Sound(cue, b, .35f);
        break;
    case Effect::Bounce:
        fx.Beam(a, b, 0xb8ffef, 7, 2);
        if (fx.Accent(id, .12f))
        {
            fx.Play(id, a, 5, 28);
            fx.Chip(Fleck, a, 103);
        }
        fx.Sound(cue, a);
        break;
    case Effect::Pierce:
        if (event == Event::Pulse || event == Event::ProcA)
        {
            fx.Beam(a, b, 0x80d4ff, 9, 5, 4);
            break;
        }
        fx.Beam(a, b, branch == 1 ? 0x80d4ff : 0x3366ff, 13,
            branch == 1 ? 3 : 2);
        if (fx.Accent(id, .25f)) fx.Play(id, b, 5, 28);
        if (onset) fx.Sound(cue, a);
        break;
    case Effect::Split:
        // Each trace supplies one resolved fragment endpoint, including misses.
        fx.Beam(a, b, 0xffae73, 9, 1);
        if (fx.Accent(id, .12f))
        {
            fx.Play(id, a, 7, 27);
            fx.Chip(Fleck, a, 119);
        }
        fx.Sound(cue, a);
        break;
    case Effect::Execute:
        fx.Play(id, b, 8, 27);
        fx.Sound(cue, b);
        break;
    case Effect::Final:
        if (event == Event::ProcA)
        {
            fx.Play(id, b, 10, 24);
            fx.Sound(cue, b, .45f);
        }
        else
        {
            if (fx.Accent(id, .24f) && fx.CanRefresh())
            {
                fx.Beam(a, b, 0xff6a18, 21, 2);
                fx.Play(id, fx.Muzzle(), 1, 28);
            }
            if (level >= 4 && branch == 1) fx.Fallback(cue, a);
            else fx.Sound(cue, a);
        }
        break;
    case Effect::Overclock:
        if (fx.Accent(id, .27f))
        {
            const Vector muzzle = fx.Muzzle();
            fx.Play(id, muzzle, 1, 28);
            fx.Beam(muzzle, muzzle + Vector(5, 4, 6), 0xc552ff, 6, 1, 38);
        }
        if (onset) fx.Sound(cue, a);
        break;
    case Effect::Beam:
        if (event == Event::Pulse || event == Event::ProcA)
        {
            fx.Beam(a, b, 0x80ffff, 14, 5, 6);
            break;
        }
        fx.Beam(a, b, 0x23ffda, 14 + int(policy.effects->beam.width[level] * 2), 3);
        fx.Play(id, b, 8, 26);
        fx.Sound(cue, a, .55f);
        if (radius > 0) fx.Ring(0x80ffff, radius);
        break;
    case Effect::Roulette:
        if (event == Event::ProcB)
        {
            fx.Ring(0xbd5dff, radius > 0 ? radius : 200, 5, 35, TE_BEAMTORUS);
            break;
        }
        fx.Play(id, b, 10, 24);
        fx.Ring(0xffd648, radius > 0 ? radius : 154, 4, 29);
        fx.Light(0xffb04d, 18, 4);
        fx.Sound(cue, b);
        break;
    case Effect::Bomb:
        if (event == Event::End)
        {
            // Several lit targets can now detonate 200 ms apart. Let the
            // crack mask quieter beeps, never the following detonation.
            budget.streams[ownerSlot].fuse = budget.now + .32f;
            fx.Play(BombBlast, b, 11, 26);
            fx.Sound(audio::Explosion, b, .12f);
            fx.Ring(0xff6516, radius > 0 ? radius : 150);
        }
        else
        {
            const float remaining = duration < 0 ? 0 : duration > 2 ? 2 : duration;
            // The owning bomb alternates after each real beep, including long frames.
            if (event == Event::Attach || fx.CanRefresh())
            {
                // One packet per pulse. The red contacts close in 75 ms.
                // GLOWSPRITE would leave a two-second trail after detonation.
                if (event == Event::Critical) fx.Flash(media.sprites[Yellow], b, 12, 244);
                else fx.Play(id, b, 7, FuseRate);
            }
            if (remaining >= .08f && budget.now >= budget.streams[ownerSlot].fuse)
                fx.Fallback(audio::Fuse(remaining), b, .08f, remaining < .16f ? remaining - .08f : .08f);
        }
        break;
    }
}
} // namespace csol::scenario::enchant::fx::world
