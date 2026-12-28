// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <iosfwd>
#include <string_view>

namespace vgui { class ISurface; }

namespace csol::client::head_name
{
constexpr int Slots = 32;
constexpr bool Valid(int i) { return i >= 1 && i <= Slots; }
enum class Mode { Off, Name, Mark };
constexpr Mode Select(float value)
{
    // The original uses cvttss2si and compares the result to 1 and 2.
    // Range tests avoid undefined conversions for NaN and huge cvar values.
    return value >= 1 && value < 2 ? Mode::Name :
        value >= 2 && value < 3 ? Mode::Mark : Mode::Off;
}

enum class Team : std::uint8_t { None, CT, Terrorist };
struct Player
{
    Team team{};
    bool dead{};
    int message{}, repeats{};

    bool Track(int sequence, int localSequence)
    {
        // Never pick up a stale entity on a new slot or after a reset.
        if (sequence <= 0 || (sequence != message && sequence != localSequence)) return false;
        if (sequence != message) { message = sequence; repeats = 0; }
        else if (repeats > 60) return false;
        else ++repeats;
        return true;
    }
    void ForgetPosition() { message = repeats = 0; }
};

struct Roster
{
    std::array<Player, Slots + 1> players{};
    int next{1};

    // One player-info refresh per frame, all projected labels per redraw.
    int Advance()
    {
        const int i = next;
        next = next == Slots ? 1 : next + 1;
        return i;
    }
    int TeamInfo(const void* data, int size)
    {
        if (!data || size < 1) return 0;
        const auto* bytes = static_cast<const unsigned char*>(data);
        const int i = bytes[0];
        if (!Valid(i)) return 0;
        const std::string_view name = size >= 3 && size <= 13 && !bytes[size - 1] ?
            std::string_view(reinterpret_cast<const char*>(bytes + 1), size - 2) : std::string_view{};
        auto& player = players[i];
        player.team = name == "CT" ? Team::CT : name == "TERRORIST" ? Team::Terrorist : Team::None;
        player.ForgetPosition();
        return i;
    }
    int ScoreAttrib(const void* data, int size)
    {
        if (!data || size != 2) return 0;
        const auto* bytes = static_cast<const unsigned char*>(data);
        const int i = bytes[0];
        if (!Valid(i)) return 0;
        auto& player = players[i];
        player.dead = (bytes[1] & 1) != 0;
        if (!player.dead) return 0;
        player.ForgetPosition();
        return i;
    }
    bool Teammate(int local, int i) const
    {
        return Valid(local) && Valid(i) && i != local &&
            players[local].team != Team::None && players[i].team == players[local].team &&
            !players[i].dead;
    }
};

// One ordinary HeadNameLabel has a single text image in slot 1. Its
// 2px pre-offset contributes once in ComputeAlignment and once again in
// GetContentSize. Paint adds it back at the start of the glyph run.
struct GlyphRun
{
    static constexpr int PreOffset = 2;
    int width{}, count{};
    std::array<int, 32> advances{};
    std::array<wchar_t, 32> glyphs{};

    template<class Metrics>
    void Measure(std::wstring_view name, Metrics& surface, unsigned long face)
    {
        width = count = 0;
        if (name.size() >= glyphs.size() || !face) return;
        int pen = 0;
        for (std::size_t i = 0; i < name.size(); ++i)
        {
            // TextImage (02CD35A3 / 02CD3D8C) consumes mnemonic prefixes.
            // A pair of ampersands prints one; a final single one measures
            // but does not paint.
            const bool finalPrefix = name[i] == L'&' && i + 1 == name.size();
            if (name[i] == L'&' && !finalPrefix) ++i;
            const auto ch = name[i];
            int a{}, b{}, c{};
            surface.GetCharABCwide(face, ch, a, b, c);
            width += a + b + c;
            if (finalPrefix) break;
            advances[count] = pen;
            glyphs[count++] = ch;
            pen += surface.GetCharacterWidth(face, ch);
        }
    }
    int TextOffset() const { return (width + 2 * PreOffset) / 2 - PreOffset; }
};

struct Anchor
{
    float x{}, y{};
    bool Screen(int width, int height, int offset, int& left, int& top, bool icon = false) const
    {
        if (width <= 0 || height <= 0 || width > 65535 || height > 65535 ||
            offset < 0 || !std::isfinite(x) || !std::isfinite(y) ||
            x < -1 || x > 1 || y < -1 || y > 1) return false;
        const float w = float(width / 2), h = float(height / 2);
        // 029A9C94 and 181383A1D subtract the icon offset *before*
        // truncation. The text branch instead truncates the anchor first.
        const float px = w + w * x;
        left = icon ? int(px - 15.f) : int(px) - offset;
        top = int(h - h * y);
        return true;
    }
};

void Initialize();
void Reset();
void ResetLife();
void VideoInit(vgui::ISurface* surface);
void Prepare(vgui::ISurface* surface, unsigned long defaultFont);
void Collect(bool active);
void Paint(vgui::ISurface& surface, int width, int height);
void Diagnostics(std::ostream& out);
}
