// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../../scenario/custom/raid_panel.hpp"
#include <array>
#include <cmath>
#include <cwchar>
#include <string_view>

namespace csol::client::raid_panel
{
namespace data = csol::raid::prompt;
using data::Page;
using data::Reason;
using data::Frame;

// CZBSUseKeyMessagePanel, original screen pixels. The frame is the first
// nine tiles of CRoundPanel style 39. This label belongs to the frame.
struct Box { int x, y, w, h; };
struct Layout
{
    Box background, label, ring, key;
};
constexpr Layout Position(int height)
{
    const int x = 10, y = height - 332;
    return {{x, y + 27, 278, 154}, {x + 19, y + 27 + 52, 230, 62},
            {x + 11, y, 76, 76}, {x + 11 + 23, y + 23, 30, 30}};
}
constexpr Box Slice(Box b, int i)
{
    const int col = i % 3, row = i / 3;
    return {b.x + (col == 0 ? 0 : col == 1 ? 24 : b.w - 24),
            b.y + (row == 0 ? 0 : row == 1 ? 24 : b.h - 24),
            col == 1 ? b.w - 48 : 24, row == 1 ? b.h - 48 : 24};
}

struct Point { int x, y; };
// HW clips a textured square to an angular fan. Only its last edge varies.
// Populate the integer surface's 360 end points once, outside Paint.
inline std::array<Point, 360> Endpoints()
{
    std::array<Point, 360> ends{};
    for (unsigned i = 0; i < ends.size(); ++i)
    {
        const double rad = i * (3.14159265358979323846 / 180.);
        const double x = -std::sin(rad), y = -std::cos(rad);
        const double scale = 38. / std::max(std::abs(x), std::abs(y));
        ends[i] = {int(std::lround(38 + x * scale)), int(std::lround(38 + y * scale))};
    }
    return ends;
}

// Sorted from twelve o'clock toward the left along the square edge.
// Integer rounding occasionally places the moving tip on a corner.
struct Arc
{
    std::array<Point, 6> edges{};
    int count{};
};
inline Arc Sector(int degrees, const std::array<Point, 360>& ends)
{
    Arc arc;
    if (degrees <= 0 || degrees >= 360) return arc;
    arc.edges[arc.count++] = {38, 0};
    for (int corner = 45; corner < degrees; corner += 90)
        arc.edges[arc.count++] = ends[corner];
    const auto tip = ends[degrees];
    if (auto last = arc.edges[arc.count - 1]; last.x != tip.x || last.y != tip.y)
        arc.edges[arc.count++] = tip;
    return arc;
}

// When the next action isn't Use, never show a misleading E icon.
// Status values come from the same frame as the arc and description.
inline std::array<wchar_t, 16> CenterText(Frame s, std::wstring_view key)
{
    std::array<wchar_t, 16> value{};
    if (data::HasKey(s.page))
    {
        if (key.empty()) value[0] = L'?';
        else if (key != L"E" && key.size() < value.size())
            std::copy(key.begin(), key.end(), value.begin());
    }
    else if (s.page == Page::Weak)
        std::swprintf(value.data(), value.size(), L"%d", (s.value + 9) / 10);
    else if (data::Core(s.page) && s.value != data::NoBattery)
        std::swprintf(value.data(), value.size(), L"%d%%", int(s.value));
    else if (s.page != Page::Hidden)
    {
        const auto status = s.page == Page::Sidearm ? L"副武器" :
            s.page == Page::Occupied ? L"搬运中" : L"结算中";
        std::copy_n(status, 3, value.data());
    }
    return value;
}

struct Lines
{
    std::array<std::array<wchar_t, 64>, 4> text{};
    int count{};
    template<typename... T>
    void Add(const wchar_t* format, T... args)
    {
        auto& line = text[count++];
        std::swprintf(line.data(), line.size(), format, args...);
    }
};

// These are the server's custom raid rules, not CSO localization tokens.
// Keep the price and the signer visible for the entire confirmation.
inline Lines Describe(Frame s, const wchar_t* key)
{
    Lines lines;
    if (s.page == Page::Shield)
    {
        lines.Add(L"护盾共鸣方尖碑");
        lines.Add(L"按住 [%ls] 1.5 秒破盾", key);
        lines.Add(L"或在 3 秒内交替命中两种元素");
    }
    else if (s.page == Page::Weak)
    {
        lines.Add(L"护盾共鸣方尖碑");
        lines.Add(L"弱点开放，还剩 %d 秒", (s.value + 9) / 10);
        lines.Add(L"射击绿色弱点，摧毁方尖碑");
    }
    else if (data::Core(s.page))
    {
        if (s.value == data::NoBattery) lines.Add(L"移动净化核心");
        else lines.Add(L"移动净化核心    电量 %d%%", int(s.value));
        if (s.page == Page::Carry)
        {
            lines.Add(L"按 [%ls] 放下核心", key);
            lines.Add(L"仅限副武器，移速降低 17%%");
        }
        else
        {
            if (s.page == Page::Sidearm) lines.Add(L"搬运需要可用的副武器");
            else if (s.page == Page::Occupied) lines.Add(L"队友正在搬运核心");
            else lines.Add(L"按 [%ls] 搬运核心", key);
            if (s.value != data::NoBattery) lines.Add(L"靠近守护可恢复电量");
            else lines.Add(L"光照提升射速和附魔触发率");
        }
    }
    else if (s.page == Page::Altar)
    {
        lines.Add(L"赌局祭坛");
        lines.Add(L"按 [%ls] 查看三份契约", key);
        lines.Add(L"按住 1.2 秒代表全队签约");
        lines.Add(L"每局限签一份");
    }
    else if (data::Contract(s.page))
    {
        switch (s.page)
        {
        case Page::Blood:
            lines.Add(L"贪婪血契    1 / 3");
            lines.Add(L"迎战双特感和尸潮，坚持 60 秒");
            if (s.reason == Reason::TooLate) lines.Add(L"剩余时间不足 60 秒");
            else if (s.reason == Reason::NoSpawn) lines.Add(L"双特感暂时无法入场");
            else lines.Add(L"战利品金币三倍，全队免费觉醒");
            break;
        case Page::Link:
            lines.Add(L"共生雷链    2 / 3");
            lines.Add(L"与最近队友连接 90 秒，扫荡尸群");
            if (s.reason == Reason::NoPartner) lines.Add(L"需与 450 范围内的队友互相可见");
            else lines.Add(L"间距超过 450，双方持续受伤");
            break;
        default:
            lines.Add(L"黑市赌枪    3 / 3");
            lines.Add(L"你付 50 战利品金币，全队重铸");
            if (s.reason == Reason::NoGun) lines.Add(L"请手持可附魔的主枪或副枪");
            else if (s.reason == Reason::NoCoins) lines.Add(L"战利品金币不足 50");
            else if (s.reason == Reason::Cancelled) lines.Add(L"交易取消，请保持原枪和站位");
            else lines.Add(L"三级元素弹，随机强化与代价");
            break;
        }
        if (s.elapsed != data::Idle) lines.Add(L"签约中，按住 [%ls] 1.2 秒", key);
        else if (std::wstring_view(key).size() > 3) lines.Add(L"[%ls] 切换，长按 1.2 秒签约", key);
        else lines.Add(L"轻按 [%ls] 切换，按住 1.2 秒签约", key);
    }
    else if (s.page == Page::Paying || s.page == Page::Busy)
    {
        lines.Add(L"赌局祭坛");
        if (s.page == Page::Paying)
        {
            lines.Add(L"黑市赌枪结算中");
            lines.Add(L"请保持原枪，留在祭坛旁");
        }
        else lines.Add(L"队友正在结算黑市赌枪");
    }
    return lines;
}
}
