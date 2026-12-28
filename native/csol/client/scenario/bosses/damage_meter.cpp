// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../runtime.hpp"
#include "../../resource_refresh.hpp"
#include "../core/head_name.hpp"
#include "../../../image_codec.hpp"
#include "../../../scenario/core/scenario_round_hud.hpp"
#include "damage_meter.hpp"
#include <VGUI/ISurface.h>
#include <algorithm>
#include <cstring>
#include <ostream>

namespace csol::client::meter
{
namespace
{
using namespace damage_meter;
Board board;
struct ImageSlot
{
    const char* path;
    int width, height;
    int texture{};
};
ImageSlot images[]{
    {"resource/helperHud/damagebg.tga", 168, 47},
    {"resource/helperHud/damagetext.tga", 93, 21},
    {"resource/helperHud/mydamage.tga", 168, 47}
};
vgui::HFont chat{}, rankFont{};
int chatHeight{}, rankHeight{}, local{};
bool loaded{}, refresh{};
unsigned generation{}, accepted{}, painted{}, converted{}, formatted{};
unsigned shown{};
struct Row
{
    Entry value{};
    char name[32]{};
    head_name::GlyphRun nickname, damage, number;
    int bar{};
};
std::array<Row, 4> prepared;

int LocalPlayer()
{
    const char* level = engine.pfnGetLevelName ? engine.pfnGetLevelName() : nullptr;
    if (!level || !*level) return 0;
    const auto* entity = engine.GetLocalPlayer ? engine.GetLocalPlayer() : nullptr;
    return entity && head_name::Valid(entity->index) ? entity->index : 0;
}

// The offline packaging step can include the verified local image as data.
// Do not manufacture substitute artwork when an original isn't mounted.
std::span<const std::byte> Background()
{
    HMODULE module{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&images), &module)) return {};
    const auto item = FindResourceW(module, MAKEINTRESOURCEW(2300), MAKEINTRESOURCEW(10));
    if (!item || SizeofResource(module, item) != 31628) return {};
    const auto* bytes = static_cast<const std::byte*>(LockResource(LoadResource(module, item)));
    return bytes ? std::span<const std::byte>(bytes, 31628) : std::span<const std::byte>{};
}

void Load(vgui::ISurface& surface)
{
    loaded = true;
    const auto current = generation;
    for (auto& slot : images)
    {
        try
        {
            std::vector<std::byte> file;
            auto bytes = &slot == images ? Background() : std::span<const std::byte>{};
            if (bytes.empty())
            {
                if (!Exists(slot.path)) continue;
                file = ReadResource(slot.path);
                bytes = file;
            }
            if (current != generation) return;
            const auto image = DecodeTGA(bytes);
            if (image.Width != slot.width || image.Height != slot.height) continue;
            const int texture = surface.CreateNewTextureID(true);
            if (texture <= 0) continue;
            surface.DrawSetTextureRGBA(texture, image.RGBA.data(), slot.width, slot.height, 1, true);
            if (current != generation) { surface.DeleteTextureByID(texture); return; }
            slot.texture = texture;
        }
        catch (const std::exception& e)
        { engine.Con_DPrintf("CSOLSupport: %s: %s\n", slot.path, e.what()); }
    }
    if (!rankFont)
    {
        const auto id = surface.CreateFont();
        if (id && surface.AddGlyphSetToFont(id, "DFYuanW9-GB", 22, 0, 0, 0, vgui::FONTFLAG_ANTIALIAS, 0, 0xffff))
            rankFont = id;
    }
    if (rankFont) rankHeight = surface.GetFontTall(rankFont);
    if (chat) chatHeight = surface.GetFontTall(chat);
}

void Name(vgui::ISurface& surface, Row& row, int player)
{
    hud_player_info_t info{};
    if (engine.pfnGetPlayerInfo) engine.pfnGetPlayerInfo(player, &info);
    const auto size = info.name ? strnlen(info.name, sizeof(row.name)) : 0;
    if (!size || size >= sizeof(row.name))
    {
        row.name[0] = 0;
        row.nickname = {};
        return;
    }
    if (!std::memcmp(row.name, info.name, size + 1)) return;
    std::memcpy(row.name, info.name, size + 1);
    wchar_t name[32]{};
    int length{};
    ++converted;
    for (const auto cp : {UINT(CP_UTF8), UINT(936)})
    {
        length = MultiByteToWideChar(cp, MB_ERR_INVALID_CHARS, row.name, int(size), name, 31);
        if (length) break;
    }
    for (int i = 0; i < length; ++i)
        if (name[i] < L' ' || name[i] == 127) name[i] = L' ';
    auto& run = row.nickname;
    run.Measure({name, std::size_t(length)}, surface, chat);
    if (run.width <= BarWidth || run.count < 2) return;
    // TextImage 02CD4321..4411 skips the first character in its ellipsis
    // test. The parent Label still clips any glyph crossing its right edge.
    const int dot = surface.GetCharacterWidth(chat, L'.');
    const int first = run.advances[1];
    if (run.width - first <= BarWidth) return;
    for (int i = 1; i < run.count; ++i)
    {
        const int pen = run.advances[i];
        if (pen - first + surface.GetCharacterWidth(chat, run.glyphs[i]) + 3 * dot <= BarWidth) continue;
        run.count = i;
        for (int n = 0; n < 3 && run.count < int(run.glyphs.size()); ++n)
        {
            run.advances[run.count] = pen + n * dot;
            run.glyphs[run.count++] = L'.';
        }
        break;
    }
}

void Picture(vgui::ISurface& surface, const ImageSlot& slot, int x, int y)
{
    if (!slot.texture) return;
    surface.DrawSetColor(255, 255, 255, 255);
    surface.DrawSetTexture(slot.texture);
    surface.DrawTexturedRect(x, y, x + slot.width, y + slot.height);
}

void Label(vgui::ISurface& surface, const head_name::GlyphRun& run, int x, int y, int limit)
{
    for (int i = 0; i < run.count && run.advances[i] < limit; ++i)
    {
        surface.DrawSetTextPos(x + run.advances[i], y);
        surface.DrawUnicodeChar(run.glyphs[i]);
    }
}
}

damage_meter::Result Receive(std::span<const std::byte> data)
{
    using namespace damage_meter;
    if (data.empty()) return Result::Unrelated;
    if (data.size() == 1 && (data[0] == std::byte{9} || data[0] == std::byte{21}))
        Reset();
    if (data.size() == 8 && data[0] == std::byte{27} && data[1] == std::byte{3})
    {
        scenario_hud::Message clock;
        if (scenario_hud::DecodeMP(data, clock) == scenario_hud::ParseResult::Accepted)
        {
            board.Clock(clock.value, clock.total, clock.elapsed);
            if (!board.received) { shown = 0; prepared = {}; }
        }
    }
    Entry entry;
    const auto result = Decode(data, entry);
    if (result == Result::Accepted)
    {
        const int viewer = entry.rank >= 3 ? LocalPlayer() : 0;
        board.Apply(entry, viewer);
        refresh = true;
        ++accepted;
    }
    return result;
}

void Reset()
{
    board = {};
    local = 0;
    shown = 0;
    prepared = {};
    refresh = false;
}

bool Active() { return board.received; }

void Prepare(vgui::ISurface& surface, unsigned long chatFont)
{
    if (!chatFont || !ResourceReadsAllowed()) return;
    chat = chatFont;
    if (!loaded) Load(surface);
    if (!loaded || !rankFont || !Active()) return;
    const int viewer = LocalPlayer();
    if (!refresh && viewer == local) return;
    local = viewer;
    refresh = false;
    shown = 0;
    // Coalesce the three public records and a possible private update.
    // Paint consumes a complete frame without formatting, queries or I/O.
    for (unsigned i = 0; i < prepared.size(); ++i)
    {
        auto& row = prepared[i];
        if (!board.Visible(i, local)) { row = {}; continue; }
        const auto& next = board.rows[i];
        Name(surface, row, next.player);
        wchar_t text[32]{};
        if (!row.value.player || row.value.rank != next.rank)
        {
            const int count = std::swprintf(text, 32, L"%d", next.rank + 1);
            if (count > 0) row.number.Measure({text, std::size_t(count)}, surface, rankFont);
        }
        if (!row.value.player || row.value.hundreds != next.hundreds || row.value.percent != next.percent)
        {
            const int count = damage_meter::Format(text, next);
            if (count > 0) row.damage.Measure({text, std::size_t(count)}, surface, chat);
            ++formatted;
        }
        row.value = next;
        row.bar = board.Bar(i);
        shown |= 1u << i;
    }
}

void Paint(vgui::ISurface& surface, int width)
{
    using namespace damage_meter;
    if (!loaded || !Active() || !chat || !rankFont) return;
    const int x = width - Width;
    Picture(surface, images[1], x + 6, Top);
    int mine = -1;
    for (unsigned i = 0; i < prepared.size(); ++i)
    {
        if (!(shown & (1u << i))) continue;
        const auto& row = prepared[i];
        const int y = Top + RowY[i];
        const bool self = local == row.value.player;
        if (self) mine = y;
        Picture(surface, images[0], x, y);
        surface.DrawSetTextFont(rankFont);
        surface.DrawSetTextColor(255, 255, 255, 255);
        Label(surface, row.number, x + 10 + std::max(0, (24 - row.number.width) / 2),
              y + 14 + (19 - rankHeight) / 2, 24);
        surface.DrawSetTextFont(chat);
        surface.DrawSetTextColor(153, 204, 255, 255);
        const int offset = (BarHeight - chatHeight) / 2;
        Label(surface, row.nickname, x + 39, y + 8 + offset, BarWidth);
        if (row.bar)
        {
            if (self) surface.DrawSetColor(153, 204, 255, 120);
            else surface.DrawSetColor(255, 116, 110, 120);
            surface.DrawFilledRect(x + 39, y + 24, x + 39 + row.bar, y + 24 + BarHeight);
        }
        surface.DrawSetTextColor(255, 255, 255, 255);
        Label(surface, row.damage, x + 39 + std::max(0, BarWidth - row.damage.width),
              y + 24 + offset, BarWidth);
    }
    if (mine >= 0) Picture(surface, images[2], x, mine);
    ++painted;
}

void Release(vgui::ISurface* surface, bool shutdown)
{
    ++generation;
    for (auto& image : images)
    {
        if (surface && image.texture) surface->DeleteTextureByID(image.texture);
        image.texture = 0;
    }
    if (shutdown) rankFont = {};
    chat = {};
    prepared = {};
    loaded = false;
    refresh = true;
    shown = 0;
}

void Diagnostics(std::ostream& out)
{
    out << "bossMeter received=" << accepted << " shown=" << shown << " local=" << local
        << " draws=" << painted << " names=" << converted << " formatted=" << formatted
        << " fonts=" << chatHeight << ',' << rankHeight << " textures=";
    for (const auto& image : images) out << (image.texture != 0);
    for (const auto& r : prepared)
        out << ' ' << r.value.rank << ',' << r.value.player << ',' << r.value.hundreds
            << ',' << r.value.percent << ',' << r.bar;
    out << '\n';
}
}
