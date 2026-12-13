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
};
static_assert(sizeof(WorldVertex) == 16);

struct WorldMesh {
    std::vector<WorldVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::array<float, 3> mins, maxs;
};

// Loads model 0 of a GoldSrc BSP v30. Colors identify material groups in
// geometry validation. Inline entity models and sky are separate passes.
// An optional eye limits the geometry to one camera leaf for offline comparisons.
WorldMesh read_world_mesh(std::span<const std::byte> bsp, const std::array<float, 3>* eye = nullptr);

}
