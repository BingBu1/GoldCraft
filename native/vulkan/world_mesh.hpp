#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace goldcraft::vulkan {

struct WorldVertex {
    std::array<float, 3> position;
    std::array<std::uint8_t, 4> color;
    std::array<float, 2> base_uv{};
    std::array<float, 4> base_rect{};
    std::array<float, 2> light_uv{};
};
static_assert(sizeof(WorldVertex) == 48);

struct WorldSurface {
    std::uint32_t face, first_vertex, vertex_count;
};

struct AtlasImage {
    std::uint32_t width = 1, height = 1;
    // RGBA8, tightly packed with the largest mip first.
    std::vector<std::vector<std::uint8_t>> levels{{255, 255, 255, 255}};
};

struct WorldMesh {
    std::vector<WorldVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<WorldSurface> surfaces;
    std::array<float, 3> mins, maxs;
    AtlasImage material, light;
};

// Loads model 0 of a GoldSrc BSP v30. Colors identify material groups in
// geometry validation. Inline entity models and sky are separate passes.
// An optional eye limits the geometry to one camera leaf for offline comparisons.
WorldMesh read_world_mesh(std::span<const std::byte> bsp, const std::array<float, 3>* eye = nullptr);

// The caller supplies WAD3 bytes in VFS priority order. Geometry and atlas
// preparation take place before the map is published to the frame loop.
void prepare_world_surfaces(WorldMesh& world, std::span<const std::byte> bsp,
                            std::span<const std::span<const std::byte>> wads);

}
