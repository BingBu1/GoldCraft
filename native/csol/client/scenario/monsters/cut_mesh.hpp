// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../assets.hpp"
#include <algorithm>
#include <bit>
#include <cmath>

namespace csol::client::sever
{
inline bool Candidate(std::string_view path)
{
    return path == "models/monster/zbs_elite_01.mdl" ||
        (path.starts_with("models/player/") && (path.find("zombi_") != path.npos ||
            path.starts_with("models/player/z4_")));
}

// The original indices stay in place. Only wounded actors select these
// ranges. A triangle crossing two parts must disappear if either detaches.
inline void Prepare(Asset& asset, std::vector<Vertex>& vertices, std::vector<std::uint32_t>& indices)
{
    if (!Candidate(asset.name) || !asset.sourceMesh.empty() || vertices.size() > 150000 ||
        indices.size() > 450000 || asset.batches.size() > 512) return;
    const auto& h = asset.Header();
    const auto bones = asset.Data<mstudiobone_t>(h.boneindex, h.numbones);
    auto mesh = std::make_unique<CutMesh>();
    constexpr std::array names{"Bip01 L UpperArm", "Bip01 R UpperArm", "Bip01 Head",
                               "Bip01 L Thigh", "Bip01 R Thigh"};
    for (int i = 0; i < h.numbones; ++i)
    {
        const auto& bone = bones[i];
        if (bone.parent < -1 || bone.parent >= i) return;
        if (bone.parent < 0) continue;
        mesh->part[i] = mesh->part[bone.parent];
        for (unsigned j = 0; j < names.size(); ++j)
        {
            if (_strnicmp(bone.name, names[j], sizeof(bone.name))) continue;
            if (mesh->joints[j].bone || mesh->part[i]) return;
            auto& joint = mesh->joints[j];
            joint.bone = i;
            joint.parent = bone.parent;
            for (int axis = 0; axis < 3; ++axis)
            {
                if (!(std::abs(bone.value[axis]) < 128)) return;
                joint.offset[axis] = bone.value[axis];
            }
            mesh->part[i] = 1u << j;
        }
    }
    if (std::ranges::any_of(mesh->joints, [](auto& joint) { return !joint.bone; })) return;
    // The clavicle is part of the shoulder hitbox, but its vertices must stay
    // on the torso when Bullet frees the upper arm.
    mesh->hit = mesh->part;
    for (unsigned j = 0; j < 2; ++j)
    {
        auto parent = mesh->joints[j].parent;
        if (!_strnicmp(bones[parent].name, j ? "Bip01 R Clavicle" : "Bip01 L Clavicle", 32))
            mesh->hit[parent] = 1u << j;
    }
    mesh->batches.resize(asset.batches.size());
    std::array<std::vector<unsigned>, 32> strips;
    std::array<std::vector<unsigned>, 5> caps;
    for (unsigned b = 0; b < asset.batches.size(); ++b)
    {
        const auto& batch = asset.batches[b];
        auto& split = mesh->batches[b];
        for (unsigned i = batch.offset; i < batch.offset + batch.count; i += 3)
        {
            const unsigned tri[]{indices[i], indices[i+1], indices[i+2]};
            const unsigned parts[]{mesh->part[vertices[tri[0]].bone], mesh->part[vertices[tri[1]].bone],
                                    mesh->part[vertices[tri[2]].bone]};
            const unsigned mask = parts[0] == parts[1] && parts[1] == parts[2] ? 0 :
                parts[0] | parts[1] | parts[2];
            strips[mask].insert(strips[mask].end(), std::begin(tri), std::end(tri));
            if (!std::has_single_bit(mask)) continue;
            const unsigned j = std::countr_zero(mask);
            const auto& joint = mesh->joints[j];
            // Each mixed triangle has one surviving edge. Close that exact
            // edge on its own side of the joint, including across UV seams.
            for (unsigned k = 0; k < 3; ++k)
            {
                const unsigned next = (k+1)%3;
                if (parts[k] != parts[next]) continue;
                auto start = unsigned(vertices.size());
                Vertex edge = vertices[tri[k]];
                Vertex end = vertices[tri[next]];
                Vertex center{};
                center.bone = parts[k] ? joint.bone : joint.parent;
                center.normalBone = center.bone;
                if (!parts[k]) std::copy_n(joint.offset.data(), 3, center.position);
                center.normal[2] = 1;
                edge.uv[0] = end.uv[0] = 1;
                edge.uv[1] = 0;
                end.uv[1] = 1;
                vertices.insert(vertices.end(), {edge, end, center});
                caps[j].insert(caps[j].end(), {start, start+1, start+2});
                break;
            }
        }
        auto append = [&](std::vector<unsigned>& stream) {
            CutRange range{unsigned(indices.size()), unsigned(stream.size())};
            indices.insert(indices.end(), stream.begin(), stream.end());
            stream.clear();
            return range;
        };
        for (unsigned m = 0; m < strips.size(); ++m)
            if (!strips[m].empty()) split.faces.push_back({append(strips[m]), m});
        for (unsigned j = 0; j < caps.size(); ++j)
            if (!caps[j].empty())
            {
                split.caps[j] = append(caps[j]);
                mesh->available |= 1u << j;
            }
    }
    if (mesh->available) asset.cuts = std::move(mesh);
}
}
