// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace csol::client::preview::stage
{
// Texture indices address the supplied one-level RGBA8 atlas. Frame uv bounds
// point to texel centres to avoid neighbouring sprites bleeding at any scale.
struct Tile { float u0, v0, u1, v1; };
struct Point { float x, y, z; };
struct Corner { Point position, normal; float u, v; };
struct Sprite { std::vector<Tile> frames; };
struct Model { std::vector<Corner> triangles; };
struct Library
{
    std::vector<Sprite> sprites;
    std::vector<Model> models;
    std::vector<std::uint8_t> rgba;
    int width{}, height{};
    Tile white{};
};
using Reader = std::vector<std::byte>(*)(const char*);
bool Load(Library& out, Reader read) noexcept;

// Clip-space xyzw with GL's bottom-left origin, then atlas uv, then linear
// RGB radiance and opacity. Blending is ONE, ONE_MINUS_SRC_ALPHA. Sprites
// use zero output alpha for additive blending. RGB inputs are premultiplied.
struct Vertex { float x, y, z, w, u, v, r, g, b, a; };
inline constexpr int MaxVertices = 65536;
struct DrawList
{
    Vertex triangles[MaxVertices];
    int solid{}, count{};
};
bool Compose(DrawList& out, const Library& media, int id, float seconds,
    unsigned primary, unsigned secondary) noexcept;
} // namespace csol::client::preview::stage
