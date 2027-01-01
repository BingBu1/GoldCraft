// SPDX-License-Identifier: GPL-3.0-or-later
// Part of scenario_round_hud_client.cpp. Uses its surface, lifecycle,
// registered font family and main-thread VFS access.
#include "raid_panel.hpp"
#include "scenario_map_vote.hpp"
#include "../../buy_menu.hpp"
#include "../../characters.hpp"
#include "../../weapons/weapon_inventory.hpp"
#include "../../../scenario/custom/raid_panel_images.hpp"
#include <bcrypt.h>
#include <VGUI/IScheme.h>
#include <cstring>

namespace csol::client::raid_panel
{
namespace
{
enum Texture { Window, Disc, Gauge, Button, Count };
using Handles = std::array<int, Count>;
Handles images{};
std::array<Point, 360> ends{};
vgui::HFont font{}, smooth{};
int centerWidth{}, centerLength{};
std::array<wchar_t, 16> center{};
unsigned expired{}, lostLife{};

// Incoming game time can be corrected backwards as snapshots arrive.
// Only a monotonic timestamp drives our local sample age, never completion.
double Stamp() { return double(GetTickCount64()) * .001; }
data::Display display{};
unsigned generation{}, accepted{}, rejected{}, draws{}, loads{}, edits{};
int degrees{}, lineTall{}, maxWidth{};
bool tried{}, dirty{};
std::array<wchar_t, 16> binding{};
ULONGLONG nextBinding{};
Lines labels;
std::array<int, 4> widths{}, lengths{};

void Support(bool ready)
{
    const auto* support = engine.pfnGetCvarPointer ? engine.pfnGetCvarPointer(data::Capability) : nullptr;
    if (support && (support->flags & FCVAR_USERINFO) && engine.Cvar_SetValue &&
        support->value != (ready ? 1.f : 0.f))
        engine.Cvar_SetValue(data::Capability, ready ? 1.f : 0.f);
}
void Initialize()
{
    if (!engine.pfnGetCvarPointer || !engine.pfnRegisterVariable) return;
    if (!engine.pfnGetCvarPointer(data::Capability))
        engine.pfnRegisterVariable(data::Capability, "0", FCVAR_USERINFO);
    Support(false);
}

void Reset()
{
    display = {};
    labels = {};
    dirty = true;
    degrees = maxWidth = centerWidth = centerLength = 0;
    nextBinding = 0;
}
void Free(vgui::ISurface* s, Handles retired)
{
    if (s) for (int id : retired) if (id > 0) s->DeleteTextureByID(id);
}
void Invalidate(vgui::ISurface* s)
{
    ++generation;
    const auto retired = images;
    images = {};
    font = 0;
    tried = false;
    Reset();
    // ExitGame can run after the engine has already destroyed its cvars.
    // Re-evaluate capability on the next live resource load only.
    Free(s, retired);
}

csol::Image Original(unsigned i)
{
    const auto& item = data::Images[i];
    const auto bytes = ReadResource(item.path);
    std::array<unsigned char, 32> digest{};
    if (bytes.size() > 65536 || BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0,
            reinterpret_cast<PUCHAR>(const_cast<std::byte*>(bytes.data())), ULONG(bytes.size()),
            digest.data(), ULONG(digest.size())) != 0)
        throw std::runtime_error(item.path);
    constexpr char hex[] = "0123456789abcdef";
    for (unsigned k = 0; k < digest.size(); ++k)
        if (item.sha256[k * 2] != hex[digest[k] >> 4] || item.sha256[k * 2 + 1] != hex[digest[k] & 15])
            throw std::runtime_error(item.path);
    auto im = DecodeTGA(bytes);
    if (int(im.Width) != item.width || int(im.Height) != item.height) throw std::runtime_error(item.path);
    return im;
}

csol::Image FrameImage()
{
    // Fixed corners, 1px strips and a 1px center. Assemble once to avoid
    // nine texture binds for every display of this fixed-size panel.
    constexpr Box area{0, 0, 278, 154};
    csol::Image frame{area.w, area.h};
    frame.RGBA.resize(area.w * area.h * 4);
    for (int n = 0; n < 9; ++n)
    {
        const auto part = Original(n);
        const Box b = Slice(area, n);
        for (int y = 0; y < b.h; ++y)
        {
            const auto* row = part.RGBA.data() + (part.Height == 1 ? 0 : y * part.Width * 4);
            auto* dest = frame.RGBA.data() + ((b.y + y) * area.w + b.x) * 4;
            if (part.Width == 1)
                for (int x = 0; x < b.w; ++x) std::memcpy(dest + x * 4, row, 4);
            else std::memcpy(dest, row, b.w * 4);
        }
    }
    return frame;
}

vgui::HFont DefaultFont(vgui::ISurface& s)
{
    // Same isolated ClientScheme Default as the ZBS wall label. The
    // panel inherits its non-proportional parent, unlike player names.
    const auto module = reinterpret_cast<HINTERFACEMODULE>(GetModuleHandleA("vgui2.dll"));
    const auto factory = module ? Sys_GetFactory(module) : nullptr;
    auto* manager = factory ? static_cast<vgui::ISchemeManager*>(factory(VGUI_SCHEME_INTERFACE_VERSION, nullptr)) : nullptr;
    if (!manager) return 0;
    const auto index = manager->LoadSchemeFromFile("resource/csol/wall/v1/WallUpgradeScheme.res", "CSOLWallUpgradeV1");
    auto* scheme = index ? manager->GetIScheme(index) : nullptr;
    const char* version = scheme ? scheme->GetResourceString("CSOLWallUpgradeRevision") : nullptr;
    if (!version || std::string_view(version) != "1") return 0;
    const auto normal = scheme->GetFont("Default", false);
    if (!normal) return 0;
    // VGUI2Extension disables CJK antialiasing without CUSTOM. Keep
    // Default's actual language-dependent height and use its own face.
    const int height = s.GetFontTall(normal);
    if (height <= 0) return 0;
    if (!smooth)
    {
        const auto candidate = s.CreateFont();
        if (candidate && s.AddGlyphSetToFont(candidate, "DFYuanW9-GB", height, 0, 0, 0,
                vgui::FONTFLAG_ANTIALIAS | vgui::FONTFLAG_CUSTOM, 0, 0xffff))
            smooth = candidate;
    }
    if (smooth && s.GetFontTall(smooth) == height)
    {
        int w1{}, h1{}, w2{}, h2{};
        constexpr auto reference = L"护盾 净化 契约 50% E";
        s.GetTextSize(normal, reference, w1, h1);
        s.GetTextSize(smooth, reference, w2, h2);
        if (w1 > 0 && w1 == w2 && h1 == h2) return smooth;
    }
    return normal;
}

void Load(vgui::ISurface& s)
{
    const unsigned owner = generation;
    tried = true;
    Handles next{};
    try
    {
        if (!Exists(data::Images[Button + 8].path))
        {
            Support(false);
            return; // classic or earlier server
        }
        const auto normal = DefaultFont(s);
        const int tall = normal ? s.GetFontTall(normal) : 0;
        if (!normal || tall <= 0) throw std::runtime_error("ClientScheme Default");
        for (unsigned i = 0; i < next.size(); ++i)
        {
            if (owner != generation) break;
            const auto source = i == Window ? FrameImage() : Original(i + 8);
            if (owner != generation) break;
            next[i] = s.CreateNewTextureID(true);
            if (owner != generation) break;
            if (next[i] <= 0) throw std::runtime_error("texture ID");
            s.DrawSetTextureRGBA(next[i], source.RGBA.data(), source.Width, source.Height, 1, true);
        }
        if (owner == generation)
        {
            font = normal;
            lineTall = tall;
            images = next;
            ends = Endpoints();
            ++loads;
            dirty = true;
            Support(true);
            return;
        }
    }
    catch (const std::exception& e)
    {
        if (engine.Con_DPrintf) engine.Con_DPrintf("CSOLSupport: ZBS use panel unavailable: %s\n", e.what());
    }
    Free(&s, next);
    if (owner == generation) Support(false);
}

bool Receive(const void* payload, int size)
{
    Frame next;
    const auto result = data::Decode({static_cast<const std::uint8_t*>(payload), std::size_t(size)}, next);
    if (result == data::Parse::Other) return false;
    if (result == data::Parse::Invalid) { ++rejected; return true; }
    ++accepted;
    if (next.page == Page::Hidden) { Reset(); return true; }
    const auto& old = display.frame;
    dirty |= next.page != old.page || next.reason != old.reason ||
        (next.elapsed == data::Idle) != (old.elapsed == data::Idle) ||
        (next.page == Page::Weak ? (next.value + 9) / 10 != (old.value + 9) / 10 : next.value != old.value);
    display = {next, Stamp()};
    return true;
}

void Binding()
{
    if (!engine.Key_LookupBinding) return;
    const auto now = GetTickCount64();
    if (now < nextBinding) return;
    nextBinding = now + 250;
    const char* name = engine.Key_LookupBinding("+use");
    if (!name || !*name) name = engine.Key_LookupBinding("use");
    std::array<wchar_t, 16> value{};
    if (name)
        for (unsigned i = 0; i + 1 < value.size() && name[i] >= 32 && name[i] < 127; ++i)
            value[i] = name[i] >= 'a' && name[i] <= 'z' ? wchar_t(name[i] - 'a' + 'A') : wchar_t(name[i]);
    if (value != binding) { binding = value; dirty = true; }
}

void Prepare(vgui::ISurface* s, bool hasFont)
{
    if (!s || !hasFont || !ResourceReadsAllowed()) return;
    if (!tried) Load(*s);
    if (!font || display.frame.page == Page::Hidden) return;
    if (!display.Visible(Stamp())) { ++expired; Reset(); return; }
    if (view.health <= 0 || view.spectator) { ++lostLife; Reset(); return; }
    Binding();
    if (!dirty) return;
    dirty = false;
    ++edits;
    const bool hasKey = data::HasKey(display.frame.page);
    const auto key = std::wstring_view(binding.data());
    labels = Describe(display.frame, binding.data());
    center = CenterText(display.frame, key);
    centerLength = int(std::wcslen(center.data()));
    int tall{};
    if (centerLength)
    {
        s->GetTextSize(font, center.data(), centerWidth, tall);
        if (centerWidth > 54) centerLength = 0;
    }
    if (hasKey && key.empty())
    {
        labels.count = data::Contract(display.frame.page) ? 3 : 1;
        labels.Add(L"请先绑定“使用”键");
    }
    maxWidth = 0;
    for (int i = 0; i < labels.count; ++i)
    {
        const auto* line = labels.text[i].data();
        lengths[i] = int(std::wcslen(line));
        int h{};
        s->GetTextSize(font, line, widths[i], h);
        // Preserve even the longest engine key names inside the stock label.
        if (widths[i] > Position(480).label.w && hasKey && !key.empty() && std::wcschr(line, L'['))
        {
            const auto page = display.frame.page;
            const auto shortHint = page == Page::Lift ? L"[%ls] 搬运" :
                page == Page::Carry ? L"[%ls] 放下" :
                page == Page::Shield ? L"[%ls] 按住 1.5 秒破盾" :
                page == Page::Altar ? L"[%ls] 查看契约" :
                display.frame.elapsed == data::Idle ? L"[%ls] 短按切换 / 长按签约" : L"[%ls] 按住 1.2 秒签约";
            std::swprintf(labels.text[i].data(), labels.text[i].size(), shortHint, binding.data());
            lengths[i] = int(std::wcslen(line));
            s->GetTextSize(font, line, widths[i], h);
        }
        maxWidth = std::max(maxWidth, widths[i]);
    }
}

void DrawArc(vgui::ISurface& s, Box b, int angle)
{
    if (angle <= 0) return;
    s.DrawSetTexture(images[Gauge]);
    if (angle >= 360) { s.DrawTexturedRect(b.x, b.y, b.x + b.w, b.y + b.h); return; }
    const auto arc = Sector(angle, ends);
    // The original surface draws a fan. A generic GoldSrc polygon may
    // be clipped as convex, so use its independent triangles.
    const auto vertex = [&](Point p) { return vgui::VGuiVertex{b.x + p.x, b.y + p.y, p.x / 76.f, p.y / 76.f}; };
    for (int i = 1; i < arc.count; ++i)
    {
        vgui::VGuiVertex triangle[]{vertex({38, 38}), vertex(arc.edges[i]), vertex(arc.edges[i - 1])};
        s.DrawTexturedPolygon(triangle, 3);
    }
}

void Paint(vgui::ISurface& s, int height)
{
    if (!font || !labels.count || dirty || height < 332 ||
        view.health <= 0 || view.spectator || !ResourceReadsAllowed() || BuyMenuVisible() ||
        CharacterMenuVisible() || WeaponTextMenuVisible() || ScenarioMapVoteVisible()) return;
    const double now = Stamp();
    if (!display.Visible(now)) return;
    const auto shape = Position(height);
    const auto image = [&](Texture t, Box b)
    {
        s.DrawSetTexture(images[t]);
        s.DrawTexturedRect(b.x, b.y, b.x + b.w, b.y + b.h);
    };
    s.DrawSetColor(255, 255, 255, 255);
    image(Window, shape.background);
    image(Disc, shape.ring);
    degrees = display.Degrees(now);
    DrawArc(s, shape.ring, degrees);
    const bool use = data::HasKey(display.frame.page);
    const auto key = std::wstring_view(binding.data());
    if (use && key == L"E") image(Button, shape.key);
    s.DrawSetTextFont(font);
    s.DrawSetTextColor(255, 255, 255, 255);
    if (centerLength)
    {
        const auto circle = shape.ring;
        s.DrawSetTextPos(circle.x + (circle.w - centerWidth) / 2, circle.y + (circle.h - lineTall) / 2);
        s.DrawPrintText(center.data(), centerLength);
    }
    const auto b = shape.label;
    int y = b.y + (b.h - lineTall * labels.count) / 2;
    for (int i = 0; i < labels.count; ++i)
    {
        s.DrawSetTextPos(b.x + (b.w - widths[i]) / 2, y);
        s.DrawPrintText(labels.text[i].data(), lengths[i]);
        y += lineTall;
    }
    s.DrawFlushText();
    ++draws;
}

void Diagnostics(std::ostream& out)
{
    out << "raidPanel ready=" << (font != 0) << " loads=" << loads << " received=" << accepted
        << " rejected=" << rejected << " page=" << int(display.frame.page) << " value=" << int(display.frame.value)
        << " reason=" << int(display.frame.reason) << " held=" << display.frame.elapsed
        << " degrees=" << degrees << " tall=" << lineTall << " rows=" << labels.count << " width=" << maxWidth
        << " eKey=" << (std::wstring_view(binding.data()) == L"E") << " edits=" << edits << " draws=" << draws
        << " smooth=" << (smooth != 0 && font == smooth) << " expired=" << expired << " lostLife=" << lostLife << '\n';
}
}
}
