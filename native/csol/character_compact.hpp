// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Offline only. Relocate the project's already converted, single-group studio
// characters. A compact file still has a v10 header and its original CSEQ table.
#include "sequence_safety.hpp"
#include <stdexcept>
#include <string_view>
#include <unordered_map>

namespace csol::character_compact
{
using Bytes = std::span<const std::byte>;
using Buffer = std::vector<std::byte>;
using U32 = std::uint32_t;

inline void Require(bool ok, const char* why)
{
    if (!ok) throw std::runtime_error(why);
}

template<class T = U32>
T Read(Bytes in, size_t at)
{
    Require(at <= in.size() && sizeof(T) <= in.size() - at, "Truncated studio data");
    T value;
    std::memcpy(&value, in.data() + at, sizeof(T));
    return value;
}

template<class T>
void Put(Buffer& out, size_t at, T value)
{
    Require(at <= out.size() && sizeof(T) <= out.size() - at, "Invalid relocation");
    std::memcpy(out.data() + at, &value, sizeof(T));
}

// ReadSequenceSafety has already checked run boundaries and sample/header
// separation. Keep the exact four look-ahead bytes of each stream, even when
// they belong to another channel. This preserves the last interpolation pair.
inline U32 ChannelEnd(Bytes block, U32 begin, U32 frames)
{
    U32 p = begin;
    while (frames)
    {
        const auto count = std::to_integer<unsigned>(block[p]);
        const auto total = std::to_integer<unsigned>(block[p + 1]);
        p += 2 * (1 + count);
        frames -= std::min(frames, total);
    }
    return p + 4;
}

class Channels
{
    struct Channel { U32 pos, end, field, table; };
    std::vector<Channel> channels;
    std::unordered_map<std::string_view, U32> stored;

public:
    void Append(Buffer& out, Bytes block, U32 tables, U32 frames)
    {
        channels.clear();
        stored.clear();
        for (U32 base = 0; base < tables; base += 12)
        {
            for (U32 field = base; field < base + 12; field += 2)
            {
                const auto offset = Read<std::uint16_t>(block, field);
                if (!offset) continue;
                const auto pos = base + offset;
                channels.push_back({pos, ChannelEnd(block, pos, frames), field, base});
            }
        }
        // Process streams in physical order. Only reuse earlier copies, so
        // every relative 16-bit offset can only get smaller.
        std::sort(channels.begin(), channels.end(), [](const Channel& a, const Channel& b) {
            return a.pos < b.pos;
        });
        const auto start = U32(out.size());
        out.insert(out.end(), block.begin(), block.begin() + tables);
        U32 until = tables;
        for (const auto& c : channels)
        {
            const auto key = std::string_view(reinterpret_cast<const char*>(block.data() + c.pos), c.end - c.pos);
            const auto overlap = until > c.pos ? until - c.pos : 0;
            auto [entry, fresh] = stored.emplace(key, U32(out.size()) - start - overlap);
            if (fresh && c.end > until)
            {
                out.insert(out.end(), block.begin() + std::max(c.pos, until), block.begin() + c.end);
                until = c.end;
            }
            Require(entry->second >= tables && entry->second <= c.pos, "Invalid channel relocation");
            Put(out, start + c.field, std::uint16_t(entry->second - c.table));
        }
        if (channels.empty()) out.insert(out.end(), block.begin() + tables, block.begin() + tables + 4);
        // Keep subsequent records at the same alignment as in the input.
        const auto saved = block.size() - (out.size() - start);
        out.insert(out.end(), saved % 4, std::byte{});
    }
};

// Each kept span is copied verbatim except for the enumerated absolute offsets.
// Geometry and events must be completely outside the discarded arena and all
// animation records. The special zero-count offsets may point to a boundary.
class Relocations
{
    struct Region { U32 begin, end, to; };
    struct Reference { U32 field, bytes; };
    Bytes src;
    std::vector<Region> regions;
    std::vector<Reference> refs;
    U32 budget;

    U32 Map(U32 p, U32 n) const
    {
        if (!p && !n) return 0;
        auto it = std::upper_bound(regions.begin(), regions.end(), p,
            [](U32 x, const Region& r) { return x < r.begin; });
        Require(it != regions.begin(), "Missing referenced region");
        --it;
        Require(p <= it->end && n <= it->end - p, "Reference overlaps removed bytes");
        return it->to + p - it->begin;
    }

public:
    explicit Relocations(Bytes bytes) : src(bytes), budget(U32(bytes.size()) * 2) {}

    U32 Ref(U32 field, U32 count, U32 stride)
    {
        const auto p = Read(src, field);
        Require(stride && count <= budget / stride, "Unexpected studio table count");
        const auto n = count * stride;
        Require(p <= src.size() && n <= src.size() - p && (!n || p >= 244), "Invalid studio pointer");
        budget -= n;
        refs.push_back({field, n});
        return p;
    }

    void Copy(Buffer& dst, U32 begin, U32 end)
    {
        Require(begin <= end && end <= src.size(), "Invalid studio region");
        regions.push_back({begin, end, U32(dst.size())});
        dst.insert(dst.end(), src.begin() + begin, src.begin() + end);
    }

    // Track offsets point to rewritten blocks. They are mapped using an
    // empty span at the end of the preceding kept region.
    void Apply(Buffer& dst) const
    {
        for (const auto& [field, count] : refs)
            Put(dst, Map(field, 4), Map(Read(src, field), count));
    }
};

inline void Geometry(Bytes src, Relocations& rel)
{
    const auto bodies = Read(src, 204);
    const auto body = rel.Ref(208, bodies, 76);
    Require(bodies && bodies <= 32, "Invalid body count");
    for (U32 b = 0; b < bodies; ++b)
    {
        const auto at = body + b * 76;
        const auto models = Read(src, at + 64);
        const auto model = rel.Ref(at + 72, models, 112);
        Require(models && models <= 32, "Invalid submodel count");
        for (U32 j = 0; j < models; ++j)
        {
            const auto m = model + j * 112;
            Require(!Read(src, m + 64) && !Read(src, m + 104) && !Read(src, m + 108),
                    "Unsupported deformation group");
            const auto v = Read(src, m + 80), n = Read(src, m + 92);
            rel.Ref(m + 84, v, 1);
            rel.Ref(m + 88, v, 12);
            rel.Ref(m + 96, n, 1);
            rel.Ref(m + 100, n, 12);
            const auto count = Read(src, m + 72), mesh = rel.Ref(m + 76, count, 20);
            Require(count <= 256, "Invalid mesh count");
            for (U32 k = 0; k < count; ++k)
            {
                const auto item = mesh + 20 * k;
                Require(!Read(src, item + 16), "Unsupported mesh normal array");
                const auto start = Read(src, item + 4);
                U32 p = start;
                for (;;)
                {
                    const auto command = Read<std::int16_t>(src, p);
                    p += 2;
                    if (!command) break;
                    const U32 vertices = std::abs(int(command));
                    Require(vertices >= 3, "Invalid strip or fan");
                    for (U32 i = 0; i < vertices; ++i, p += 8)
                        Require(Read<std::uint16_t>(src, p) < v && Read<std::uint16_t>(src, p + 2) < n,
                                "Invalid triangle index");
                }
                rel.Ref(item + 4, p - start, 1);
            }
        }
    }
}

inline Buffer Compact(Bytes src, SequenceReadPolicy policy)
{
    SequenceSafetyView before;
    Require(src.size() <= 128 * 1024 * 1024 && Read(src, 72) == src.size() &&
            ReadSequenceSafety(src, before, policy) == SequenceSafetyStatus::Ready,
            "Expected a valid tagged v10 player model");
    const U32 bones = Read(src, 140), count = Read(src, 164), seq = Read(src, 168);
    const U32 records = Read(src, seq - 12), pixels = Read(src, 188);
    Require(bones <= 128 && !Read(src, 148) && Read(src, 172) == 1 && Read(src, 180) &&
            Read(src, 192) && Read(src, 196) && Read(src, 196) <= 256 && !Read(src, 236) &&
            seq + count * 176 == pixels, "Unsupported player model layout");
    for (U32 field = 220; field < 236; field += 4)
        Require(!Read(src, field), "Unexpected sound table");

    Relocations rel(src);
    rel.Ref(144, bones, 112);
    rel.Ref(152, 0, 24);
    rel.Ref(216, Read(src, 212), 88);
    const auto hitCount = Read(src, 156);
    const auto hit = rel.Ref(160, hitCount, 32);
    const auto head = hit + hitCount * 32;
    const auto group = rel.Ref(176, 1, 104);
    Require(hitCount && !Read(src, group + 96) && !Read(src, group + 100), "Nonlocal group data");
    const auto slots = Read(src, 192), skins = Read(src, 196);
    const auto skinIndex = rel.Ref(200, slots, skins * 2);
    for (U32 i = 0; i < slots * skins; ++i)
        Require(Read<std::uint16_t>(src, skinIndex + 2 * i) < Read(src, 180), "Invalid skin binding");
    rel.Ref(240, 0, 1);
    const auto textures = Read(src, 180), tex = rel.Ref(184, textures, 80);
    rel.Ref(188, U32(src.size()) - pixels, 1);
    for (U32 i = 0; i < textures; ++i)
    {
        const auto entry = tex + 80 * i;
        const auto width = Read(src, entry + 68), height = Read(src, entry + 72);
        Require(width && height && width <= 4096 && height <= 4096, "Invalid texture");
        Require(rel.Ref(entry + 76, width * height + 768, 1) >= pixels, "Texture outside pixel data");
    }
    Geometry(src, rel);
    rel.Ref(168, count, 176);
    rel.Ref(seq - 12, count, 32);
    // The old merger appended the live runs and descriptor table after the
    // mesh. Only discard bytes between the hitboxes and the first retained
    // event/group after checking all other references against the gap.
    U32 keep = group;
    for (U32 i = 0; i < count; ++i)
    {
        const auto desc = seq + i * 176;
        Require(!Read(src, desc + 88) && !Read(src, desc + 92) &&
                !Read(src, desc + 160) && !Read(src, desc + 164), "Unsupported motion or transition");
        const auto events = rel.Ref(desc + 52, Read(src, desc + 48), 76);
        const auto pivots = rel.Ref(desc + 64, Read(src, desc + 60), 20);
        if (events >= head) keep = std::min(keep, events);
        if (pivots >= head) keep = std::min(keep, pivots);
        rel.Ref(desc + 124, 0, 1);
        rel.Ref(records + i * 32, 0, 1);
    }
    Require(keep >= head && !(keep % 4) && head <= Read(src, records), "Invalid animation arena");
    Buffer out;
    out.reserve(src.size() - (keep - head));
    rel.Copy(out, 0, head);
    U32 cursor = keep;
    Channels channels;
    std::vector<U32> sizes;
    for (U32 i = 0; i < count; ++i)
    {
        const auto record = records + i * 32;
        const auto start = Read(src, record), length = Read(src, record + 4);
        const auto raw = src.subspan(start, length);
        rel.Copy(out, cursor, start);
        const auto previous = U32(out.size());
        if (Read(src, record + 24))
            channels.Append(out, raw, bones * Read(src, record + 12) * 12, Read(src, record + 8));
        else
            out.insert(out.end(), raw.begin(), raw.end());
        sizes.push_back(U32(out.size()) - previous);
        cursor = start + length;
    }
    rel.Copy(out, cursor, U32(src.size()));
    rel.Apply(out);
    Put(out, 72, U32(out.size()));
    const auto newRecords = Read(out, Read(out, 168) - 12);
    for (U32 i = 0; i < count; ++i)
        Put(out, newRecords + i * 32 + 4, sizes[i]);

    SequenceSafetyView after;
    Require(out.size() <= src.size() &&
            ReadSequenceSafety(out, after, policy) == SequenceSafetyStatus::Ready,
            "Invalid compacted model");
    return out;
}
}
