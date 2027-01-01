// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>

namespace csol::raid::prompt
{
// Private MPToCL extension. A peer advertises it only after the whole ZBS
// component is resident. It never carries a player command or a text string.
inline constexpr char Capability[] = "_gcrp";
inline constexpr float TuneSeconds = 1.5f, SignSeconds = 1.2f;
inline constexpr float Refresh = .8f; // existing raid prompt cadence
inline constexpr std::uint16_t Idle = 0xffff;
inline constexpr std::uint8_t NoBattery = 0xff;
enum class Page : std::uint8_t
{
    Hidden, Shield, Weak, Lift, Sidearm, Carry, Occupied,
    Altar, Blood, Link, Forge, Paying, Busy
};
enum class Reason : std::uint8_t
{
    None, TooLate, NoSpawn, NoPartner, NoGun, NoCoins, Cancelled
};
struct Frame
{
    Page page{};
    std::uint8_t value{}; // defense battery, or tenths remaining on the exposed mast
    Reason reason{};
    std::uint16_t elapsed{Idle};
    constexpr bool operator==(const Frame&) const = default;
};
constexpr bool Core(Page page) { return page >= Page::Lift && page <= Page::Occupied; }
constexpr bool Contract(Page page) { return page >= Page::Blood && page <= Page::Forge; }
constexpr bool HasKey(Page page)
{
    return page == Page::Shield || page == Page::Lift || page == Page::Carry ||
           page == Page::Altar || Contract(page);
}
constexpr int Duration(Page page)
{
    return page == Page::Shield ? int(TuneSeconds * 1000) : Contract(page) ? int(SignSeconds * 1000) : 0;
}
inline std::uint16_t Held(Page page, float seconds)
{
    const int limit = Duration(page);
    if (!limit || !std::isfinite(seconds) || seconds < 0) return Idle;
    return std::uint16_t(std::min(float(limit - 1), seconds * 1000.f));
}
constexpr bool Valid(Frame s)
{
    if (s.page > Page::Busy || s.reason > Reason::Cancelled) return false;
    if (s.elapsed != Idle && (s.elapsed >= Duration(s.page) || s.reason != Reason::None)) return false;
    if (s.reason != Reason::None)
    {
        if (s.reason == Reason::TooLate || s.reason == Reason::NoSpawn)
        {
            if (s.page != Page::Blood) return false;
        }
        else if (s.page != (s.reason == Reason::NoPartner ? Page::Link : Page::Forge))
            return false;
    }
    if (s.page == Page::Weak) return s.value && s.value <= 100;
    if (Core(s.page)) return s.value <= 100 || s.value == NoBattery;
    return s.value == 0;
}
using Body = std::array<std::uint8_t, 8>;
constexpr Body Encode(Frame s)
{
    return {0xfd, 'R', 1, std::uint8_t(s.page), s.value, std::uint8_t(s.reason),
            std::uint8_t(s.elapsed), std::uint8_t(s.elapsed >> 8)};
}
enum class Parse { Other, Invalid, Accepted };
constexpr Parse Decode(std::span<const std::uint8_t> bytes, Frame& destination)
{
    if (bytes.size() < 2 || bytes[0] != 0xfd || bytes[1] != 'R') return Parse::Other;
    if (bytes.size() != Body{}.size() || bytes[2] != 1) return Parse::Invalid;
    Frame s{Page(bytes[3]), bytes[4], Reason(bytes[5]), std::uint16_t(bytes[6] | bytes[7] << 8)};
    if (!Valid(s)) return Parse::Invalid;
    destination = s;
    return Parse::Accepted;
}

struct Sender
{
    Frame last;
    float refresh{};
    bool Due(Frame next, float now) const
    {
        return last != next || (next.page != Page::Hidden && now >= refresh);
    }
    void Sent(Frame s, float now) { last = s; refresh = now + Refresh; }
};
struct Display
{
    Frame frame;
    double received{};
    bool Visible(double now) const
    {
        return frame.page != Page::Hidden && now >= received && now - received < 2 * Refresh;
    }
    int Degrees(double now) const
    {
        if (!Visible(now)) return 0;
        if (frame.page == Page::Weak || (Core(frame.page) && frame.value != NoBattery))
            return int(frame.value) * 360 / 100;
        if (frame.elapsed == Idle || !Duration(frame.page)) return 0;
        // Smooth one server sample interval. A stall cannot finish an action.
        const double ms = frame.elapsed + std::min(100., (now - received) * 1000.);
        return std::min(359, int(ms * 360. / Duration(frame.page)));
    }
};
}
