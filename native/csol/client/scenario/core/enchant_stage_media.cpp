// SPDX-License-Identifier: GPL-3.0-or-later
#include "enchant_stage.hpp"
#include "../../../scenario/custom/enchant_stage_files.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <iterator>
#if defined(__AVX2__)
#include <immintrin.h>
#endif
#include <type_traits>
#include <utility>

namespace csol::client::preview::stage
{
namespace
{
namespace files = ::csol::scenario::enchant::stage_files;
using Bytes = std::span<const std::byte>;
using Blob = std::vector<std::byte>;
constexpr auto Sprites = std::size(files::SpritePaths);
constexpr auto Models = std::size(files::ModelPaths);
static_assert(Sprites == std::size(files::SpriteWidths) && Sprites == std::size(files::SpriteHeights)
           && Sprites == std::size(files::SpriteFrames));
static_assert(std::endian::native == std::endian::little && sizeof(int) == 4 && sizeof(Point) == 12);
constexpr int Side = 4096;
constexpr int MaxTiles = 2048;
constexpr std::size_t PaletteBytes = 256 * 3;

struct Invalid {};
void Require(bool valid)
{
    if (!valid) throw Invalid{};
}

Bytes Take(Bytes& input, std::size_t n)
{
    Require(n <= input.size());
    const auto result = input.first(n);
    input = input.subspan(n);
    return result;
}

// IDSP's first frame is not word aligned. Never alias file storage as a
// host struct. The little-endian fields are copied to aligned local values.
template<class T = int>
T Get(Bytes data, std::size_t offset)
{
    static_assert(std::is_trivially_copyable_v<T>);
    Require(offset <= data.size() && sizeof(T) <= data.size() - offset);
    T value;
    std::memcpy(&value, data.data() + offset, sizeof(T));
    return value;
}

struct Image
{
    Bytes pixels, palette;
    int w, h;
    Tile* tile;
    std::size_t order;
};

struct Inputs
{
    // Retain only original indexed data until expansion. File buffers and
    // result frame vectors are never resized under the borrowed spans.
    std::array<Blob, Sprites + Models> blobs;
    std::vector<Image> images;
    std::size_t bytes{}, pixels{}, corners{};

    Bytes Fetch(Reader read, std::size_t index, const char* path)
    {
        auto& file = blobs[index];
        file = read(path);
        Require(!file.empty() && file.size() <= 4 * 1024 * 1024 && file.size() <= 24 * 1024 * 1024 - bytes);
        bytes += file.size();
        return file;
    }

    void Add(Bytes indices, Bytes colors, int w, int h, Tile& tile)
    {
        Require(images.size() < MaxTiles && indices.size() <= Side * Side - 1 - pixels);
        pixels += indices.size();
        images.push_back({indices, colors, w, h, &tile, images.size()});
    }
};

void ReadSprite(Inputs& input, Sprite& sprite, Bytes data, std::size_t index)
{
    const auto header = Take(data, 40);
    const int w = Get(header, 20), h = Get(header, 24), count = Get(header, 28);
    const float radius = Get<float>(header, 16);
    const bool smoke = index + 1 == files::Smoke;
    Require(Get(header, 0) == 0x50534449 && Get(header, 4) == 2 && Get(header, 8) == 2 &&
            Get(header, 12) == (smoke ? 2 : 1));
    Require(w == files::SpriteWidths[index] && h == files::SpriteHeights[index] && count == files::SpriteFrames[index]);
    Require(w > 0 && w <= 1024 && h > 0 && h <= 1024 && count > 0 && count <= 256);
    Require(std::isfinite(radius) && radius >= 0 && std::isfinite(Get<float>(header, 32))
        && Get<unsigned>(header, 36) <= 1 && Get<std::uint16_t>(Take(data, 2), 0) == 256);
    const auto colors = Take(data, PaletteBytes);
    // TE_SMOKE uses the index for opacity. A linear grey ramp lets the
    // preview sample exactly the same coverage through its existing atlas.
    if (smoke)
        for (unsigned i = 0; i < 256; ++i)
            Require(colors[3*i] == std::byte(i) && colors[3*i+1] == std::byte(i) && colors[3*i+2] == std::byte(i));
    const auto area = std::size_t(w) * h;
    Require(data.size() == (area + 20) * count);
    sprite.frames.resize(count);
    for (auto& tile : sprite.frames)
    {
        const auto frame = Take(data, 20);
        Require(Get(frame, 0) == 0 && Get(frame, 4) == -w / 2 && Get(frame, 8) == h / 2
            && Get(frame, 12) == w && Get(frame, 16) == h);
        input.Add(Take(data, area), colors, w, h, tile);
    }
}

// The shipped model contract is narrower than general IDST. One root,
// blend, static sequence, body, mesh and embedded non-masked material.
// Check the disk offsets against each other as well as against file size.
struct Studio
{
    Bytes file;
    struct Range { std::size_t start, end; };
    std::array<Range, 20> used{};
    std::size_t count{};

    Bytes Section(std::size_t at, std::size_t length, unsigned alignment = 4)
    {
        Require(at >= 244 && at % alignment == 0 && at <= file.size() && length <= file.size() - at);
        const auto end = at + length;
        for (std::size_t n = 0; n < count; ++n)
            Require(end <= used[n].start || at >= used[n].end);
        Require(count < used.size());
        used[count++] = {at, end};
        return file.subspan(at, length);
    }

    void CheckPose()
    {
        Require(Get(file, 140) == 1 && !Get(file, 148) && Get<unsigned>(file, 156) <= 1
            && Get(file, 164) == 1 && Get(file, 172) == 1 && !Get(file, 212) && !Get(file, 236));
        const auto bone = Section(Get(file, 144), 112);
        Require(Get(bone, 32) == -1);
        for (int i = 0; i < 6; ++i)
            Require(Get(bone, 40 + 4 * i) == -1 && Get<float>(bone, 64 + 4 * i) == 0.f
                && std::isfinite(Get<float>(bone, 88 + 4 * i)));
        if (Get(file, 156)) Require(Get(Section(Get(file, 160), 32), 0) == 0);
        const auto seq = Section(Get(file, 168), 176);
        Require(!Get(seq, 48) && Get(seq, 56) > 0 && Get(seq, 56) <= 2 && !Get(seq, 60)
            && !Get(seq, 68) && Get(seq, 120) == 1 && Get(seq, 156) == 0);
        const auto group = Section(Get(file, 176), 104);
        Require(group[32] == std::byte{} && !Get(group, 100));
        const auto anim = Section(Get(seq, 124), 12, 2);
        for (auto b : anim) Require(b == std::byte{});
    }

    Bytes Vectors(Bytes model, unsigned field, bool normals)
    {
        const int n = Get(model, field);
        Require(n > 0 && n <= 2048);
        const auto bones = Section(Get(model, field + 4), n, 1);
        for (auto b : bones) Require(b == std::byte{});
        const auto vectors = Section(Get(model, field + 8), sizeof(Point) * n);
        for (int i = 0; i < n; ++i)
        {
            const auto p = Get<Point>(vectors, i * sizeof(Point));
            const auto square = p.x * p.x + p.y * p.y + p.z * p.z;
            Require(normals ? square >= .99f && square <= 1.01f : square <= 4096.f * 4096.f);
        }
        return vectors;
    }
};

void ReadModel(Inputs& input, Model& result, Tile& tile, Bytes data)
{
    Require(data.size() >= 244 && Get(data, 0) == 0x54534449 && Get(data, 4) == 10
        && Get<unsigned>(data, 72) == data.size());
    Studio studio{data};
    studio.CheckPose();
    Require(Get(data, 180) == 1 && Get(data, 192) == 1 && Get(data, 196) == 1 && Get(data, 204) == 1);
    const auto texture = studio.Section(Get(data, 184), 80);
    const int w = Get(texture, 68), h = Get(texture, 72);
    Require(!Get(texture, 64) && w > 0 && w <= 1024 && h > 0 && h <= 1024);
    Require(Get<std::uint16_t>(studio.Section(Get(data, 200), 2, 2), 0) == 0);
    const auto image = Get<unsigned>(texture, 76);
    const auto area = std::size_t(w) * h;
    Require(image == Get<unsigned>(data, 188));
    const auto embedded = studio.Section(image, area + PaletteBytes);
    Require(image + embedded.size() == data.size());
    input.Add(embedded.first(area), embedded.last(PaletteBytes), w, h, tile);

    const auto body = studio.Section(Get(data, 208), 76);
    Require(Get(body, 64) == 1 && Get(body, 68) == 1);
    const auto model = studio.Section(Get(body, 72), 112);
    Require(Get(model, 72) == 1 && Get(model, 104) == 0);
    const auto points = studio.Vectors(model, 80, false);
    const auto normals = studio.Vectors(model, 92, true);
    const auto mesh = studio.Section(Get(model, 76), 20);
    const int triangles = Get(mesh, 0);
    Require(triangles > 0 && triangles <= 20000 && !Get(mesh, 8) && Get(mesh, 12) == Get(model, 92));
    const auto vertices = std::size_t(triangles) * 3;
    Require(vertices <= MaxVertices - input.corners);
    input.corners += vertices;
    const auto offset = Get<unsigned>(mesh, 4);
    const auto end = Get<unsigned>(data, 184);
    Require(offset < end);
    auto stream = studio.Section(offset, end - offset, 2);
    result.triangles.reserve(vertices);

    // Same winding as assets.cpp Geometry. The SDK stores fans with a
    // negative count and alternates the last two indices on odd strip faces.
    for (;;)
    {
        const int command = Get<std::int16_t>(Take(stream, 2), 0);
        if (!command) break;
        const int count = std::abs(command);
        Require(count >= 3 && std::size_t(count - 2) * 3 <= vertices - result.triangles.size());
        Corner a{}, b{};
        for (int i = 0; i < count; ++i)
        {
            const auto ref = Take(stream, 8);
            const auto vi = Get<std::uint16_t>(ref, 0), ni = Get<std::uint16_t>(ref, 2);
            const auto u = Get<std::uint16_t>(ref, 4), v = Get<std::uint16_t>(ref, 6);
            Require(u < w && v < h);
            const Corner c{Get<Point>(points, vi * sizeof(Point)), Get<Point>(normals, ni * sizeof(Point)),
                float(u), float(v)};
            if (!i) a = c;
            else if (i >= 2)
            {
                const bool alternate = command > 0 && (i & 1);
                result.triangles.push_back(a);
                result.triangles.push_back(alternate ? c : b);
                result.triangles.push_back(alternate ? b : c);
                if (command > 0) a = b;
            }
            b = c;
        }
    }
    Require(result.triangles.size() == vertices && stream.size() < 4);
    for (auto b : stream) Require(b == std::byte{});
}

// Evaluate a few shelf widths before allocating. Height is the exact number
// of rows used. A final one-pixel white swatch shares the same bounds rules.
int Shelves(std::span<const Image> images, int width, Library* out)
{
    int colors[256];
    const std::byte* current{};
    int x{}, y{}, row{};
    // The input is ordered by decreasing height. Only the unused shelf
    // tails and the space under shorter items need their alpha set here.
    const auto pad = [&](int left, int top, int w, int h)
    {
        if (!out || !w) return;
        for (int r = 0; r < h; ++r)
        {
            auto* p = out->rgba.data() + (std::size_t(top + r) * width + left) * 4;
            for (int c = 0; c < w; ++c) p[c * 4 + 3] = 255;
        }
    };
    for (const auto& item : images)
    {
        if (item.w > width) return Side + 1;
        if (x + item.w > width)
        {
            pad(x, y, width - x, row);
            x = 0;
            y += row;
        }
        if (!x) row = item.h;
        if (y + row > Side) return Side + 1;
        if (out)
        {
            if (item.h < row) pad(x, y + item.h, item.w, row - item.h);
            const float iw = 1.f / width, ih = 1.f / out->height;
            *item.tile = {(x + .5f) * iw, (y + .5f) * ih, (x + item.w - .5f) * iw, (y + item.h - .5f) * ih};
            auto* dest = out->rgba.data() + (std::size_t(y) * width + x) * 4;
            if (item.pixels.empty()) std::memset(dest, 255, 4);
            else
            {
                if (current != item.palette.data())
                {
                    current = item.palette.data();
                    for (int i = 0; i < 256; ++i)
                    {
                        colors[i] = -1; // Leave the high alpha byte opaque.
                        std::memcpy(&colors[i], current + 3 * i, 3);
                    }
                }
                auto* p = item.pixels.data();
                for (int r = 0; r < item.h; ++r)
                {
                    int c = 0;
#if defined(__AVX2__)
                    for (; c + 8 <= item.w; c += 8)
                    {
                        const auto indices = _mm256_cvtepu8_epi32(_mm_loadu_si64(p + c));
                        const auto rgba = _mm256_i32gather_epi32(colors, indices, 4);
                        std::memcpy(dest + c * 4, &rgba, 32);
                    }
#endif
                    for (; c < item.w; ++c)
                        std::memcpy(dest + c * 4, &colors[std::to_integer<unsigned>(p[c])], 4);
                    p += item.w;
                    if (r + 1 < item.h) dest += width * 4;
                }
            }
        }
        x += item.w;
    }
    pad(x, y, width - x, row);
    return y + row;
}

void Build(Inputs& input, Library& out, std::span<const Tile> materials)
{
    auto& images = input.images;
    images.push_back({{}, {}, 1, 1, &out.white, images.size()});
    std::sort(images.begin(), images.end(), [](const Image& a, const Image& b)
    {
        if (a.h != b.h) return a.h > b.h;
        if (a.w != b.w) return a.w > b.w;
        return a.order < b.order;
    });
    int best = Side * Side + 1;
    for (int width = 128; width <= Side; width += 128)
    {
        const int height = Shelves(images, width, nullptr);
        if (height <= Side && width * height < best)
        {
            best = width * height;
            out.width = width;
            out.height = height;
        }
    }
    Require(out.width > 0 && out.height > 0);
    out.rgba.resize(std::size_t(best) * 4);
    Require(Shelves(images, out.width, &out) == out.height);
    for (std::size_t i = 0; i < Models; ++i)
        for (auto& c : out.models[i].triangles)
        {
            c.u = materials[i].u0 + c.u / out.width;
            c.v = materials[i].v0 + c.v / out.height;
        }
}
} // namespace

bool Load(Library& out, Reader read) noexcept
{
    if (!read) return false;
    try
    {
        Library next;
        Inputs input;
        std::array<Tile, Models> materials{};
        next.sprites.resize(Sprites);
        next.models.resize(Models);
        std::size_t count = Models + 1;
        for (int n : files::SpriteFrames)
        {
            Require(n > 0 && n <= 256);
            count += n;
        }
        Require(count <= MaxTiles);
        input.images.reserve(count);
        for (std::size_t i = 0; i < Sprites; ++i)
            ReadSprite(input, next.sprites[i], input.Fetch(read, i, files::SpritePaths[i]), i);
        for (std::size_t i = 0; i < Models; ++i)
            ReadModel(input, next.models[i], materials[i], input.Fetch(read, Sprites + i, files::ModelPaths[i]));
        Build(input, next, materials);
        static_assert(std::is_nothrow_move_assignable_v<Library>);
        out = std::move(next);
        return true;
    }
    catch (...) { return false; }
}
} // namespace csol::client::preview::stage
