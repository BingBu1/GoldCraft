#include "world_mesh.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace goldcraft::vulkan {
namespace {

std::uint32_t read32(std::span<const std::byte> bytes, std::size_t offset) {
    if (offset > bytes.size() || bytes.size() - offset < 4)
        throw std::runtime_error("truncated BSP field");
    return std::to_integer<std::uint32_t>(bytes[offset])
        | std::to_integer<std::uint32_t>(bytes[offset + 1]) << 8
        | std::to_integer<std::uint32_t>(bytes[offset + 2]) << 16
        | std::to_integer<std::uint32_t>(bytes[offset + 3]) << 24;
}

std::uint16_t read16(std::span<const std::byte> bytes, std::size_t offset) {
    return std::to_integer<std::uint16_t>(bytes[offset])
        | std::to_integer<std::uint16_t>(bytes[offset + 1]) << 8;
}

std::span<const std::byte> lump(std::span<const std::byte> bsp, std::size_t id, std::size_t stride) {
    const auto start = read32(bsp, 4 + id * 8);
    const auto size = read32(bsp, 8 + id * 8);
    if (start > bsp.size() || size > bsp.size() - start || size % stride)
        throw std::runtime_error("invalid BSP lump");
    return bsp.subspan(start, size);
}

}

WorldMesh read_world_mesh(std::span<const std::byte> bsp) {
    if (bsp.size() < 124 || read32(bsp, 0) != 30)
        throw std::runtime_error("expected GoldSrc BSP v30");
    const auto positions = lump(bsp, 3, 12);
    const auto texinfo = lump(bsp, 6, 40);
    const auto faces = lump(bsp, 7, 20);
    const auto edges = lump(bsp, 12, 4);
    const auto surfedges = lump(bsp, 13, 4);
    const auto models = lump(bsp, 14, 64);
    constexpr std::size_t max_surfedges = 512000;
    if (faces.size() / 20 > 65535 || surfedges.size() / 4 > max_surfedges)
        throw std::runtime_error("BSP exceeds GoldSrc world limits");
    const auto first = read32(models, 56);
    const auto count = read32(models, 60);
    if (first > faces.size() / 20 || count > faces.size() / 20 - first)
        throw std::runtime_error("invalid BSP world face range");

    WorldMesh mesh;
    mesh.mins.fill(std::numeric_limits<float>::infinity());
    mesh.maxs.fill(-std::numeric_limits<float>::infinity());
    mesh.vertices.reserve(std::min<std::size_t>(std::size_t(count) * 4, surfedges.size() / 4));
    mesh.indices.reserve(std::min<std::size_t>(std::size_t(count) * 6, surfedges.size() / 4 * 3));
    for (std::size_t i = first; i < first + count; ++i) {
        const auto face = faces.subspan(i * 20, 20);
        const auto edgeStart = read32(face, 4);
        const auto edgeCount = read16(face, 8);
        const auto material = read16(face, 10);
        if (edgeCount < 3 || edgeStart > surfedges.size() / 4 ||
            edgeCount > surfedges.size() / 4 - edgeStart || material >= texinfo.size() / 40)
            throw std::runtime_error("invalid BSP world face");
        const auto texture = texinfo.subspan(std::size_t(material) * 40, 40);
        if (read32(texture, 36) & 1u) continue; // TEX_SPECIAL, including sky and liquid
        const auto hue = read32(texture, 32) * 0x9e3779b9u;
        const std::array<std::uint8_t, 4> color{
            std::uint8_t(64 + ((hue >> 16) & 127)), std::uint8_t(64 + ((hue >> 8) & 127)),
            std::uint8_t(64 + (hue & 127)), 255,
        };
        if (edgeCount > max_surfedges - mesh.vertices.size())
            throw std::runtime_error("BSP world exceeds the surface edge budget");
        const auto base = static_cast<std::uint32_t>(mesh.vertices.size());
        for (std::size_t k = 0; k < edgeCount; ++k) {
            const auto edge = read32(surfedges, (edgeStart + k) * 4);
            const bool reverse = (edge & 0x80000000u) != 0;
            const auto edgeIndex = reverse ? 0u - edge : edge;
            if (edgeIndex >= edges.size() / 4)
                throw std::runtime_error("invalid BSP surfedge");
            const auto vertex = read16(edges, std::size_t(edgeIndex) * 4 + (reverse ? 2 : 0));
            if (vertex >= positions.size() / 12)
                throw std::runtime_error("invalid BSP vertex index");
            WorldVertex v{{}, color};
            for (std::size_t axis = 0; axis < 3; ++axis) {
                const auto coordinate = std::bit_cast<float>(read32(positions, vertex * 12 + axis * 4));
                if (!std::isfinite(coordinate))
                    throw std::runtime_error("invalid BSP coordinate");
                v.position[axis] = coordinate;
                mesh.mins[axis] = std::min(mesh.mins[axis], coordinate);
                mesh.maxs[axis] = std::max(mesh.maxs[axis], coordinate);
            }
            mesh.vertices.push_back(v);
        }
        for (std::uint32_t k = 1; k + 1 < edgeCount; ++k) {
            mesh.indices.push_back(base);
            mesh.indices.push_back(base + k);
            mesh.indices.push_back(base + k + 1);
        }
    }
    if (mesh.indices.empty())
        throw std::runtime_error("BSP has no opaque world geometry");
    return mesh;
}

}
