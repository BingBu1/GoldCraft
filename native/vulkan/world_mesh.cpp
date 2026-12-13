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

std::vector<std::uint8_t> world_visibility(std::span<const std::byte> bsp,
        std::span<const std::byte> model, const std::array<float, 3>& eye, std::size_t face_count) {
    const auto planes = lump(bsp, 1, 20);
    const auto visibility = lump(bsp, 4, 1);
    const auto nodes = lump(bsp, 5, 24);
    const auto leaves = lump(bsp, 10, 28);
    const auto marks = lump(bsp, 11, 2);
    const auto visible_leaf_count = read32(model, 52);
    if (visible_leaf_count >= leaves.size() / 28)
        throw std::runtime_error("invalid BSP visibility leaf count");

    std::int32_t node = std::bit_cast<std::int32_t>(read32(model, 36));
    for (std::size_t visited = 0; node >= 0; ++visited) {
        if (visited >= nodes.size() / 24 || static_cast<std::size_t>(node) >= nodes.size() / 24)
            throw std::runtime_error("invalid BSP node tree");
        const auto entry = nodes.subspan(static_cast<std::size_t>(node) * 24, 24);
        const auto plane_index = read32(entry, 0);
        if (plane_index >= planes.size() / 20)
            throw std::runtime_error("invalid BSP splitting plane");
        const auto plane = planes.subspan(static_cast<std::size_t>(plane_index) * 20, 20);
        float distance = -std::bit_cast<float>(read32(plane, 12));
        for (std::size_t axis = 0; axis < 3; ++axis)
            distance += std::bit_cast<float>(read32(plane, 4 * axis)) * eye[axis];
        if (!std::isfinite(distance))
            throw std::runtime_error("invalid BSP eye-plane distance");
        node = std::bit_cast<std::int16_t>(read16(entry, distance > 0 ? 4 : 6));
    }
    const auto leaf = static_cast<std::size_t>(-1 - node);
    if (leaf > visible_leaf_count)
        throw std::runtime_error("invalid BSP camera leaf");
    if (!leaf) return {};
    auto cursor = static_cast<std::size_t>(read32(leaves, leaf * 28 + 4));
    if (cursor == UINT32_MAX) return {};
    const auto row_bytes = (visible_leaf_count + 7u) / 8;
    std::vector<std::uint8_t> visible(face_count);
    for (std::size_t row = 0; row < row_bytes; ++row) {
        if (cursor >= visibility.size())
            throw std::runtime_error("truncated BSP PVS");
        const auto bits = std::to_integer<std::uint8_t>(visibility[cursor++]);
        if (!bits) {
            if (cursor >= visibility.size())
                throw std::runtime_error("truncated BSP PVS run");
            const auto run = std::to_integer<std::uint8_t>(visibility[cursor++]);
            if (!run) throw std::runtime_error("empty BSP PVS run");
            row += std::min<std::size_t>(run, row_bytes - row) - 1;
            continue;
        }
        for (unsigned bit = 0; bit < 8; ++bit) {
            const auto other = row * 8 + bit + 1;
            if (!(bits & (1u << bit)) || other > visible_leaf_count) continue;
            const auto start = read16(leaves, other * 28 + 20);
            const auto count = read16(leaves, other * 28 + 22);
            if (start > marks.size() / 2 || count > marks.size() / 2 - start)
                throw std::runtime_error("invalid BSP marksurface range");
            for (std::size_t index = start; index < std::size_t(start) + count; ++index) {
                const auto face = read16(marks, index * 2);
                if (face >= visible.size()) throw std::runtime_error("invalid BSP marksurface");
                visible[face] = 1;
            }
        }
    }
    return visible;
}

}

WorldMesh read_world_mesh(std::span<const std::byte> bsp, const std::array<float, 3>* eye) {
    if (bsp.size() < 124 || read32(bsp, 0) != 30)
        throw std::runtime_error("expected GoldSrc BSP v30");
    const auto planes = lump(bsp, 1, 20);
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
    const auto visible = eye ? world_visibility(bsp, models.first(64), *eye, faces.size() / 20)
                             : std::vector<std::uint8_t>{};

    WorldMesh mesh;
    mesh.mins.fill(std::numeric_limits<float>::infinity());
    mesh.maxs.fill(-std::numeric_limits<float>::infinity());
    mesh.vertices.reserve(std::min<std::size_t>(std::size_t(count) * 4, surfedges.size() / 4));
    mesh.indices.reserve(std::min<std::size_t>(std::size_t(count) * 6, surfedges.size() / 4 * 3));
    mesh.surfaces.reserve(count);
    for (std::size_t i = first; i < first + count; ++i) {
        if (!visible.empty() && !visible[i]) continue;
        const auto face = faces.subspan(i * 20, 20);
        const auto edgeStart = read32(face, 4);
        const auto edgeCount = read16(face, 8);
        const auto material = read16(face, 10);
        const auto plane_index = read16(face, 0);
        if (edgeCount < 3 || edgeStart > surfedges.size() / 4 ||
            edgeCount > surfedges.size() / 4 - edgeStart || material >= texinfo.size() / 40 ||
            plane_index >= planes.size() / 20)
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
        const auto plane = planes.subspan(std::size_t(plane_index) * 20, 20);
        std::array<float, 3> normal, origin = mesh.vertices[base].position;
        for (std::size_t axis = 0; axis < 3; ++axis) {
            normal[axis] = std::bit_cast<float>(read32(plane, 4 * axis));
            if (!std::isfinite(normal[axis])) throw std::runtime_error("invalid BSP face normal");
        }
        const bool plane_back = read16(face, 2) != 0;
        const auto first_index = mesh.indices.size();
        for (std::uint32_t k = 1; k + 1 < edgeCount; ++k) {
            auto a = mesh.vertices[base + k].position;
            auto b = mesh.vertices[base + k + 1].position;
            for (std::size_t axis = 0; axis < 3; ++axis) {
                a[axis] -= origin[axis];
                b[axis] -= origin[axis];
            }
            const float winding = normal[0] * (a[1] * b[2] - a[2] * b[1])
                                + normal[1] * (a[2] * b[0] - a[0] * b[2])
                                + normal[2] * (a[0] * b[1] - a[1] * b[0]);
            if (winding == 0) continue;
            const bool reverse = (winding < 0) != plane_back;
            mesh.indices.push_back(base);
            mesh.indices.push_back(base + k + static_cast<unsigned>(reverse));
            mesh.indices.push_back(base + k + static_cast<unsigned>(!reverse));
        }
        if (mesh.indices.size() != first_index)
            mesh.surfaces.push_back({static_cast<std::uint32_t>(i), base, edgeCount});
    }
    if (mesh.indices.empty())
        throw std::runtime_error("BSP has no opaque world geometry");
    return mesh;
}

}
