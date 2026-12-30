// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// BSP particle_emitter (client side). Evidence: current x64 client 0c71f6dc…,
// docs/2026-11-13_实现-致命陷阱接入补完-report.md:
// - 18149D600 ProcessEnts -> 18149CCC0 key parser -> 128 records (376 bytes).
// - 18149E8A0 "PEmitter" (short group, short follow, byte on, 3 coords if on).
// - 18149D930 per-frame emitter: one CSOParticle (1814D0120) per fire_delay.
// - CSOParticle: base init 180693D60, update 1814D1690 -> 1814D15B0 ->
//   dispatcher 1806958F0 (anim 180691180/1806911C0, shrink 180692B80, grow
//   180693300, alpha 180693350, rotate 1806957C0, move 180691F30, collide
//   1806920E0); visibility 180692720; draw 180692D70 (flags 0x1C).
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace csol::map_particles
{
using Vec3 = std::array<float, 3>;
inline constexpr std::size_t EmitterCapacity = 128, KeyCapacity = 128;

struct Emitter
{
    int group{}, follow{}, emitCounter{}, remaining{}, spawnflags{};
    float life{}, fireDelay{}, nextFire{-1.f}, velVariance{};
    Vec3 origin{}, offset{}, velocity{}, color{};
    std::string model;
    float gravity{}, fadeSpeed{}, size{}, dampingTime{}, dampingVel{}, brightness{}, scaleSpeed{};
    int spin{}, framerate{}, rendermode{};
    bool alignZ{}, on{};
};

// Spawnflag bits whose downstream particle behaviour is traced: 0x10 sets the
// sprite framerate, 0x20 is read only by the server (start on at Restart).
// Others (2/4 collision, 8, 0x40, 0x80, 0x100 wind, 0x200) and alignz,
// damping_time and follow attachments are left unimplemented.
inline constexpr int SupportedFlags = 0x10 | 0x20;
inline bool Supported(const Emitter& e)
{
    return (e.spawnflags & ~SupportedFlags) == 0 && !e.alignZ && e.dampingTime == 0.f;
}

inline Vec3 ReadVec3(const std::string& text)
{
    Vec3 v{};
    std::sscanf(text.c_str(), "%f %f %f", &v[0], &v[1], &v[2]);
    return v;
}

// 18149CCC0: the classname row is not stored; keys are compared without case.
template<class Pairs> Emitter Parse(const Pairs& keys)
{
    Emitter e;
    const auto is = [](std::string_view a, std::string_view b)
    {
        if (a.size() != b.size()) return false;
        for (std::size_t i = 0; i < a.size(); ++i)
            if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) return false;
        return true;
    };
    for (const auto& [key, value] : keys)
    {
        const char* v = value.c_str();
        if (is(key, "origin")) e.origin = ReadVec3(value);
        else if (is(key, "velocity")) e.velocity = ReadVec3(value);
        else if (is(key, "group_id")) e.group = std::atoi(v);
        else if (is(key, "emit_counter")) e.emitCounter = std::atoi(v);
        else if (is(key, "fire_delay")) e.fireDelay = static_cast<float>(std::atof(v));
        else if (is(key, "particle_life")) e.life = static_cast<float>(std::atof(v));
        else if (is(key, "spawnflags")) e.spawnflags = std::atoi(v);
        else if (is(key, "model")) e.model = value.substr(0, 127);
        else if (is(key, "color"))
        {
            int r{}, g{}, b{};
            std::sscanf(v, "%d %d %d", &r, &g, &b);
            e.color = {static_cast<float>(r), static_cast<float>(g), static_cast<float>(b)};
        }
        else if (is(key, "size")) e.size = static_cast<float>(std::atof(v));
        else if (is(key, "gravity")) e.gravity = static_cast<float>(std::atof(v));
        else if (is(key, "fade_speed")) e.fadeSpeed = static_cast<float>(std::atof(v));
        else if (is(key, "spin_speed")) e.spin = std::atoi(v);
        else if (is(key, "damping_time")) e.dampingTime = static_cast<float>(std::atof(v));
        else if (is(key, "damping_vel")) e.dampingVel = static_cast<float>(std::atof(v));
        else if (is(key, "vel_variance")) e.velVariance = static_cast<float>(std::atof(v));
        else if (is(key, "brightness")) e.brightness = static_cast<float>(std::atof(v));
        else if (is(key, "scale_speed")) e.scaleSpeed = static_cast<float>(std::atof(v));
        else if (is(key, "framerate")) e.framerate = static_cast<int>(std::atof(v));
        else if (is(key, "rendermode")) e.rendermode = std::atoi(v);
        else if (is(key, "emitter_alignz")) e.alignZ = std::atoi(v) != 0;
        // num_particles(2), color2 and emitter_shape/color/shoot are parsed
        // by the original but read only by the TempEmit path, not 18149D930.
    }
    if (e.fireDelay < 0.1) e.fireDelay = 0.1f;
    return e;
}

// 18149D600 over the BSP entity lump: '{' "key" "value" ... '}' blocks.
// Trailing spaces are trimmed from keys; at most 128 keys per block.
inline std::vector<Emitter> ParseEntities(std::string_view lump)
{
    std::vector<Emitter> out;
    std::size_t i = 0;
    const auto token = [&](std::string& value) -> bool
    {
        while (i < lump.size() && static_cast<unsigned char>(lump[i]) <= ' ') ++i;
        if (i >= lump.size()) return false;
        if (lump[i] == '{' || lump[i] == '}') { value.assign(1, lump[i++]); return true; }
        if (lump[i] != '"') return false;
        const auto end = lump.find('"', ++i);
        if (end == std::string_view::npos) return false;
        value.assign(lump.substr(i, end - i));
        i = end + 1;
        return true;
    };
    std::string text, key;
    while (token(text))
    {
        if (text != "{") return out;
        std::vector<std::pair<std::string, std::string>> keys;
        std::string classname;
        for (;;)
        {
            if (!token(key)) return out;
            if (key == "}") break;
            while (!key.empty() && key.back() == ' ') key.pop_back();
            if (!token(text) || text == "}") return out;
            if (key == "classname") classname = text;
            else if (keys.size() < KeyCapacity) keys.emplace_back(key, text);
        }
        if (classname.size() == 16 &&
            std::equal(classname.begin(), classname.end(), "particle_emitter", [](char a, char b)
            { return std::tolower(static_cast<unsigned char>(a)) == b; }) && out.size() < EmitterCapacity)
            out.push_back(Parse(keys));
    }
    return out;
}

// PEmitter (18149E8A0) applied to every record of the group.
inline void ApplyMessage(Emitter& e, int follow, bool on, const Vec3& direction, const Vec3* followOrigin, float now)
{
    e.follow = follow;
    e.on = on;
    if (follow && followOrigin && e.offset == Vec3{})
        e.offset = {e.origin[0] - (*followOrigin)[0], e.origin[1] - (*followOrigin)[1], e.origin[2] - (*followOrigin)[2]};
    if (on)
    {
        e.velocity = direction;
        e.nextFire = now;
        e.remaining = e.emitCounter;
    }
    else e.remaining = 0;
}

struct Particle
{
    Vec3 origin{}, velocity{}, angles{}, baseAngles{}, angularVelocity{}, color{};
    float born{}, die{}, size{}, baseSize{}, alpha{}, brightness{}, fade{-1.f}, scale{}, shrink{}, gravity{}, mass{};
    int framerate{}, frames{}, frame{}, rendermode{};
};

// 18149D930 + 180693D60 + 1814D0120 for a supported emitter.
template<class Random> Particle Spawn(const Emitter& e, const Vec3& origin, int frames, float now, Random& random)
{
    Particle p;
    p.origin = origin;
    p.angles = p.baseAngles = {0.f, 0.f, 1.f}; // direction argument (0,0,1)
    p.size = p.baseSize = e.size;
    p.alpha = p.brightness = e.brightness;
    p.born = now;
    p.frames = frames;
    for (unsigned axis = 0; axis < 3; ++axis)
        p.velocity[axis] = random(-1.f, 1.f) * e.velVariance + e.velocity[axis];
    p.die = now + e.life;
    p.rendermode = e.rendermode;
    p.framerate = (e.spawnflags & 0x10) ? e.framerate : 0;
    p.mass = random(1.f, 1.5f);
    p.fade = e.fadeSpeed;
    p.scale = e.scaleSpeed;
    p.gravity = e.gravity;
    p.angularVelocity = {0.f, 0.f, static_cast<float>(e.spin) * 0.1f};
    p.color = e.color;
    return p;
}

// 1814D1690 at time t (flags20 = 0, flags336 = 0 for supported emitters).
// cameraAngles: the original camera getter; previousTime: manager clock.
inline void Tick(Particle& p, float t, float previousTime, float svGravity, const Vec3& cameraAngles, float now)
{
    float alpha = p.alpha;
    if (alpha >= 255.f && p.die - t < 3.f)
    {
        p.scale = 0;
        p.angularVelocity = {};
        p.born = t;
    }
    if (p.die - t <= 5.f)
    {
        if (alpha > 0.f) { alpha = alpha - (t - p.born) * 0.1f; p.alpha = alpha; }
        if (alpha < 0.f) { p.alpha = 0; p.die = now; }
    }
    else
    {
        float raised = alpha;
        if (alpha < 255.f && p.fade < -0.5f) { raised = ((t - p.born) * 5.0f + 10.0f) + alpha; p.alpha = raised; }
        if (raised > 255.f) p.alpha = 255.f;
    }
    // 1806958F0 dispatcher; flags20 & 0x16000 == 0 selects the looping frame.
    if (p.framerate && p.frames)
    {
        const float frame = (t - p.born) * static_cast<float>(p.framerate) + 0.0f;
        p.frame = static_cast<int>(frame) % p.frames;
    }
    if (p.shrink != 0.f)
    {
        p.size = p.baseSize - (t - p.born) * (p.shrink * 30.0f);
        if (p.size < 0.000099999997f) p.die = t;
    }
    if (p.scale != 0.f)
    {
        p.size = (t - p.born) * (p.scale * 30.0f) + p.baseSize;
        if (p.size < 0.000099999997f) p.die = t;
    }
    if (p.fade >= -0.5f)
    {
        p.alpha = p.fade == 0.f ? (1.0f - (t - p.born) / (p.die - p.born)) * p.brightness
                                : p.brightness - (p.fade * 30.0f) * (t - p.born);
        if (p.alpha < 1.0f) p.die = t;
    }
    const auto& w = p.angularVelocity;
    if (w[0] != 0.f || w[1] != 0.f || w[2] != 0.f)
    {
        const float length = std::sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
        const float turned = (t - p.born) * (length * 30.0f);
        for (unsigned axis = 0; axis < 3; ++axis) p.angles[axis] = turned * w[axis] + p.baseAngles[axis];
    }
    const float delta = t - previousTime;
    const float fall = (-delta * svGravity) * p.gravity;
    if (p.velocity[0] != 0.f || p.velocity[1] != 0.f || p.velocity[2] != 0.f || fall != 0.f)
    {
        for (unsigned axis = 0; axis < 3; ++axis) p.origin[axis] = p.velocity[axis] * delta + p.origin[axis];
        p.velocity[2] = p.velocity[2] + fall;
    }
    // collide 1806920E0 returns at flags20 == 0.
    if (p.alpha < 0.f) p.alpha = 0.f;
    // flags336 & 0x40/0x80 clear: pitch/yaw follow the camera.
    p.angles[0] = cameraAngles[0];
    p.angles[1] = cameraAngles[1];
}

// Base draw 180692D70 with flags8 0x1C: quad of size, aspect 1, colour
// direct, alpha/255, the particle rendermode (verified for Teddy smoke).
using Quad = std::array<Vec3, 4>;
inline Quad Corners(const Particle& p, const Vec3& right, const Vec3& up)
{
    Quad corners;
    for (unsigned axis = 0; axis < 3; ++axis)
    {
        const float horizontal = right[axis] * p.size;
        const float vertical = up[axis] * p.size;
        const float bottom = (p.origin[axis] - horizontal * .5f) - vertical * .5f;
        corners[0][axis] = bottom + vertical;
        corners[1][axis] = bottom;
        corners[2][axis] = bottom + horizontal;
        corners[3][axis] = (bottom + horizontal) + vertical;
    }
    return corners;
}
}
