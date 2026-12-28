// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../runtime.hpp"
#include "../../user_message_chain.hpp"
#include "head_name.hpp"
#include "../../resource_refresh.hpp"
#include "../../../image_codec.hpp"
#include <bcrypt.h>
#include <VGUI/ISurface.h>
#include <triangleapi.h>
#include <algorithm>
#include <cstring>
#include <ostream>
#include <stdexcept>

namespace csol::client::head_name
{
namespace
{
struct Label
{
    std::array<char, 32> name{};
    std::array<wchar_t, 32> text{};
    int length{};
    GlyphRun run;
};
struct Visible
{
    int index;
    Anchor ndc;
};
Roster roster;
std::array<Label, Slots + 1> labels;
std::array<Visible, Slots> visible;
int count{};
Mode mode{};
cvar_t* option{};
vgui::HFont font{};
int fontHeight{}, iconTexture{};
bool iconAttempted{};
unsigned resourceGeneration{};
constexpr char Icon[] = "resource/basic/ourforces.tga";
constexpr int IconWidth = 22, IconHeight = 14;
pfnUserMsgHook previousTeam{}, previousScore{};
unsigned teams{}, scores{}, conversions{}, measured{}, names{}, marks{};

void Discard(int slot)
{
    labels[slot] = {};
    // A user message can arrive between Redraw and the VGUI paint pass.
    count = 0;
}
int TeamMessage(const char* name, int size, void* data)
{
    SynchronizeSession();
    if (const int slot = roster.TeamInfo(data, size)) { ++teams; Discard(slot); }
    return previousTeam ? previousTeam(name, size, data) : 1;
}
int ScoreMessage(const char* name, int size, void* data)
{
    SynchronizeSession();
    if (const int slot = roster.ScoreAttrib(data, size)) Discard(slot);
    ++scores;
    return previousScore ? previousScore(name, size, data) : 1;
}

void Refresh(int slot)
{
    hud_player_info_t info{};
    engine.pfnGetPlayerInfo(slot, &info);
    auto& label = labels[slot];
    const auto len = info.name ? strnlen(info.name, label.name.size()) : 0;
    if (!len || len >= label.name.size() || info.thisplayer || info.spectator)
    {
        label = {};
        roster.players[slot].ForgetPosition();
        return;
    }
    if (!std::memcmp(label.name.data(), info.name, len + 1)) return;
    label = {};
    std::memcpy(label.name.data(), info.name, len + 1);
    ++conversions;
    for (const auto page : {UINT(CP_UTF8), UINT(936)})
    {
        label.length = MultiByteToWideChar(page, MB_ERR_INVALID_CHARS, label.name.data(),
            int(len), label.text.data(), int(label.text.size()) - 1);
        if (label.length > 0) break;
    }
    // Print literal names only. Do not hand them to the localization or
    // format-string machinery, or let control characters span multiple rows.
    for (int n = 0; n < label.length; ++n)
        if (label.text[n] < L' ' || label.text[n] == 127) label.text[n] = L' ';
    label.text[label.length] = 0;
}

bool OriginalIcon(std::span<const std::byte> data)
{
    // Only consume the matching image already present in the local VFS.
    constexpr std::array<unsigned char, 32> expected{
        0xa0,0xe9,0x47,0xa1,0x00,0x7b,0xce,0x34,0x22,0x7b,0x11,0xe4,0x78,0xfb,0xb9,0x07,
        0x32,0xf2,0x3c,0x31,0xd5,0xc8,0x3f,0x3e,0x15,0x03,0x7e,0xba,0x45,0x1a,0xa9,0x0e};
    std::array<unsigned char, 32> digest{};
    return data.size() == 1276 && BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0,
        reinterpret_cast<PUCHAR>(const_cast<std::byte*>(data.data())), ULONG(data.size()),
        digest.data(), ULONG(digest.size())) == 0 && digest == expected;
}

void LoadIcon(vgui::ISurface& surface)
{
    const auto generation = resourceGeneration;
    iconAttempted = true;
    try
    {
        if (!Exists(Icon)) throw std::runtime_error("image not mounted");
        const auto bytes = ReadResource(Icon);
        if (generation != resourceGeneration) return;
        if (!OriginalIcon(bytes)) throw std::runtime_error("image identity mismatch");
        const auto image = DecodeTGA(bytes);
        if (image.Width != IconWidth || image.Height != IconHeight)
            throw std::runtime_error("image size mismatch");
        const int id = surface.CreateNewTextureID(true);
        if (id <= 0) throw std::runtime_error("texture allocation failed");
        if (generation == resourceGeneration)
            surface.DrawSetTextureRGBA(id, image.RGBA.data(), IconWidth, IconHeight, 1, true);
        if (generation == resourceGeneration) iconTexture = id;
        else surface.DeleteTextureByID(id);
    }
    catch (const std::exception& error)
    {
        engine.Con_DPrintf("CSOLSupport: cl_headname 2: %s: %s\n", Icon, error.what());
    }
}
}

void Initialize()
{
    option = engine.pfnGetCvarPointer("cl_headname");
    if (!option) option = engine.pfnRegisterVariable("cl_headname", "1", FCVAR_ARCHIVE);
    InstallChainedUserMessage("TeamInfo", TeamMessage, previousTeam);
    InstallChainedUserMessage("ScoreAttrib", ScoreMessage, previousScore);
    ResetLife();
}

void ResetLife()
{
    count = 0;
    for (auto& player : roster.players) player.ForgetPosition();
}

void Reset()
{
    roster = {};
    labels = {};
    count = 0;
    mode = Mode::Off;
}

void VideoInit(vgui::ISurface* surface)
{
    ++resourceGeneration;
    count = 0;
    font = 0;
    fontHeight = 0;
    iconAttempted = false;
    const int retired = iconTexture;
    iconTexture = 0;
    for (auto& label : labels) label.run.width = 0;
    if (surface && retired) surface->DeleteTextureByID(retired);
}

void Prepare(vgui::ISurface* surface, unsigned long defaultFont)
{
    if (!surface || !option || !ResourceReadsAllowed()) return;
    // 18137C255..281 + 1816B2E9E: ClientScheme Default, proportional.
    // CSO fixes font loading at 768/480. The round HUD already owns this
    // registered DFYuanW9-GB 9 -> 14, weight 0, antialiased, no shadow.
    if (font != defaultFont)
    {
        font = defaultFont;
        fontHeight = font ? surface->GetFontTall(font) : 0;
        for (auto& label : labels) label.run.width = 0;
    }
    if (!iconAttempted && Select(option->value) == Mode::Mark) LoadIcon(*surface);
}

void Collect(bool active)
{
    count = 0;
    const Mode next = active && option ? Select(option->value) : Mode::Off;
    if (next != mode)
    {
        if (next == Mode::Off) ResetLife();
        mode = next;
    }
    if (mode == Mode::Off || view.spectator || view.health <= 0 ||
        !engine.GetLocalPlayer || !engine.GetEntityByIndex || !engine.pfnGetPlayerInfo ||
        !engine.pTriAPI || !engine.pTriAPI->WorldToScreen) return;
    const auto* local = engine.GetLocalPlayer();
    if (!local || !Valid(local->index) || local->curstate.messagenum <= 0) return;
    const int self = local->index;
    const int refresh = roster.Advance();
    const int maximum = std::min(view.maxclients, Slots);
    for (int i = 1; i <= maximum; ++i)
    {
        if (!roster.Teammate(self, i)) continue;
        if (i == refresh) Refresh(i);
        if (!labels[i].length) continue;
        const auto* entity = engine.GetEntityByIndex(i);
        auto& track = roster.players[i];
        if (!entity || !entity->player || !entity->model || entity->index != i ||
            entity->curstate.spectator || entity->curstate.solid == SOLID_NOT ||
            (entity->curstate.effects & EF_NODRAW))
        {
            track.ForgetPosition();
            continue;
        }
        if (!track.Track(entity->curstate.messagenum, local->curstate.messagenum)) continue;
        float world[]{entity->origin[0], entity->origin[1], entity->origin[2] + 40.f};
        float ndc[3]{};
        if (!std::isfinite(world[0]) || !std::isfinite(world[1]) || !std::isfinite(world[2]) ||
            engine.pTriAPI->WorldToScreen(world, ndc) != 0) continue;
        visible[count++] = {i, {ndc[0], ndc[1]}};
    }
}

void Paint(vgui::ISurface& surface, int width, int height)
{
    const int size = count;
    count = 0;
    if (!size || !option || Select(option->value) != mode || !ResourceReadsAllowed()) return;
    const bool icon = mode == Mode::Mark;
    if (icon ? !iconTexture : (!font || fontHeight <= 0)) return;
    bool drewText = false;
    for (int k = 0; k < size; ++k)
    {
        const auto& item = visible[k];
        auto& label = labels[item.index];
        auto& run = label.run;
        if (!icon && !run.width)
        {
            run.Measure({label.text.data(), std::size_t(label.length)}, surface, font);
            ++measured;
        }
        int x{}, y{};
        if (!item.ndc.Screen(width, height, run.TextOffset(), x, y, icon)) continue;
        if (icon)
        {
            surface.DrawSetColor(255, 255, 255, 255);
            surface.DrawSetTexture(iconTexture);
            surface.DrawTexturedRect(x, y, x + IconWidth, y + IconHeight);
            ++marks;
            continue;
        }
        if (!run.count || run.width <= 0) continue;
        if (!drewText)
        {
            // ApplySchemeSettings replaces the constructor background with
            // LabelBgColor -> transparent ControlBG. 029A98BB resets only FG.
            surface.DrawSetTextFont(font);
            surface.DrawSetTextColor(255, 255, 255, 160);
            drewText = true;
        }
        for (int n = 0; n < run.count; ++n)
        {
            surface.DrawSetTextPos(x + run.advances[n], y);
            surface.DrawUnicodeChar(run.glyphs[n]);
        }
        ++names;
    }
    if (drewText) surface.DrawFlushText();
}

void Diagnostics(std::ostream& out)
{
    out << "cl_headname=" << (option ? option->value : -1.f)
        << " mode=" << int(mode) << " font=" << font << " teams=" << teams
        << " scores=" << scores << " converted=" << conversions << " measured=" << measured
        << " names=" << names << " marks=" << marks
        << " height=" << fontHeight << " icon=" << (iconTexture ? 1 : 0) << '\n';
}
}
