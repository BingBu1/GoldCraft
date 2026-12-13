#include "world_mesh.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <string>
#include <unordered_map>

namespace goldcraft::vulkan {
namespace {

using Bytes = std::span<const std::byte>;
constexpr std::uint32_t atlas_width = 2048;
constexpr std::uint32_t atlas_max_height = 8192;

Bytes checked(Bytes data, std::size_t offset, std::size_t length) {
    if (offset > data.size() || length > data.size() - offset)
        throw std::runtime_error("truncated BSP or WAD asset");
    return data.subspan(offset, length);
}

std::uint32_t u32(Bytes data, std::size_t at) {
    const auto bytes = checked(data, at, 4);
    return std::to_integer<std::uint32_t>(bytes[0])
        | std::to_integer<std::uint32_t>(bytes[1]) << 8
        | std::to_integer<std::uint32_t>(bytes[2]) << 16
        | std::to_integer<std::uint32_t>(bytes[3]) << 24;
}

unsigned u8(Bytes bytes, std::size_t at) {
    return std::to_integer<unsigned>(bytes[at]);
}

Bytes bsp_lump(Bytes bsp, std::size_t id) {
    return checked(bsp, u32(bsp, 4 + id * 8), u32(bsp, 8 + id * 8));
}

std::string material_name(Bytes data, std::size_t at) {
    std::string key;
    for (const auto b : checked(data, at, 16)) {
        unsigned c = std::to_integer<unsigned>(b);
        if (!c) break;
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        key.push_back(static_cast<char>(c));
    }
    return key;
}

using WadIndex = std::unordered_map<std::string, Bytes>;

WadIndex index_wads(std::span<const Bytes> wads) {
    WadIndex index;
    for (auto wad : wads) {
        if (wad.size() < 12 || std::memcmp(wad.data(), "WAD3", 4))
            throw std::runtime_error("expected WAD3 material archive");
        const auto count = u32(wad, 4);
        if (count > wad.size() / 32)
            throw std::runtime_error("invalid WAD directory size");
        const auto directory = checked(wad, u32(wad, 8), std::size_t(count) * 32);
        for (std::size_t i = 0; i < count; ++i) {
            auto entry = directory.subspan(i * 32, 32);
            if (u8(entry, 12) != 0x43) continue;
            if (u8(entry, 13) != 0)
                throw std::runtime_error("compressed WAD material is unsupported");
            index.try_emplace(material_name(entry, 16), checked(wad, u32(entry, 0), u32(entry, 4)));
        }
    }
    return index;
}

struct Tile {
    std::uint32_t x, y, width, height;
};

struct AtlasLayout {
    std::uint32_t x = 0, y = 0, row_height = 0;

    Tile place(std::uint32_t width, std::uint32_t height, std::uint32_t gutter) {
        if (width > atlas_width - 2 * gutter || height > atlas_max_height - 2 * gutter)
            throw std::runtime_error("world atlas tile exceeds limits");
        const auto stride = width + 2 * gutter;
        if (x > atlas_width - stride) {
            x = 0;
            y += row_height;
            row_height = 0;
        }
        if (y > atlas_max_height - height - 2 * gutter)
            throw std::runtime_error("world atlas capacity exceeded");
        Tile tile{x + gutter, y + gutter, width, height};
        row_height = std::max(row_height, height + 2 * gutter);
        x += stride;
        return tile;
    }

    AtlasImage allocate(unsigned mip_levels) const {
        AtlasImage image;
        image.width = atlas_width;
        image.height = std::max(1u << (mip_levels - 1), std::bit_ceil(y + row_height));
        image.levels.resize(mip_levels);
        for (unsigned level = 0; level < mip_levels; ++level)
            image.levels[level].assign(std::size_t(image.width >> level) * (image.height >> level) * 4, 255);
        return image;
    }
};

struct Material {
    Tile tile;
    std::array<Bytes, 4> mip;
    Bytes palette;
    bool masked;
};

Material load_material(Bytes bytes, const std::string& name, AtlasLayout& layout) {
    const auto width = u32(bytes, 16);
    const auto height = u32(bytes, 20);
    if (!width || !height || width > 1024 || height > 1024 || width % 16 || height % 16)
        throw std::runtime_error("unsupported GoldSrc material dimensions for " + name);
    Material material{layout.place(width, height, 8), {}, {}, !name.empty() && name[0] == '{'};
    for (unsigned level = 0; level < 4; ++level) {
        const auto offset = u32(bytes, 24 + level * 4);
        if (offset < 40) throw std::runtime_error("missing WAD mip for " + name);
        material.mip[level] = checked(bytes, offset, (width >> level) * (height >> level));
    }
    const auto palette_offset = std::size_t(u32(bytes, 36)) + material.mip[3].size();
    const auto count = checked(bytes, palette_offset, 2);
    if (u8(count, 0) != 0 || u8(count, 1) != 1)
        throw std::runtime_error("unsupported WAD palette for " + name);
    material.palette = checked(bytes, palette_offset + 2, 256 * 3);
    return material;
}

void paint_material(AtlasImage& image, const Material& material) {
    for (unsigned level = 0; level < 4; ++level) {
        auto& pixels = image.levels[level];
        const auto atlas_stride = image.width >> level;
        const auto w = static_cast<int>(material.tile.width >> level);
        const auto h = static_cast<int>(material.tile.height >> level);
        const int pad = 8 >> level;
        for (int y = -pad; y < h + pad; ++y) {
            const auto source_y = (y + h) % h;
            auto* dest = pixels.data() + 4 * (std::size_t((material.tile.y >> level) + y) * atlas_stride +
                                                ((material.tile.x >> level) - pad));
            for (int x = -pad; x < w + pad; ++x, dest += 4) {
                const auto source = source_y * w + (x + w) % w;
                const auto index = u8(material.mip[level], source);
                std::memcpy(dest, material.palette.data() + 3 * index, 3);
                dest[3] = material.masked && index == 255 ? 0 : 255;
            }
        }
    }
}

struct SurfaceLight {
    Tile tile;
    Bytes rgb;
};

void paint_light(AtlasImage& image, const SurfaceLight& light) {
    if (light.rgb.empty()) return;
    const auto w = static_cast<int>(light.tile.width);
    const auto h = static_cast<int>(light.tile.height);
    auto& pixels = image.levels.front();
    for (int y = -1; y <= h; ++y) {
        const auto source_y = std::clamp(y, 0, h - 1);
        auto* dest = pixels.data() + 4 * (std::size_t(light.tile.y + y) * image.width + light.tile.x - 1);
        for (int x = -1; x <= w; ++x, dest += 4) {
            const auto source = source_y * w + std::clamp(x, 0, w - 1);
            std::memcpy(dest, light.rgb.data() + 3 * source, 3);
        }
    }
}

std::array<float, 2> surface_uv(Bytes texinfo, const WorldVertex& vertex) {
    std::array<float, 2> uv{};
    for (std::size_t i = 0; i < uv.size(); ++i) {
        for (std::size_t j = 0; j < vertex.position.size(); ++j)
            uv[i] += std::bit_cast<float>(u32(texinfo, (i * 4 + j) * 4)) * vertex.position[j];
        uv[i] += std::bit_cast<float>(u32(texinfo, (i * 4 + 3) * 4));
        if (!std::isfinite(uv[i]) || std::abs(uv[i]) > 16'000'000)
            throw std::runtime_error("invalid BSP surface coordinate");
    }
    return uv;
}

}

void prepare_world_surfaces(WorldMesh& world, Bytes bsp, std::span<const Bytes> wads) {
    const auto textures = bsp_lump(bsp, 2);
    const auto texinfo = bsp_lump(bsp, 6);
    const auto faces = bsp_lump(bsp, 7);
    const auto lighting = bsp_lump(bsp, 8);
    const auto texture_count = u32(textures, 0);
    if (texture_count > 8192) throw std::runtime_error("too many BSP materials");
    const auto texture_directory = checked(textures, 4, std::size_t(texture_count) * 4);
    const auto index = index_wads(wads);
    AtlasLayout materials, lights;
    const auto white = lights.place(1, 1, 1);
    std::vector<Material> packed;
    std::vector<int> material_slots(texture_count, -1);
    std::vector<SurfaceLight> surface_lights;
    surface_lights.reserve(world.surfaces.size());
    for (const auto& surface : world.surfaces) {
        auto face = checked(faces, std::size_t(surface.face) * 20, 20);
        auto info = checked(texinfo, 40 * (u8(face, 10) | (u8(face, 11) << 8)), 40);
        auto vertices = std::span(world.vertices).subspan(surface.first_vertex, surface.vertex_count);
        if (vertices.empty()) throw std::runtime_error("BSP surface has no vertices");
        const auto texture_index = u32(info, 32);
        if (texture_index >= texture_count) throw std::runtime_error("invalid BSP material index");
        auto& slot = material_slots[texture_index];
        if (slot < 0) {
            const auto offset = u32(texture_directory, std::size_t(texture_index) * 4);
            auto mip = checked(textures, offset, 40);
            auto name = material_name(mip, 0);
            if (u32(mip, 24)) {
                mip = textures.subspan(offset);
            } else {
                auto found = index.find(name);
                if (found == index.end()) throw std::runtime_error("missing WAD material " + name);
                mip = found->second;
            }
            slot = static_cast<int>(packed.size());
            packed.push_back(load_material(mip, name, materials));
        }
        const auto tile = packed[slot].tile;
        auto low = surface_uv(info, vertices.front());
        auto high = low;
        for (auto& vertex : vertices) {
            const auto uv = surface_uv(info, vertex);
            for (std::size_t axis = 0; axis < 2; ++axis) {
                low[axis] = std::min(low[axis], uv[axis]);
                high[axis] = std::max(high[axis], uv[axis]);
            }
            vertex.base_uv = {uv[0] / tile.width, uv[1] / tile.height};
            vertex.base_rect = {float(tile.x), float(tile.y), float(tile.width), float(tile.height)};
            vertex.light_uv = {uv[0] / 16, uv[1] / 16};
        }
        const auto light_offset = u32(face, 16);
        if (light_offset == UINT32_MAX || u8(face, 12) == 255) {
            for (auto& vertex : vertices) vertex.light_uv = {white.x + 0.5f, white.y + 0.5f};
            continue;
        }
        const float s = std::floor(low[0] / 16), t = std::floor(low[1] / 16);
        const auto w = static_cast<std::uint32_t>(std::ceil(high[0] / 16) - s + 1);
        const auto h = static_cast<std::uint32_t>(std::ceil(high[1] / 16) - t + 1);
        const auto light_tile = lights.place(w, h, 1);
        const auto samples = checked(lighting, light_offset, std::size_t(w) * h * 3);
        surface_lights.push_back({light_tile, samples});
        for (auto& vertex : vertices) {
            vertex.light_uv[0] += light_tile.x + 0.5f - s;
            vertex.light_uv[1] += light_tile.y + 0.5f - t;
        }
    }
    world.material = materials.allocate(4);
    for (const auto& material : packed) paint_material(world.material, material);
    world.light = lights.allocate(1);
    for (const auto& light : surface_lights) paint_light(world.light, light);
}

}
