// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../../../scenario/custom/action_hud_layout.hpp"
#include "../../../scenario/custom/ammo_enchant.hpp"
#include "../../../scenario/custom/death_ray.hpp"
#include <VGUI/ISurface.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace csol::client::preview
{
// A row under both phase notices keeps the preview independent of temporary
// status text. Narrow it only where a centered tip actually reaches its lane.
inline scenario::custom::ActionHudRect FxBounds(int width, int height, bool ranking = false,
    int lowerHudTop = 0, scenario::custom::ActionHudRect tip = {}, int titleWidth = 0, int titleHeight = 0,
    int rightLimit = 0) noexcept
{
    const auto phase = scenario::custom::PhaseLayout(width, height);
    if (!phase.width) return {};
    const int pad = phase.padding;
    const int limit = lowerHudTop > 0 && lowerHudTop < height ? lowerHudTop : height;
    const int minWidth = std::max(88, titleWidth + 4);
    const int minHeight = std::max(60, titleHeight * 5);
    const int bottom = std::min(limit, height - 188) - pad;
    const int notices = phase.y + phase.height + pad + 2 * (phase.fontHeight + 2 * pad);
    int y = std::max(notices, height * 3 / 10);
    const bool beside = ranking && y < damage_meter::Top + 195 + pad;
    const int edge = rightLimit > 0 ? std::min(width, rightLimit) : width;
    const int right = std::min(edge, width - (beside ? damage_meter::Width : 0)) - pad;
    const int left = width / 2 + 40 + pad;
    const int target = std::min({640, height * 5 / 12, right - left});
    int w = std::min(target, (bottom - y) * 2);
    if (tip.width && tip.x < right && tip.Right() + pad > right - w && tip.Bottom() + pad > y &&
        tip.y < y + std::max({68, minHeight, w / 2}))
    {
        const int besideTip = right - tip.Right() - pad;
        if (besideTip >= minWidth) w = besideTip;
        else
        {
            y = tip.Bottom() + pad;
            w = std::min(target, (bottom - y) * 2);
        }
    }
    if (w >= minWidth && bottom - y >= minHeight)
        return {right - w, y, w, std::min(bottom - y, std::max({68, minHeight, w / 2}))};

    // At 360p the buy banner and weapon rows leave no usable middle lane,
    // even when no stamina, card or tip is currently visible. Fit above
    // the phase panel, clear of the score, boss background and abilities.
    const int halfBoss = int(height * .377f);
    const int bossRight = width / 2 + std::max(halfBoss, width * 578 / 1024 - halfBoss) - 21;
    const int upperLeft = std::max(bossRight, width / 2 + 165) + pad;
    const int h = std::min({phase.y - 4, limit - 4, damage_meter::Top - 4});
    w = std::min(edge - pad - upperLeft, h * 2);
    if (h < minHeight) return {};
    if (w >= minWidth) return {edge - pad - w, 2, w, h};

    // The ability row grows with width, even in a very short window.
    // Keep its full span free by using the gap between radar and score.
    const int scoreLeft = std::min(edge, width / 2 - std::max(165, halfBoss + 24)) - pad;
    const int radarRight = (width < 640 ? 64 : 128) + pad;
    w = std::min(scoreLeft - radarRight, h * 2);
    if (w < minWidth) return {};
    return {scoreLeft - w, 2, w, h};
}

namespace detail
{
using Tint = std::uint32_t;
inline constexpr Tint White = 0xfaffff, Gold = 0xffdf92;
struct Pt
{
    float x, y;
    constexpr Pt operator+(Pt p) const noexcept { return {x + p.x, y + p.y}; }
    constexpr Pt operator-(Pt p) const noexcept { return {x - p.x, y - p.y}; }
    constexpr Pt operator*(float s) const noexcept { return {x * s, y * s}; }
};

inline constexpr auto Unit = [] {
    std::array<Pt, 32> v{};
    Pt p{1, 0};
    for (auto& point : v)
    {
        point = p;
        p = {p.x * .98078528f - p.y * .19509032f, p.x * .19509032f + p.y * .98078528f};
    }
    return v;
}();

inline float Saturate(float t) noexcept { return std::clamp(t, 0.f, 1.f); }
inline float Cycle(float t) noexcept { return t - std::floor(t); }
inline float Wave(float t) noexcept { return 1.f - std::abs(2.f * Cycle(t) - 1.f); }
inline float Travel(float t) noexcept { const float v = 1.f - Saturate(t); return 1.f - v * v; }
inline Pt Between(Pt a, Pt b, float t) noexcept { return a + (b - a) * t; }
inline Pt Orbit(float angle) noexcept { return {std::cos(angle), std::sin(angle)}; }

// Logical range 320 x 160. The first 32 rows belong to the caller's label.
// Batched paths and a single cached brush. No texture or world-render state.
struct Canvas
{
    vgui::ISurface& surface;
    scenario::custom::ActionHudRect box;
    float opacity;
    Tint ink{};
    int alpha{-1};

    int X(float u) const noexcept { return box.x + int(u * (box.width / 320.f) + .5f); }
    int Y(float v) const noexcept { return box.y + int(v * (box.height / 160.f) + .5f); }

    bool Brush(Tint c, float a) noexcept
    {
        const int value = int(std::min(255.f, a) * opacity + .5f);
        if (value <= 0) return false;
        if (value != alpha || c != ink)
        {
            surface.DrawSetColor((c >> 16) & 255, (c >> 8) & 255, c & 255, value);
            ink = c;
            alpha = value;
        }
        return true;
    }
    void Rect(float x, float y, float w, float h, Tint c, float a) noexcept
    {
        if (!Brush(c, a)) return;
        int l = X(x), t = Y(y);
        surface.DrawFilledRect(l, t, std::max(l + 1, X(x + w)), std::max(t + 1, Y(y + h)));
    }
    void Line(Pt p, Pt q, Tint c, float a) noexcept
    {
        if (Brush(c, a)) surface.DrawLine(X(p.x), Y(p.y), X(q.x), Y(q.y));
    }
    template<class... T>
    void Path(Tint c, float a, T... p) noexcept
    {
        if (!Brush(c, a)) return;
        int x[]{X(p.x)...}, y[]{Y(p.y)...};
        surface.DrawPolyLine(x, y, int(sizeof...(T)));
    }
    void Ring(Pt p, float rx, float ry, Tint c, float a, float tilt = 0) noexcept
    {
        if (!Brush(c, a)) return;
        int x[33], y[33];
        const int stride = rx < 12 && ry < 12 ? 4 : rx < 24 && ry < 24 ? 2 : 1;
        int count = 0;
        for (int i = 0; i <= 32; i += stride)
        {
            Pt v = Unit[i & 31];
            x[count] = X(p.x + v.x * rx);
            y[count++] = Y(p.y + v.y * ry + v.x * tilt);
        }
        surface.DrawPolyLine(x, y, count);
    }
    // Cross overlapping translucent strips to soften a glow without a texture,
    // an offscreen surface or a per-pixel raster pass. Draw outer layers first.
    void Glow(Pt p, float width, float height, Tint c, float gain) noexcept
    {
        for (int i = 0; i < 9; ++i)
        {
            const float r = (18 - 2 * i) / 18.f;
            const float s = r * ((i & 1) ? .68f : .39f);
            const float a = gain * (.76f + i * .54f);
            Rect(p.x - width * r, p.y - height * s, width * (2 * r), height * (2 * s), c, a);
            Rect(p.x - width * s, p.y - height * r, width * (2 * s), height * (2 * r), c, a);
        }
    }
    void Star(Pt p, float size, Tint c, float a = 255) noexcept
    {
        const float r = size * .32f;
        Rect(p.x - r, p.y - r, 2 * r, 2 * r, c, a * .33f);
        Rect(p.x - size, p.y - .8f, 2 * size, 1.6f, c, a);
        Rect(p.x - .7f, p.y - size * .88f, 1.4f, size * 1.76f, c, a);
        Rect(p.x - 1.25f, p.y - 1.25f, 2.5f, 2.5f, White, a);
    }
    void Beam(Pt a, Pt b, Tint c, float strength = 1) noexcept
    {
        const Pt d = std::abs(b.x - a.x) > std::abs(b.y - a.y) ? Pt{0, 1} : Pt{1, 0};
        Line(a - d, b - d, c, strength * 175);
        Line(a + d, b + d, c, strength * 220);
        Line(a, b, White, strength * 250);
    }
    void Spray(Pt p, float u, Tint c, float radius, int count = 8) noexcept
    {
        if (u < 0 || u >= 1) return;
        for (int i = 0; i < count; ++i)
        {
            const Pt v = Unit[(i * 13 + 1) & 31];
            const float r = radius * (.68f + .1f * (i % 4));
            const Pt d{v.x * r, v.y * (.63f * r)};
            Line(p + d * Travel(u * .75f), p + d * Travel(u), c, (1 - u * u) * 244);
        }
    }
    void Plate(Pt p, Tint c, float lit = 0) noexcept
    {
        Rect(p.x - 8, p.y - 12, 16, 24, 0x6c8597, 71);
        Rect(p.x - 8, p.y - 12, 16, 24, c, lit * 128);
        Path(0xa2bac7, 140, p + Pt{-4,-15}, p + Pt{4,-15}, p + Pt{9,-10}, p + Pt{9,10},
            p + Pt{4,15}, p + Pt{-4,15}, p + Pt{-9,10}, p + Pt{-9,-10}, p + Pt{-4,-15});
        Ring(p, 5, 5, lit > .1f ? c : 0x9cb2c4, 187);
        Rect(p.x - 1, p.y - 1, 2, 2, White, 182);
    }
    void Range(float seconds, Tint c) noexcept
    {
        Rect(0, 0, 320, 160, 0x09111b, 234);
        Rect(0, 0, 320, 31, 0x273745, 94);
        Rect(0, 30, 320, 1, 0xb1c9df, 32);
        for (int i = -3; i <= 3; ++i)
            Line({160 + i * 26.f, 115}, {160 + i * 47.f, 143}, 0x7790a7, 40);
        for (float y : {115.f, 121.f, 130.f, 143.f}) Line({11, y}, {309, y}, 0x7790a7, 40);
        // Side view of a test barrel. The slot is the origin of all traces.
        Rect(9, 82, 15, 10, 0x53626c, 214);
        Rect(9, 82, 15, 2, 0xbacbdb, 154);
        Rect(22, 80, 4, 14, 0x9fb6c9, 205);
        Rect(26, 84, 2, 6, c, 236);
        Rect(0, 157, 320, 3, 0x435061, 164);
        Rect(0, 157, std::max(1.f, seconds * (320.f / 2.4f)), 3, c, 232);
    }
};

inline constexpr Pt Muzzle{28, 87};

struct Demo
{
    Canvas& v;
    float t; // elapsed seconds since the first contact
    Pt hit;
    Tint main, accent;

    void Arc() const noexcept
    {
        Pt prior = hit;
        constexpr Pt links[]{{170, 61}, {226, 105}, {285, 66}};
        for (int i = 0; i < 3; ++i)
        {
            const Pt next = links[i];
            const float u = t - .19f * i;
            v.Plate(next, 0x61dcff, u >= 0 ? .77f : 0);
            if (u >= 0)
            {
                const float y = int(u * 12) % 2 ? 11.f : -10.f;
                const Pt d = (next - prior) * Travel(u * 8);
                const Pt p = prior + d * .33f + Pt{0, y};
                const Pt q = prior + d * .67f - Pt{0, y * .72f};
                const float a = 134 + 120 * Wave(u * 3);
                v.Glow(prior + d, 19, 22, 0x24a6ff, a * .022f);
                v.Path(0x61dcff, a, prior, p, q, prior + d);
                v.Path(0xd8faff, a, prior, p + Pt{2, -2}, q + Pt{-1, 2}, prior + d);
                v.Line(q, q + Pt{-9, -y}, main, a * .65f);
                v.Path(main, a * .7f, prior, p + Pt{1, 2}, q + Pt{1, 2}, prior + d);
                v.Star(prior + d, 6, 0x61dcff);
            }
            prior = next;
        }
        if (t > .58f)
        {
            const float amp = Wave((t - .58f) * 2.2f);
            const Pt elbow{269 + amp * 11, 54};
            v.Path(0xd8faff, 255 * amp, Pt{290, 37}, elbow, Pt{288, 51}, prior);
            v.Spray(prior, amp, 0x61dcff, 26);
        }
    }

    void Ice() const noexcept
    {
        const float rise = Travel(t * 1.6f);
        const float shatter = Travel((t - 1.33f) * 1.6f);
        for (int i = -3; i <= 3; ++i)
        {
            const Pt d{float(i * 11), -float(34 + 15 * ((i + 4) & 1) - i * i * 2)};
            const Pt base = hit + Pt{i * 4.f, 14} + d * shatter * .78f + Pt{0, 19 * shatter};
            const Pt top = base + d * (rise * (1 - .43f * shatter));
            const Pt joint = Between(top, base, .45f);
            const Pt left = joint - Pt{6, -2}, right = joint + Pt{5, -2};
            v.Path(0x48beff, 189, base, joint - Pt{3, 0}, top);
            v.Path(0x48beff, 169, base, joint + Pt{3, 0}, top);
            v.Path(main, 246, base, left, top, right, base);
            v.Line(base, top, 0xa9f5ff, 210);
            v.Path(White, 240, left, top, joint);
            v.Star(top, 3 + 3 * Wave(t + i * .36f), accent, 208);
        }
        v.Ring(hit + Pt{0, 17}, 42 + 54 * shatter, 8 + 16 * shatter, 0xa9f5ff, 211 - 96 * shatter);
        v.Spray(hit, shatter, White, 66);
    }

    void Acid() const noexcept
    {
        for (int i = 0; i < 10; ++i)
        {
            const float u = Cycle(t * (.68f + (i % 3) * .31f) + i * .31f);
            const float x = hit.x + ((i * 29) % 61 - 30) * (.55f + .67f * u);
            const float y = hit.y - 22 + 59 * u * u;
            v.Rect(x - 1, y - 15 * u, 2, 15 * u + 1, main, 156);
            v.Rect(x - 2, y, 4, 4, accent, 242);
            if (u > .73f) v.Ring({x, 126}, 3 + 31 * (u - .73f), 3, main, 166);
        }
        for (int i = -2; i <= 2; ++i)
        {
            const float u = Cycle(t + i * .36f);
            v.Ring(hit + Pt{i * 15.f, 32 - u * 28}, 11 + 10 * u, 8 + 9 * u, 0x8bff1e, 134 * (1 - u));
        }
        v.Ring(hit + Pt{0, 40}, 57, 5, main, 167);
    }

    void Blast(Pt p, float u, float scale) const noexcept
    {
        if (u < 0 || u >= 1) return;
        const float f = Travel(u);
        const float r = scale * (.32f + .68f * f);
        const float glow = 1.f - u * u;
        v.Glow(p, 1.44f * r, r, 0xff5011, glow * 13);
        v.Spray(p, u, 0xffc365, scale * 1.76f, 10);
        for (int i = 0; i < 6; ++i)
        {
            const Pt n = Unit[(i * 5 + 2) & 31];
            const Pt q = p + Pt{n.x, n.y * .75f} * (.72f * r);
            v.Ring(q, .44f * r, .36f * r, 0xff5321, glow * 220);
            v.Rect(q.x - 2, q.y - 2, 4, 4, 0xffde62, glow * 253);
        }
        v.Star(p, r * .92f, 0xff721a, glow * 236);
        v.Star(p, r * .54f, Gold, glow * 243);
        v.Ring(p, r * 1.52f, r * .76f, Gold, glow * 176);
    }

    void Gravity() const noexcept
    {
        const float collapse = Travel((t - 1.39f) * 2.8f);
        const float r = (11 + 10 * Travel(t * 2.8f)) * (1 - collapse);
        v.Glow(hit, 89, 41, 0x8e36ff, 4 + Wave(t * 2) * 1.8f);
        for (int i = 0; i < 7; ++i)
        {
            const float u = Cycle(t * .95f + i / 7.f);
            const Pt d = Orbit(6 * t + i * 2.4f);
            const Pt p = hit + Pt{d.x * 4, d.y * 1.64f - d.x} * (r * (1 - u));
            v.Line(p, hit, 0x9e49ff, 130);
            v.Star(p, 3 + u * 3, accent);
        }
        v.Ring(hit, 3.8f * r, .62f * r, main, 185, -r * .82f);
        v.Ring(hit, 3.3f * r, .52f * r, 0xe6acff, 246, -r * .75f);
        // Opaque central shadow covers the far side of the disk.
        for (int i = 0; i < 6; ++i)
        {
            const Pt n = Unit[unsigned(i + 2)];
            v.Rect(hit.x - r * n.x, hit.y - r * n.y, 2 * r * n.x, 2 * r * n.y, 0x070612, 255);
        }
        v.Ring(hit, r, r, accent, 221);
        v.Ring(hit, r + 3, r + 3, main, 156);
        v.Line(hit + Pt{-2, .42f} * r, hit + Pt{2, -.42f} * r, 0xe6acff, 243);
        if (collapse > 0)
        {
            v.Glow(hit, 72, 32, 0xd0a0ff, 4 + 7 * (1.f - collapse));
            v.Ring(hit, 80 * collapse, 39 * collapse, 0xe6acff, 231);
            v.Star(hit, 31 - 21 * collapse, White, 242);
            v.Spray(hit, Travel((t - 1.39f) * 1.56f), accent, 75);
        }
    }

    void Refund() const noexcept
    {
        const float u = Cycle(t * 1.03f);
        v.Ring(hit, 15 + u * 46, 9 + u * 22, 0xff2e4c, 245 - 136 * u);
        v.Spray(hit, u, main, 54);
        const Pt p = Between(hit, Muzzle, Travel(u)) - Pt{0, 135 * u * (1 - u)};
        v.Glow(p, 21, 14, Gold, 4.5f);
        v.Beam(hit, p, Gold, .83f);
        v.Rect(p.x - 9, p.y - 3, 15, 6, Gold, 230);
        v.Rect(p.x - 8, p.y - 2, 12, 2, White, 252);
        v.Rect(p.x + 7, p.y - 4, 2, 8, 0xffb035, 250);
        v.Star(p - Pt{10, 0}, 5, accent);
    }

    void Siphon() const noexcept
    {
        for (int i = 0; i < 11; ++i)
        {
            const float u = Cycle(t * .92f + i / 11.f);
            const float arc = ((i * 17) % 39 - 19) * 8.f;
            const auto point = [&](float q) { return Between(hit, Muzzle, q) + Pt{0, q * (1 - q) * arc}; };
            const Pt p = point(u);
            v.Line(p, point(Saturate(u - .14f)), 0xec2346, 214);
            v.Rect(p.x - 2, p.y - 2, 4, 4, 0xff3556, 247);
            v.Rect(p.x - 1, p.y - 1, 2, 2, accent, 233);
        }
        v.Glow(Muzzle, 22, 29, 0xff1939, 6);
        v.Star(Muzzle, 10 + Wave(t * 3) * 12, 0xff324f);
    }

    void Pact() const noexcept
    {
        const float u = Wave(t * 1.36f);
        v.Glow(Between(Muzzle, hit, .5f), 90, 21, 0xff1532, 4);
        v.Beam(Muzzle, hit, 0x9e0b1c, .59f + u * .36f);
        for (int i = 0; i < 8; ++i)
        {
            const Pt p = Between(Muzzle, hit, .18f + i * .104f);
            const float len = (12 + 25 * Wave(t * 1.36f - i * .15f)) * (i % 2 ? 1.f : -1.f);
            const Pt tip = p + Pt{20, len};
            v.Path(0xcc1733, 255, p - Pt{5, 0}, tip, p + Pt{7, 0});
            v.Line(p, tip, accent, 255);
        }
        v.Star(hit, 10 + 8 * u, accent);
        v.Ring(Muzzle, 16, 22, 0xff3154, 187);
    }

    void Fire() const noexcept
    {
        const Pt base = hit + Pt{0, 32};
        v.Glow(base - Pt{0, 15}, 85, 40, 0xff5311, 8);
        v.Ring(base, 70, 9, 0xff7324, 190);
        for (int i = -4; i <= 4; ++i)
        {
            const float u = Cycle(t * 1.52f + i * .39f);
            const float h = (74 - i * i * 2.f) * (.6f + Wave(u) * .4f);
            const Pt p = base + Pt{i * 13.f, -2 + (i % 2) * 3.f};
            const Pt tip = p + Pt{17 * u - 7, -h};
            v.Path(0xff7324, 226, p - Pt{7, 0}, p - Pt{3, .56f * h}, tip,
                p + Pt{8, -.3f * h}, p + Pt{7, 0});
            v.Path(accent, 252, p - Pt{4, 0}, p + Pt{2, -.51f * h}, p + Pt{4, 0});
            v.Rect(p.x - 3, p.y - h * .55f, 7, h * .55f, 0xff5921, 126);
            v.Rect(p.x - 1, p.y - h * .39f, 3, h * .39f, 0xffad21, 193);
            v.Rect(p.x + 4 + 7 * u, p.y - h - 8 * u, 2, 3, Gold, 243 - 144 * u);
        }
        v.Rect(base.x - 57, base.y - 1, 114, 2, accent, 232);
    }

    void Plague() const noexcept
    {
        const Pt pool = hit + Pt{0, 30};
        v.Glow(pool - Pt{0, 16}, 83, 43, 0x34e137, 5);
        v.Ring(pool, 76, 19, 0x40d463, 226);
        v.Ring(pool, 70, 14, main, 168);
        for (int i = -3; i <= 3; ++i)
        {
            const float u = Cycle(t * .81f + i * .27f);
            const float r = 14 + 11 * u;
            const Pt p = pool + Pt{i * 16.f, -7 - 26 * u};
            v.Ring(p, r, r * .92f, main, 196 - 117 * u);
            v.Ring(p, r - 4, r * .92f - 4, main, 96 - 55 * u);
        }
        for (int i = 0; i < 10; ++i)
        {
            const float u = Cycle(t * .75f + i * .63f);
            const Pt p = pool + Pt{float((i * 37) % 110 - 55) + Wave(u) * 5, -71 * u};
            const float r = 2.f + (i % 4) + u;
            v.Ring(p, r, r, accent, 222);
            v.Rect(p.x - r * .54f, p.y - r * .54f, 2, 2, White, 197);
        }
    }

    void Holy() const noexcept
    {
        const float u = Cycle(t * 1.18f);
        const float r = 34 + 11 * Wave(u);
        v.Glow(hit, 82, 45, 0xffde81, 6.2f);
        v.Ring(hit, r * 1.8f, r * .75f, 0xfff2a6, 227);
        v.Ring(hit, r * 1.8f + 4, r * .75f + 4, main, 125);
        for (int i = 0; i < 16; ++i)
        {
            const Pt d = Unit[i * 2];
            const Pt ray{d.x * 1.75f, d.y};
            v.Line(hit + ray * 14, hit + ray * (r * (i & 1 ? .64f : 1.f)), main, 192);
        }
        v.Rect(hit.x - 81, hit.y - 1, 162, 2, accent, 170);
        v.Star(hit, 39 + 10 * Wave(u), 0xfff2a6, 244);
        v.Star(hit, 22, White);
        v.Ring(hit, 12 + u * 31, 12 + u * 31, White, 228 * (1 - u));
    }

    void Midas() const noexcept
    {
        for (int i = 0; i < 9; ++i)
        {
            const float u = Cycle(t * .92f + i * .311f);
            const Pt d{float((i * 47) % 161 - 80), 189 * u - 161 - 7 * (i % 3)};
            const Pt p = hit + d * u + Pt{0, 9};
            const float w = 1 + Wave(u * 1.5f) * 6;
            v.Line(p - d * .09f, p, main, 115);
            v.Rect(p.x - w * .66f, p.y - 5, 1.32f * w, 10, 0xffab13, 150);
            v.Ring(p, w, 8, 0xffb428, 245);
            v.Ring(p - Pt{1, 1}, w * .7f, 6, accent, 245);
            v.Rect(p.x - 1, p.y - 3, 2, 6, main, 240);
            if (i % 3 == 0) v.Star(p - Pt{w, 6}, 4, accent, 225);
        }
        v.Star(hit + Pt{0, 12}, 8 + 7 * Wave(t * 3), 0xffce36);
    }

    void Heal() const noexcept
    {
        const float u = Cycle(t * .94f);
        const Pt base = hit + Pt{0, 29};
        v.Ring(base, 60, 15, 0x2effc6, 211);
        v.Ring(base - Pt{0, u * 58}, 60, 15, main, 161 * (1 - u));
        for (int i = 0; i < 8; ++i)
        {
            const float q = Cycle(i * .27f + t * .72f);
            const Pt p = base + Pt{float((i * 47) % 104 - 52), -68 * q};
            const float r = 3 + 4 * Wave(q);
            v.Rect(p.x - r, p.y - 1.5f, 2 * r, 3, main, 237);
            v.Rect(p.x - 1.5f, p.y - r, 3, 2 * r, accent, 248);
        }
        v.Rect(hit.x - 12, hit.y - 4, 24, 8, accent, 255);
        v.Rect(hit.x - 4, hit.y - 12, 8, 24, White, 255);
    }

    void Lock() const noexcept
    {
        const float pulse = Wave(t * 1.68f);
        const float r = 25 + 12 * (1 - Travel(t * 2.4f)) + 4 * pulse;
        v.Ring(hit, r, r, 0xff7a00, 238);
        v.Ring(hit, r - 3, r - 3, main, 109);
        for (int i = 0; i < 4; ++i)
        {
            const Pt n = Unit[i * 8], m{-n.y, n.x};
            v.Line(hit + n * (r - 10), hit + n * (r + 6), accent, 230);
            const Pt p = hit + (n + m) * (r - 1);
            v.Path(0xff7a00, 236, p - n * 12, p, p - m * 12);
        }
        const Pt p = hit - Pt{0, 21 + 5 * pulse};
        v.Path(accent, 255, p - Pt{6, 5}, p, p + Pt{6, -5});
        v.Star(hit, 5 + 4 * pulse, accent);
    }

    void Shock() const noexcept
    {
        const float u = Cycle(t * .98f);
        for (int i = 0; i < 3; ++i)
        {
            const float q = Saturate(u * 1.48f - i * .19f);
            const float r = 13 + 78 * Travel(q);
            v.Ring(hit, r, r * .46f, 0xb8d4ff, 235 - 178 * q);
            v.Ring(hit, r - 3, r * .46f - 2, accent, 151 - 118 * q);
        }
        for (float sign : {-1.f, 1.f})
        {
            const Pt p = hit + Pt{sign * (36 + 59 * Travel(u)), -22 * Wave(u)};
            v.Plate(p, main, 1 - u);
            for (int i = -1; i <= 1; ++i)
            {
                const Pt edge = p + Pt{-12 * sign, i * 7.f};
                v.Line(edge, edge - Pt{sign * (17 + 8 * Wave(u)), 0}, accent, 181);
            }
        }
    }

    void Bounce() const noexcept
    {
        constexpr Pt path[]{{88, 87}, {149, 46}, {224, 131}, {286, 81}};
        v.Rect(119, 43, 60, 3, 0x94b7c3, 164);
        v.Rect(194, 131, 60, 3, 0x94b7c3, 164);
        v.Plate(path[3], main, Saturate((t - 1.43f) * 5));
        for (int i = 0; i < 3; ++i)
        {
            const float u = t * 1.94f - i;
            if (u <= 0) break;
            const Pt p = Between(path[i], path[i + 1], Saturate(u));
            v.Beam(path[i], p, 0xb8ffef, u < 1.04f ? 1.f : .64f);
            v.Spray(path[i], u, main, 19);
            v.Star(p, 6 + 3 * Wave(u), main);
        }
    }

    void Pierce() const noexcept
    {
        for (int i = 1; i <= 2; ++i)
        {
            const Pt p = hit + Pt{73.f * i, 0};
            const float q = t - i * .48f;
            v.Plate(p, main, Saturate(q * 4));
            v.Spray(p, q, accent, 36);
            if (q > 0) v.Ring(p, 8, 23 + 5 * Wave(q), accent, 188);
        }
        const Pt p = Between(hit, {299, hit.y}, Saturate(t * .74f));
        v.Beam(hit, p, 0x3366ff);
        for (float dy : {-4.f, 4.f})
            v.Line(hit + Pt{0, dy}, p + Pt{0, dy}, 0x80d4ff, 104 + 90 * Wave(t * 3));
        v.Star(p, 10, accent);
    }

    void Split() const noexcept
    {
        const float u = Cycle(t * .96f);
        for (int i = -4; i <= 4; ++i)
        {
            const Pt d{158.f - 2 * i * i, 11.f * i};
            const Pt p = hit + d * Travel(u);
            v.Line(hit, hit + d, main, 98);
            v.Line(hit + d * (Travel(u) * .63f), p, 0xffae73, 255);
            v.Rect(p.x - 3, p.y - 1, 6, 2, accent, 251);
            if (i % 2 == 0) v.Star(p, 5, 0xffae73);
        }
    }

    void Execute() const noexcept
    {
        for (int i = 0; i < 2; ++i)
        {
            const Pt d{i ? 55.f : -55.f, 42};
            const float u = Saturate((t - i * .17f) * 4.4f);
            const Tint c = i ? 0xff2a6d : 0xc560ff;
            const Pt a = hit - d, b = hit + d * (2 * u - 1);
            const Pt side{6, i ? -4.f : 4.f};
            v.Beam(a, b, c, .68f + Wave(t * 1.7f) * .32f);
            v.Path(c, 203, a, Between(a, b, .5f) + side, b, Between(a, b, .5f) - side, a);
            v.Star(Between(a, b, Cycle(t * 1.8f)), 9, c);
        }
        v.Spray(hit, Cycle(t * 1.38f), accent, 63);
    }

    void Final() const noexcept
    {
        const float u = Cycle(t * 1.46f);
        const float a = 1 - u * .64f;
        v.Rect(Muzzle.x, Muzzle.y - 6, hit.x - Muzzle.x, 12, main, 125 * a);
        v.Rect(Muzzle.x, Muzzle.y - 2, hit.x - Muzzle.x, 4, 0xff6a18, 245 * a);
        v.Line(Muzzle, hit, White, 212 * a);
        v.Glow(Muzzle, 27, 31, 0xff8a18, 7 * a);
        v.Star(Muzzle, 12 + 13 * a, accent);
        for (float sign : {-1.f, 1.f})
            v.Path(accent, 237 * a, Muzzle, Muzzle + Pt{40, 20 * sign}, Muzzle + Pt{23, 0});
        v.Star(hit, 14 + 19 * a, 0xff6a18);
        v.Spray(hit, u, Gold, 62, 14);
        v.Ring(hit, 14 + u * 38, 22 + u * 19, main, 182 * a);
    }

    void Overclock() const noexcept
    {
        const float cycle = t * (1.2f + 1.6f * t);
        const float u = Cycle(cycle);
        for (int i = 0; i < 3; ++i)
        {
            const Pt p = Between(Muzzle, hit, Cycle(u + i / 3.f));
            const float length = std::min(26 + t * 8, p.x - Muzzle.x);
            v.Rect(p.x - length, p.y - 1, length, 2, i == 1 ? accent : main, 228);
            v.Star(p, 5, White);
        }
        for (int i = 0; i < 5; ++i)
        {
            const Pt d = Unit[(i * 3 + 26) & 31] * (29 + Wave(u) * 16);
            const Pt p = Muzzle + d;
            const Pt bend{6, (int(cycle * 2) % 2 ? 8.f : -8.f)};
            v.Path(0xc552ff, 223, Muzzle, Muzzle + d * .38f + bend, p - d * .36f - bend, p);
        }
        v.Glow(Muzzle, 26, 31, 0xc552ff, 3.8f);
        v.Star(Muzzle, 8 + Wave(u) * 12, main);
        v.Spray(hit, u, main, 41);
    }

    void Beam() const noexcept
    {
        const float pulse = Wave(t * 1.8f);
        const float r = 5 + 4 * pulse;
        v.Rect(Muzzle.x, Muzzle.y - r, hit.x - Muzzle.x, 2 * r, main, 123);
        v.Rect(Muzzle.x, Muzzle.y - 4, hit.x - Muzzle.x, 8, 0x23ffda, 201);
        v.Rect(Muzzle.x, Muzzle.y - 1.5f, hit.x - Muzzle.x, 3, White, 252);
        for (int i = 0; i < 4; ++i)
        {
            const float q = Cycle(t * 1.25f + i * .25f);
            v.Ring(Between(Muzzle, hit, q), 6, 11 + q * 9, 0x80ffff, 192);
        }
        v.Star(hit, 18 + 14 * pulse, White);
        v.Ring(hit, 30 + 11 * pulse, 30 + 11 * pulse, 0x80ffff, 206);
        v.Spray(hit, Cycle(t * 2), accent, 58);
    }

    void Roulette() const noexcept
    {
        const float spin = Travel(t * .74f);
        const float win = Travel((t - 1.29f) * 2.1f);
        const int selected = int(spin * 48) & 15;
        v.Ring(hit, 31, 31, 0xbd5dff, 166);
        v.Ring(hit, 44, 44, 0xffd648, 181);
        for (int i = 0; i < 16; ++i)
        {
            const Pt d = Unit[i * 2];
            const Pt p = hit + d * 37;
            const Pt side{d.y * 4, -d.x * 4};
            const Tint c = i == selected ? 0xffd648 : i & 1 ? main : accent;
            v.Path(c, 220, p - side - d * 4, p + side - d * 4,
                p + side + d * 4, p - side + d * 4, p - side - d * 4);
            if (i == selected) v.Star(p, 7, Gold);
        }
        v.Star(hit, 8 + 16 * win, 0xffd648);
        if (win > 0)
        {
            v.Ring(hit, win * 85, win * 31, 0xffd648, 217);
            v.Ring(hit, win * 74, win * 35, 0xbd5dff, 192);
            v.Spray(hit, (t - 1.29f) * 1.29f, Gold, 66);
        }
    }

    void Bomb() const noexcept
    {
        if (t >= 2.1f - .30f)
        {
            const float u = (t - (2.1f - .30f)) / .36f;
            Blast(hit, u, 41);
            v.Ring(hit, 98 * Travel(u), 42 * Travel(u), 0xff6516, 237);
            return;
        }
        const float remain = 1 - t / 1.8f;
        const float beat = t * (2 + 2 * t);
        const Tint c = int(beat) & 1 ? accent : 0xff3425;
        const float r = 29 + 6 * Wave(beat);
        v.Glow(hit, 34, 34, c, 3 + 2 * Wave(beat));
        v.Ring(hit, r, r, c, 185);
        for (int i = 0; i < 32; ++i)
        {
            const Pt n = Unit[(i + 24) & 31];
            v.Line(hit + n * 38, hit + n * 45, c, i < 32 * remain ? 255 : 39);
        }
        // Two hand-drawn digits keep the countdown independent of the HUD font.
        if (remain > .5f)
        {
            v.Rect(hit.x - 9, hit.y - 16, 18, 4, c, 255);
            v.Rect(hit.x + 5, hit.y - 12, 4, 12, c, 255);
            v.Rect(hit.x - 9, hit.y - 2, 18, 4, c, 255);
            v.Rect(hit.x - 9, hit.y + 2, 4, 10, c, 255);
        }
        else v.Rect(hit.x - 2, hit.y - 16, 5, 28, c, 255);
        v.Rect(hit.x - 9, hit.y + 12, 18, 4, c, 255);
    }

    void Draw(int id) const noexcept
    {
        const bool impact = t >= 0;
        const Pt p = Between(Muzzle, hit, Saturate(1 + t / .30f));
        if (!impact || (id != 24 && id != 5 && id != 11))
            v.Plate(hit, main, impact ? 1.f - .76f * Saturate(t * 2) : 0);
        v.Line(Muzzle, p, main, impact ? 88 : 211);
        if (!impact)
        {
            v.Glow(p, 23, 15, main, 6);
            v.Beam({std::max(Muzzle.x, p.x - 47), p.y}, p, main);
            v.Star(p, 8, accent);
            v.Star(Muzzle, 5 - 32 * t, main, -816 * t);
            return;
        }
        if (id != 4 && id != 5 && id != 9 && id != 10 && id != 11 && id != 24)
            v.Glow(hit, 42, 39, main, 2.5f + 1.6f * Wave(t * 1.6f));
        switch (id)
        {
        case 1: Arc(); break;
        case 2: Ice(); break;
        case 3: Acid(); break;
        case 4:
            Blast(hit, t / 1.24f, 41);
            Blast(hit + Pt{-68, -12}, (t - .77f) / 1.03f, 31);
            Blast(hit + Pt{66, 14}, (t - 1.16f) / 1.19f, 29);
            break;
        case 5: Gravity(); break;
        case 6: Refund(); break;
        case 7: Siphon(); break;
        case 8: Pact(); break;
        case 9: Fire(); break;
        case 10: Plague(); break;
        case 11: Holy(); break;
        case 12: Midas(); break;
        case 13: Heal(); break;
        case 14: Lock(); break;
        case 15: Shock(); break;
        case 16: Bounce(); break;
        case 17: Pierce(); break;
        case 18: Split(); break;
        case 19: Execute(); break;
        case 20: Final(); break;
        case 21: Overclock(); break;
        case 22: Beam(); break;
        case 23: Roulette(); break;
        case 24: Bomb(); break;
        case 25:
        {
            const float phase = Cycle(t * 2.f);
            const float radius = 2 + 2 * std::min(2, int(t * 2.f));
            const float alpha = 1 - phase;
            v.Rect(Muzzle.x, Muzzle.y - radius, 275, radius * 2, main, 184 * alpha);
            v.Rect(Muzzle.x, Muzzle.y - 1, 275, 2, White, 255 * alpha);
            v.Star(hit, 13 * alpha, accent);
            break;
        }
        case 26:
        {
            // Two separate impacts on one continuous catalogue beam.
            v.Rect(Muzzle.x, Muzzle.y - 1.2f, 275, 2.4f, main, 255);
            v.Star(Muzzle, 10, main, 225);
            v.Star(hit, 3 + Cycle(t * 10) * 3, accent, 230);
            const float phase = Cycle(t * 2);
            const float intensity = 1 - phase;
            if (t < 1)
            {
                const float r = 58 * Travel(phase * 3);
                for (const auto& axis : scenario::enchant::ray::Hex)
                    v.Beam(hit, hit + Pt{axis[0], axis[1]} * r, main, intensity);
            }
            else
            {
                const float r = 36 * Travel(phase * 2);
                v.Glow(hit, r, r, 0x18ff46, 32 * intensity);
                v.Spray(hit, phase, 0x7affe0, 53, 14);
                v.Ring(hit, r, r * .78f, 0x50ff81, 214 * intensity);
            }
            return;
        }
        }
        if (t < .34f)
        {
            v.Glow(hit, 57, 43, accent, 5 * (1 - t / .34f));
            v.Spray(hit, t / .34f, accent, 44);
            v.Star(hit, 18 - t * 40, accent, 255 - t * 708);
        }
    }
};
} // namespace detail

// The caller owns the local player's preview lifetime and current VGUI panel.
inline void DrawFx(int id, float seconds, const scenario::enchant::Style& style,
    vgui::ISurface* surface, scenario::custom::ActionHudRect bounds) noexcept
{
    if (!surface || !scenario::enchant::ValidId(id) || !(seconds >= 0 && seconds < 2.4f)) return;
    if (!bounds.width) return;
    detail::Canvas canvas{*surface, bounds, detail::Saturate((2.4f - seconds) * 5)};
    canvas.Range(seconds, style.primary);
    const float x = id == 1 ? 108 : id == 16 ? 88 : id == 17 ? 98 : id == 18 ? 115 :
        id == 20 || id == 21 || id == 22 ? 237 : 184;
    const detail::Demo demo{canvas, seconds - .30f, {x, detail::Muzzle.y}, style.primary, style.secondary};
    demo.Draw(id);
    surface->DrawSetColor(255, 255, 255, 255);
}

inline void DrawFx(int id, float seconds, int width, int height, const scenario::enchant::Style& style,
    vgui::ISurface* surface, bool ranking = false, int lowerHudTop = 0) noexcept
{
    DrawFx(id, seconds, style, surface, FxBounds(width, height, ranking, lowerHudTop));
}
} // namespace csol::client::preview
