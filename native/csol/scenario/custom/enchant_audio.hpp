// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace csol::scenario::enchant
{
struct PreviewSound
{
    const char* path;
    int volume, pitch;
    unsigned sample;
};

namespace audio
{
// Map-spawn precache order. The first 24 entries follow the public ammunition
// IDs. 25..28 stay on the original follow-up slots. Rupture and the
// laser main beam are separate so neither borrows an unrelated explosion.
enum Sample : unsigned char
{
    Arc, Freeze, Acid, Blast, Pull, Refund, Fury, Pact, Ignite, Gas, Holy, Gold,
    Nano, Lock, Shock, Bounce, Pierce, Split, Execute, Final, Overclock, Beam,
    Jackpot, Beep, BombBlast, Implosion, FireBlast, Lightning, AcidBlast, Laser, SampleCount
};
inline constexpr const char* Paths[] = {
    "goldcraft/ench/e01.wav", "goldcraft/ench/e02.wav", "goldcraft/ench/e03.wav", "goldcraft/ench/e04.wav",
    "goldcraft/ench/e05.wav", "goldcraft/ench/e06.wav", "goldcraft/ench/e07.wav", "goldcraft/ench/e08.wav",
    "goldcraft/ench/e09.wav", "goldcraft/ench/e10.wav", "goldcraft/ench/e11.wav", "goldcraft/ench/e12.wav",
    "goldcraft/ench/e13.wav", "goldcraft/ench/e14.wav", "goldcraft/ench/e15.wav", "goldcraft/ench/e16.wav",
    "goldcraft/ench/e17.wav", "goldcraft/ench/e18.wav", "goldcraft/ench/e19.wav", "goldcraft/ench/e20.wav",
    "goldcraft/ench/e21.wav", "goldcraft/ench/e22.wav", "goldcraft/ench/e23.wav", "goldcraft/ench/e24.wav",
    "goldcraft/ench/e25.wav", "goldcraft/ench/e26.wav", "goldcraft/ench/e27.wav", "goldcraft/ench/e28.wav",
    "goldcraft/ench/e29.wav", "goldcraft/ench/e30.wav"
};
static_assert(sizeof(Paths) / sizeof(*Paths) == SampleCount);

struct Cue
{
    Sample sample;
    unsigned char volume, pitch;
};

constexpr Cue Fuse(float seconds)
{
    const float remaining = seconds >= 0 ? (seconds > 2 ? 2 : seconds) : 0;
    return {Beep, 149, static_cast<unsigned char>(100 + int((2.f - remaining) * 12.8f + .5f))};
}

inline constexpr Cue Explosion{BombBlast, 217, 100};
inline constexpr Cue Collapse{Implosion, 212, 100};
inline constexpr Cue Detonation{FireBlast, 210, 100};
inline constexpr Cue Strike{Lightning, 219, 100};
inline constexpr Cue Rupture{AcidBlast, 218, 100};
inline constexpr Cue Cues[] = {
    {}, // no enchantment
    {Arc,       201, 100}, {Freeze,  196, 100}, {Acid,    190, 100}, {Blast,   220, 100},
    {Pull,      185, 100}, {Refund,  178, 100}, {Fury,    170, 100}, {Pact,    178, 100},
    {Ignite,    184, 100}, {Gas,     175, 100}, {Holy,    182, 100}, {Gold,    164, 100},
    {Nano,      163, 100}, {Lock,    170, 100}, {Shock,   210, 100}, {Bounce,  173, 100},
    {Pierce,    184, 100}, {Split,   183, 100}, {Execute, 187, 100}, {Final,   200, 100},
    {Overclock, 176, 100}, {Beam,    207, 100}, {Jackpot, 198, 100}, Fuse(2.f),
    {Laser,     192, 100}, {Laser,    192, 100}
};
inline constexpr int LastId = int(sizeof(Cues) / sizeof(*Cues)) - 1;
static_assert(LastId == 26 && SampleCount == Beep + 7);
static_assert([] {
    for (int i = 1; i <= LastId; ++i)
    {
        const auto cue = Cues[i];
        if (cue.sample != (i >= 25 ? int(Laser) : i - 1) || !Paths[cue.sample][0] || !cue.volume || cue.pitch != 100)
            return false;
    }
    return true;
}());
} // namespace audio

constexpr PreviewSound PreviewAudio(audio::Cue cue)
{
    if (cue.sample >= audio::SampleCount || !cue.volume || !cue.pitch) return {};
    return {audio::Paths[cue.sample], cue.volume, cue.pitch, cue.sample};
}

constexpr PreviewSound PreviewAudio(int id)
{
    if (id < 1 || id > audio::LastId) return {};
    return PreviewAudio(audio::Cues[id]);
}
} // namespace csol::scenario::enchant
