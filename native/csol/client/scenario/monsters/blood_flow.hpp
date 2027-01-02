// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../assets.hpp"
#include <event_api.h>
#include <pm_defs.h>
#include <algorithm>
#include <array>
#include <cmath>

namespace csol::client::sever::flow
{
using Point = std::array<float, 3>;
constexpr double Step = 1. / 60;
constexpr unsigned LastStep = 111;
constexpr double Duration = LastStep * Step;
constexpr float Flight = .60f;
constexpr float Gravity = 760.f;
constexpr int Samples = 48;
constexpr int Jets = 3;
constexpr int Droplets = 4;

struct Surface
{
    Point normal{};
    float distance{};
};
struct Sample
{
    double time{};
    Point origin{};
    Point velocity[Jets]{};
    Point spray[Droplets]{};
    float radius{}, phase{};
    Surface surface{};
};
struct Emitter
{
    unsigned ticket{};
    double start{}, last{};
    Point origin{}, direction{};
    unsigned count{};
    std::array<Sample, Samples> history;
};
inline std::array<Emitter, 32> emitters;
inline unsigned sequence{};
inline struct Counters
{
    unsigned samples{}, traces{}, splashes{}, frames{}, peakVertices{};
} counts;

inline void Clear()
{
    for (auto& e : emitters) e.ticket = 0;
}

inline float Dot(const Point& a, const Point& b)
{
    return a[0]*b[0] + a[1]*b[1] + a[2]*b[2];
}
inline Point Travel(const Point& origin, const Point& velocity, float t)
{
    return {origin[0] + velocity[0]*t, origin[1] + velocity[1]*t,
        origin[2] + (velocity[2] - .5f*Gravity*t)*t};
}

// Predict a local contact plane along the primary arc at 20 Hz. The two
// smaller streams share the trace but reach the plane at their own speed.
inline Surface Contact(const Sample& sample)
{
    auto* api = engine.pEventAPI;
    if (!api || !api->EV_SetTraceHull || !api->EV_PlayerTrace) return {};
    api->EV_SetTraceHull(2);
    auto from = sample.origin;
    for (int i = 1; i <= 6; ++i)
    {
        auto to = Travel(sample.origin, sample.velocity[0], i * .1f);
        pmtrace_t trace{};
        api->EV_PlayerTrace(from.data(), to.data(), PM_WORLD_ONLY, -1, &trace);
        ++counts.traces;
        if (trace.startsolid || trace.allsolid) return {};
        if (trace.fraction < 1)
        {
            Surface surface;
            for (int k = 0; k < 3; ++k)
            {
                surface.normal[k] = trace.plane.normal[k];
                surface.distance += surface.normal[k]*trace.endpos[k];
            }
            return surface;
        }
        from = to;
    }
    return {};
}

struct Handle
{
    unsigned slot{}, ticket{};
};
inline Handle Begin(double now)
{
    auto* slot = &emitters.front();
    for (auto& e : emitters)
    {
        if (!e.ticket || e.last > now || now - e.last > Flight + .18)
        {
            slot = &e;
            break;
        }
        if (e.start < slot->start) slot = &e;
    }
    if (++sequence == 0) ++sequence;
    slot->ticket = sequence;
    slot->start = slot->last = now;
    slot->count = 0;
    return {unsigned(slot - emitters.data()), sequence};
}

inline void Feed(Handle handle, const Point& origin, const Point& axis, double now)
{
    auto& e = emitters[handle.slot];
    if (!handle.ticket || handle.ticket != e.ticket || e.count > LastStep) return;
    if (now < e.last)
    {
        e.ticket = 0;
        return;
    }
    const double elapsed = now - e.last;
    Point delta;
    for (int k = 0; k < 3; ++k) delta[k] = origin[k] - e.origin[k];
    // Avoid drawing a chord across a teleport or a long gap in visibility.
    if (e.count && (elapsed > .15 || Dot(delta, delta) > 64*64))
    {
        e.ticket = 0;
        return;
    }
    while (e.count <= LastStep && e.start + e.count*Step <= now)
    {
        auto& sample = e.history[e.count % Samples];
        sample.time = e.start + e.count*Step;
        const float mix = elapsed > 0 ? float((sample.time - e.last) / elapsed) : 1.f;
        const float t = float(e.count*Step);
        const float fade = std::max(0.f, 1.f - t / float(Duration));
        const float beat = .5f + .5f*std::cos(t*19.f);
        const float pressure = fade * (.75f + .25f*beat*beat);
        const float phase = t*32.f + float(e.ticket % 17);
        const float side = std::sin(phase);
        const float lift = std::cos(phase*.77f);
        Point dir;
        for (int k = 0; k < 3; ++k)
        {
            sample.origin[k] = e.origin[k] + mix*delta[k];
            dir[k] = e.direction[k] + mix*(axis[k] - e.direction[k]);
        }
        sample.radius = (1.42f + 1.7f*pressure + .34f*side)*std::min(1.f, 3.f*fade);
        sample.phase = phase;
        for (int j = 0; j < Jets; ++j)
        {
            const float fork = j == 0 ? 0.f : (j == 1 ? -1.f : 1.f);
            const float speed = (22.f + 185.f*pressure)*(1.f - j*.145f);
            auto& v = sample.velocity[j];
            const float spread = pressure*(fork*40.f + 7.f*side);
            v[0] = speed*dir[0] - spread*dir[1] + pressure*(5.f*lift + fork*22.f*dir[2]);
            v[1] = speed*dir[1] + spread*dir[0] + pressure*(4.f*side - fork*28.f*dir[2]);
            v[2] = speed*dir[2] + pressure*(72.f + 9.f*lift - j*20.f);
        }
        // Give each bead a stable launch velocity. Never draw fresh random
        // values per frame or consume the game's weapon prediction RNG.
        unsigned seed = e.ticket*2789u + e.count*972663749u;
        auto random = [&seed] {
            seed = seed*1664525u + 1013904223u;
            return float(seed >> 8)*(1.f/16777216.f);
        };
        for (int j = 0; j < Droplets; ++j)
        {
            const float spread = (40.f + 33.f*j)*pressure;
            const float speed = .52f + .68f*random();
            for (int k = 0; k < 3; ++k)
                sample.spray[j][k] = sample.velocity[0][k]*speed + (random()-.5f)*spread;
        }
        sample.surface = e.count % 3 ? e.history[(e.count - 1) % Samples].surface : Contact(sample);
        ++e.count;
        ++counts.samples;
    }
    e.last = now;
    e.origin = origin;
    e.direction = axis;
}

// Each pair forms one cross section of a camera-facing strip. Duplicate
// endpoints separate strips so the complete effect needs just one draw.
struct Section
{
    Point position;
    float radius, phase;
};
struct Batch
{
    static constexpr int MaxStrip = 2*Samples + 4;
    static constexpr int MaxDrops = Droplets*Samples + Samples/3;
    std::array<Vertex, emitters.size() * (Jets*MaxStrip + MaxDrops*8)> vertices;
    unsigned size{};
    Point right{}, up{};

    void Append(const Section* path, unsigned n)
    {
        if (n < 2 || size + 2*n + 2 > vertices.size()) return;
        Point side = right;
        for (unsigned i = 0; i < n; ++i)
        {
            const auto& p = path[i];
            const auto& a = path[i ? i-1 : 0].position;
            const auto& b = path[std::min(i+1, n-1)].position;
            const Point delta{b[0]-a[0], b[1]-a[1], b[2]-a[2]};
            const float x = Dot(delta, right), y = Dot(delta, up);
            if (x*x + y*y > .0001f)
            {
                const float inv = 1.f/std::sqrt(x*x + y*y);
                Point next;
                for (int k = 0; k < 3; ++k) next[k] = (x*up[k] - y*right[k])*inv;
                // A turn along the sightline must not swap the two edges.
                if (i && Dot(next, side) < 0) for (auto& v : next) v = -v;
                side = next;
            }
            Vertex edge{};
            edge.normal[2] = 1;
            edge.uv[1] = p.phase;
            for (float sign : {-1.f, 1.f})
            {
                edge.uv[0] = sign;
                for (int k = 0; k < 3; ++k)
                    edge.position[k] = p.position[k] + sign*p.radius*side[k];
                if (!i && sign < 0 && size)
                {
                    vertices[size] = vertices[size - 1];
                    ++size;
                    vertices[size++] = edge;
                }
                vertices[size++] = edge;
            }
        }
    }
};
inline Batch batch;

inline void Splash(const Sample& s, float age, float depth)
{
    const auto& normal = s.surface.normal;
    // Find the time of impact along the parabola, then kick a thin streak
    // out of the surface. Evaluate by absolute age even after a frame drop.
    const float closing = Gravity*age*normal[2] - Dot(s.velocity[0], normal);
    const float root = closing*closing - 2.f*Gravity*normal[2]*depth;
    if (root <= 0) return;
    const float elapsed = 2.f*depth / (closing + std::sqrt(root));
    if (!(elapsed > 0 && elapsed < .17f && elapsed <= age)) return;
    const auto hit = Travel(s.origin, s.velocity[0], age - elapsed);
    Point velocity{62.f*std::cos(s.phase*4.f), 62.f*std::sin(s.phase*4.f), 0};
    const float bounce = 65.f - Dot(velocity, normal);
    for (int k = 0; k < 3; ++k) velocity[k] += normal[k]*bounce;
    const float width = s.radius*.36f*(1.f - elapsed/.17f);
    const Section drop[]{
        {Travel(hit, velocity, std::max(0.f, elapsed-.038f)), 0, s.phase},
        {Travel(hit, velocity, std::max(0.f, elapsed-.012f)), width, s.phase+.5f},
        {Travel(hit, velocity, elapsed), 0, s.phase+1}
    };
    batch.Append(drop, 3);
    ++counts.splashes;
}

inline void Scatter(const Sample& s, float age)
{
    if (age < .012f || age >= Flight) return;
    for (int i = 0; i < Droplets; ++i)
    {
        const auto& velocity = s.spray[i];
        const auto tip = Travel(s.origin, velocity, age);
        if (Dot(tip, s.surface.normal) < s.surface.distance) continue;
        const float size = s.radius*(.32f - .058f*i)*(1.f - age/Flight);
        const float length = std::min(age, .029f - .004f*i);
        const Section bead[]{
            {Travel(s.origin, velocity, age-length), 0, s.phase},
            {Travel(s.origin, velocity, age-length*.31f), size, s.phase+.4f},
            {tip, 0, s.phase+.65f}
        };
        batch.Append(bead, 3);
    }
}

inline void Stream(const Emitter& e, int jet, double now)
{
    Section path[Samples+1];
    unsigned n = 0;
    const auto& latest = e.history[(e.count - 1) % Samples];
    const float width = jet == 0 ? 1.f : (jet == 1 ? .52f : .35f);
    if (e.count <= LastStep && now == e.last && now > latest.time)
        path[n++] = {e.origin, latest.radius*width, latest.phase};
    for (unsigned i = 0; i < std::min(e.count, unsigned(Samples)); ++i)
    {
        const unsigned index = e.count - 1 - i;
        const auto& s = e.history[index % Samples];
        const float age = float(now - s.time);
        if (age > Flight + .17f) break;
        if (!jet) Scatter(s, age);
        auto position = Travel(s.origin, s.velocity[jet], age);
        const float depth = s.surface.distance - Dot(s.surface.normal, position);
        if (depth > 0)
        {
            if (!jet && index % 3 == 0) Splash(s, age, depth);
            if (n)
            {
                const auto& prev = path[n-1].position;
                const float above = Dot(prev, s.surface.normal) - s.surface.distance;
                if (above > 0)
                {
                    for (int k = 0; k < 3; ++k)
                        position[k] = prev[k] + (position[k]-prev[k])*above/(above+depth);
                    path[n++] = {position, s.radius*width*.48f, s.phase};
                }
                batch.Append(path, n);
                n = 0;
            }
            continue;
        }
        if (age > Flight) continue;
        // Pinch the fringe into separate ligaments. Cap the width at the
        // leading front and where fast ragdoll motion stretches the column.
        const float front = std::min(1.f, float(index)*.38f);
        const float breakup = std::min(1.f, age*(jet ? 9.f : 4.5f));
        const float wave = std::sin(s.phase*2.3f + jet*2.f) + .5f*std::cos(s.phase*5.1f);
        const float variation = 1.f + breakup*(wave*(jet ? .86f : .46f) - (jet ? .59f : .16f));
        float taper = (1.f - age/Flight)*front*std::max(0.f, variation);
        if (n)
        {
            const auto& prev = path[n-1].position;
            const Point gap{position[0]-prev[0], position[1]-prev[1], position[2]-prev[2]};
            const float length2 = Dot(gap, gap);
            if (length2 > 8.f*8.f) taper *= 64.f/length2;
            if (length2 > 13.f*13.f)
            {
                batch.Append(path, n);
                n = 0;
            }
        }
        path[n++] = {position, s.radius*width*taper, s.phase};
    }
    batch.Append(path, n);
}

inline void Build(double now, const float* world)
{
    batch.size = 0;
    batch.right = {world[0], world[4], world[8]};
    batch.up = {world[1], world[5], world[9]};
    for (auto& e : emitters)
    {
        if (!e.ticket) continue;
        if (now < e.last || now - e.last > Flight + .17)
        {
            e.ticket = 0;
            continue;
        }
        if (!e.count) continue;
        for (int j = Jets-1; j >= 0; --j) Stream(e, j, now);
    }
    if (batch.size)
    {
        ++counts.frames;
        counts.peakVertices = std::max(counts.peakVertices, batch.size);
    }
}
}
