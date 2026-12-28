// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cwchar>
#include <span>

namespace csol::damage_meter
{
// MP 1148EC40 sends three public records, plus the attacking player's
// private position and a rotating private update. Never sort on the client.
inline constexpr int Slots = 32;
inline constexpr int Width = 170, Top = 136, BarWidth = 120, BarHeight = 14;
inline constexpr std::array<int, 4> RowY{17, 56, 95, 142};

// Keep the CSO rank panel at its fixed right-hand anchor. Only the
// project-specific daytime panel moves, and only on a real overlap.
constexpr int PhaseLeft(int screenWidth, int x, int y, int w, int h, int padding)
{
    if (y >= Top + 195 || y + h <= Top || x + w <= screenWidth - Width) return x;
    const int left = screenWidth - Width - padding - w;
    return left < 0 ? 0 : left;
}

struct Entry
{
    int rank{}, player{}, hundreds{}, percent{};
    bool operator==(const Entry&) const = default;
};

enum class Result { Unrelated, Malformed, Accepted };

inline Result Decode(std::span<const std::byte> data, Entry& out)
{
    const auto byte = [&](int i) { return std::to_integer<unsigned>(data[i]); };
    if (data.empty() || byte(0) != 76) return Result::Unrelated;
    if (data.size() != 9) return Result::Malformed;
    const auto rank = byte(1) | (byte(2) << 8);
    const auto raw = byte(4) | (byte(5) << 8) | (byte(6) << 16) | (byte(7) << 24);
    const auto damage = std::bit_cast<std::int32_t>(raw);
    // The server includes a spare record in its 33-entry sort. A vacant
    // row is a hide instruction even if its numeric fields carry sentinels.
    if (rank > Slots || byte(3) > Slots || (byte(3) && (damage < 0 || byte(8) > 100)))
        return Result::Malformed;
    out = {int(rank), int(byte(3)), damage, int(byte(8))};
    return Result::Accepted;
}

struct Board
{
    std::array<Entry, 4> rows{};
    bool received{};
    int round{}, total{};

    // Normal player respawns replay the current clock. An actual stage
    // transition or a fresh same-map challenge retires the old standings.
    void Clock(int next, int count, float elapsed)
    {
        if (next < 1 || next > count || count > 255 || !std::isfinite(elapsed) || elapsed < 0) return;
        if ((round && (round != next || total != count)) || elapsed == 0)
            *this = {};
        round = next;
        total = count;
    }
    void Apply(const Entry& entry, int local)
    {
        if (entry.rank >= 0 && entry.rank < 3)
            rows[entry.rank] = entry.player ? entry : Entry{};
        else if (entry.rank >= 3 && entry.rank <= Slots && entry.player && entry.player == local)
            rows[3] = entry;
        else return;
        received = true;
    }
    bool Visible(unsigned i, int local) const
    {
        if (i >= rows.size() || !rows[i].player) return false;
        if (i != 3) return true;
        return rows[i].player == local && rows[0].player != local &&
            rows[1].player != local && rows[2].player != local;
    }
    int Bar(unsigned i) const
    {
        if (i >= rows.size() || !rows[0].percent) return 0;
        // 029C71E0 divides the already truncated percentages, not damage.
        // The private row may be one poll behind the leading row.
        if (rows[i].percent >= rows[0].percent) return BarWidth;
        return int((float(rows[i].percent) / float(rows[0].percent)) * float(BarWidth));
    }
};

inline int Format(wchar_t (&text)[32], const Entry& entry)
{
    return std::swprintf(text, 32, L"%.1fK(%d%%)", double(float(entry.hundreds) / 10.f), entry.percent);
}
}
