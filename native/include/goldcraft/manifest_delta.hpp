// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "goldcraft/resource_sync_hash.hpp"
#include <algorithm>
#include <bit>
#include <cstring>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace goldcraft::resource_sync {
// v5 keeps v4 chunks and generation. The first chunk adds the base and
// destination digests. Each item is either 0 + v4 or 1 + ordinal16 + index32.
// No native pointers or mutable consistency state survive a map transition.
inline constexpr char delta_key[] = "gc_resdelta";
inline constexpr char delta_command[] = "gc_resack";
inline constexpr unsigned max_records = 16384;
inline constexpr std::uint16_t literal = 0xffff;

struct ManifestRecord {
    std::uint32_t index{}, size{};
    std::uint8_t type{}, flags{}, required{}, zero{};
    char name[64]{};
    std::uint8_t md5[16]{}, reserved[32]{};
    Digest digest{};

    template<class Resource>
    static ManifestRecord capture(const Resource& file, const Entry& entry, unsigned wireFlags) {
        ManifestRecord result{};
        static_assert(sizeof(file.szFileName) == sizeof(result.name));
        result.index = file.nIndex;
        result.size = entry.required ? entry.size : (std::min)(unsigned(file.nDownloadSize), 0xffffffu);
        result.type = std::uint8_t(file.type);
        result.flags = std::uint8_t(wireFlags);
        const auto end = std::find(file.szFileName, file.szFileName + sizeof(result.name), '\0');
        std::memcpy(result.name, file.szFileName, end - file.szFileName);
        if (wireFlags & 4u) std::memcpy(result.md5, file.rgucMD5_hash, sizeof(result.md5));
        std::memcpy(result.reserved, file.rguc_reserved, sizeof(result.reserved));
        result.required = entry.required;
        if (entry.required) result.digest = entry.sha256;
        return result;
    }
    bool same_except_index(const ManifestRecord& other) const {
        auto copy = other;
        copy.index = index;
        return std::memcmp(this, &copy, sizeof(copy)) == 0;
    }
};
// Canonical zero-padded digest input on both supported PE architectures.
static_assert(sizeof(ManifestRecord) == 156 && std::endian::native == std::endian::little);

struct ManifestTable {
    std::vector<ManifestRecord> records;
    Digest digest{};
    std::uint64_t generation{};

    bool seal(std::uint64_t value) {
        generation = 0;
        if (!value || records.empty() || records.size() > max_records) return false;
        Hasher hash;
        if (!hash.Update(&value, sizeof(value)) ||
            !hash.Update(records.data(), records.size() * sizeof(ManifestRecord)) ||
            !hash.Finish(digest)) return false;
        generation = value;
        return true;
    }
    std::string proof() const {
        constexpr char hex[] = "0123456789abcdef";
        std::string result;
        result.reserve(64);
        for (auto b : digest) {
            result.push_back(hex[b >> 4]);
            result.push_back(hex[b & 15]);
        }
        return result;
    }
};

inline std::vector<std::uint16_t> references(const ManifestTable& base, const ManifestTable& target) {
    if (!base.generation || !target.generation || target.generation - base.generation != 1) return {};
    std::unordered_map<std::string_view, std::uint16_t> byName;
    byName.reserve(base.records.size());
    for (unsigned i = 0; i < base.records.size(); ++i)
        byName.try_emplace(std::string_view(base.records[i].name, 64), std::uint16_t(i));
    std::vector<std::uint16_t> refs(target.records.size(), literal);
    bool any = false;
    for (unsigned i = 0; i < target.records.size(); ++i) {
        const auto& record = target.records[i];
        auto found = byName.find(std::string_view(record.name, 64));
        if (found == byName.end() || !record.same_except_index(base.records[found->second])) continue;
        refs[i] = found->second;
        any = true;
    }
    if (!any) refs.clear();
    return refs;
}
} // namespace goldcraft::resource_sync
