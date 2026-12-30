// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../runtime.hpp"
#include "../../user_message_chain.hpp"
#include "../../overlay_layers.hpp"
#include "ze_counter_hud.hpp"
#include "../../../scenario/core/ze_counter.hpp"
#include "../../../scenario/core/scenario_localization.hpp"
#include "../../../scenario/core/scenario_round_hud.hpp"
#include "../../../image_codec.hpp"
#include <cstring>
#include <map>
#include <string>
#include <VGUI/ISurface.h>
#include <VGUI/IScheme.h>
#include <IVGUI2Extension.h>

namespace csol::client
{
namespace
{
namespace zc = csol::scenario::ze_counter;
pfnUserMsgHook previousMP{}, previousInit{};
IVGUI2Extension* extension{};
vgui::ISurface* surface{};
vgui::ISchemeManager* schemes{};
void* privateFont{};
bool gameUI{}, console{}, requested{}, reported{};
// Message state (1813A9BD0): label/count/time of the last update.
bool shown{};
float updated{};
std::string label;
int count{};
// Prepared presentation; rebuilt in HUD_Redraw only when the text changes.
bool textDirty{true};
std::wstring titleText, countText;
int titleX{}, titleY{}, countX{}, countY{};
int texture{};
vgui::HFont titleFont{}, countFont{};
int fontScreenWidth{}, fontScreenHeight{};
ULONGLONG retry{};
std::u16string localization;
bool localizationLoaded{};
std::map<std::string, std::wstring, std::less<>> labels;
std::uint64_t epoch{};

void Report(const char* what)
{
    if (!reported) engine.Con_DPrintf("CSOLSupport: ze_counter HUD: %s\n", what);
    reported = true;
}

CreateInterfaceFn VGuiFactory()
{
    const auto module = reinterpret_cast<HINTERFACEMODULE>(GetModuleHandleA("vgui2.dll"));
    return module ? Sys_GetFactory(module) : nullptr;
}

std::wstring Widen(std::string_view text)
{
    std::wstring out;
    out.reserve(text.size());
    for (const unsigned char c : text) out.push_back(wchar_t(c));
    return out;
}

// vgui Label::SetText resolves a leading '#' through localization and shows
// the raw token when it is absent. The table is read once, on first use.
const std::wstring& Localize(const std::string& text)
{
    if (const auto found = labels.find(text); found != labels.end()) return found->second;
    std::wstring value = Widen(text);
    if (text.size() > 1 && text[0] == '#')
    {
        if (!localizationLoaded)
        {
            localizationLoaded = true;
            const auto bytes = ReadResource(scenario_hud::LocalizationPath);
            if (bytes.size() >= 2 && bytes.size() % 2 == 0 && bytes[0] == std::byte{0xff} && bytes[1] == std::byte{0xfe})
            {
                localization.reserve(bytes.size() / 2 - 1);
                for (std::size_t i = 2; i < bytes.size(); i += 2)
                    localization += char16_t(std::to_integer<unsigned>(bytes[i]) |
                        (std::to_integer<unsigned>(bytes[i + 1]) << 8));
                while (!localization.empty() && !localization.back()) localization.pop_back();
            }
            else Report("cso_chn.txt must be UTF16LE");
        }
        const std::u16string key(text.begin() + 1, text.end());
        scenario_hud::LocalizedTokens tokens;
        std::string error;
        if (!localization.empty() && scenario_hud::ReadLocalizedTokens(localization, {key}, tokens, error))
            if (const auto token = tokens.find(key); token != tokens.end())
                value.assign(token->second.begin(), token->second.end());
    }
    return labels.emplace(text, std::move(value)).first->second;
}

bool LoadResources(int screenWidth, int screenHeight)
{
    if (texture && titleFont && countFont) return true;
    if (GetTickCount64() < retry) return false;
    retry = GetTickCount64() + 5000;
    const auto owner = epoch;
    try
    {
        if (!texture)
        {
            const auto image = DecodeTGA(ReadResource(zc::Background));
            if (owner != epoch) return false;
            if (image.Width != zc::Panel.w || image.Height != zc::Panel.h)
                throw std::runtime_error("countdown background dimensions changed");
            const int candidate = surface->CreateNewTextureID(true);
            if (candidate) surface->DrawSetTextureRGBA(candidate, image.RGBA.data(), image.Width, image.Height, 1, true);
            if (owner != epoch) { if (candidate) surface->DeleteTextureByID(candidate); return false; }
            texture = candidate;
        }
        if (!privateFont)
        {
            const auto bytes = ReadResource(scenario_hud::FontPath);
            DWORD fonts{};
            privateFont = AddFontMemResourceEx(const_cast<std::byte*>(bytes.data()), DWORD(bytes.size()), nullptr, &fonts);
            if (!privateFont) throw std::runtime_error("DFYuanW9-GB font registration failed");
        }
        if (!titleFont || !countFont)
        {
            if (!schemes)
            {
                const auto factory = VGuiFactory();
                schemes = factory ? static_cast<vgui::ISchemeManager*>(factory(VGUI_SCHEME_INTERFACE_VERSION, nullptr)) : nullptr;
            }
            if (!schemes) throw std::runtime_error("VGUI_Scheme009 unavailable from vgui2.dll");
            if (ReadResource(zc::SchemePath).empty()) throw std::runtime_error("missing ze_counter font scheme");
            const auto handle = schemes->LoadSchemeFromFile(zc::SchemePath, zc::SchemeTag);
            auto* scheme = handle ? schemes->GetIScheme(handle) : nullptr;
            const auto* revision = scheme ? scheme->GetResourceString(zc::RevisionKey) : nullptr;
            if (!revision || std::string_view(revision) != "1") throw std::runtime_error("invalid ze_counter font scheme");
            // Original GetFont(name, proportional=false) on the panel scheme.
            const auto title = scheme->GetFont(zc::TitleFont, false);
            const auto value = scheme->GetFont(zc::CountFont, false);
            if (owner != epoch) return false;
            if (!title || !value) throw std::runtime_error("ze_counter Age/ResultBig font unavailable");
            titleFont = title; countFont = value;
            fontScreenWidth = screenWidth; fontScreenHeight = screenHeight;
            textDirty = true;
        }
        return true;
    }
    catch (const std::exception& error) { Report(error.what()); }
    return false;
}

void PaintCounter()
{
    if (!requested) return;
    requested = false;
    if (!surface || gameUI || console || !texture || !titleFont || !countFont || textDirty) return;
    const auto root = surface->GetEmbeddedPanel();
    if (!root) return;
    const auto& p = zc::Panel;
    const auto& c = zc::Color;
    surface->PushMakeCurrent(root, false);
    surface->DrawSetColor(255, 255, 255, 255);
    surface->DrawSetTexture(texture);
    surface->DrawTexturedRect(p.x, p.y, p.x + p.w, p.y + p.h);
    surface->DrawSetTextColor(c[0], c[1], c[2], c[3]);
    surface->DrawSetTextFont(titleFont);
    surface->DrawSetTextPos(titleX, titleY);
    surface->DrawPrintText(titleText.c_str(), int(titleText.size()));
    surface->DrawSetTextFont(countFont);
    surface->DrawSetTextPos(countX, countY);
    surface->DrawPrintText(countText.c_str(), int(countText.size()));
    surface->DrawFlushText();
    surface->PopMakeCurrent(root);
}

class Overlay final : public IVGUI2Extension_BaseUICallbacks
{
public:
    int GetAltitude() const override { return 20; }
    void Initialize(CreateInterfaceFn*, int) override {}
    void Start(cl_enginefuncs_s*, int) override {}
    void Shutdown() override { ShutdownZeCounterHud(); }
    void Key_Event(int&, int&, const char*&, VGUI2Extension_CallbackContext*) override {}
    void CallEngineSurfaceAppProc(void*&, void*&, VGUI2Extension_CallbackContext*) override {}
    void CallEngineSurfaceWndProc(void*&, unsigned int&, unsigned int&, long&, VGUI2Extension_CallbackContext*) override {}
    void Paint(int&, int&, int&, int&, VGUI2Extension_CallbackContext* context) override
    { if (context->IsPost) QueueOverlayPaint(OverlayLayer::ZeCounter, PaintCounter); }
    void HideGameUI(VGUI2Extension_CallbackContext* context) override { if (context->IsPost) gameUI = false; }
    void ActivateGameUI(VGUI2Extension_CallbackContext* context) override { if (!context->IsPost) gameUI = true; }
    void HideConsole(VGUI2Extension_CallbackContext* context) override { if (context->IsPost) console = false; }
    void ShowConsole(VGUI2Extension_CallbackContext* context) override { if (!context->IsPost) console = true; }
} overlay;

// MPToCL {65, string label, short count} (client 1811B1CA0 case 65).
int Receive(const char* name, int size, void* data)
{
    const auto* bytes = static_cast<const unsigned char*>(data);
    if (!bytes || size < 4 || bytes[0] != zc::Message) return previousMP ? previousMP(name, size, data) : 1;
    SynchronizeSession();
    const auto* text = reinterpret_cast<const char*>(bytes + 1);
    const auto length = strnlen(text, std::size_t(size - 1));
    if (length + 1 + 2 + 1 != std::size_t(size)) return 1;
    label.assign(text, length);
    count = std::int16_t(bytes[size - 2] | (bytes[size - 1] << 8));
    updated = float(engine.GetClientTime());
    shown = true; textDirty = true;
    return 1;
}
int Init(const char* name, int size, void* data)
{
    ResetZeCounterHud();
    return previousInit ? previousInit(name, size, data) : 1;
}
}

void InitializeZeCounterHud()
{
    InstallChainedUserMessage("MPToCL", Receive, previousMP);
    // Viewport reset 18139C8E0 calls 18139DC90 (time = 0); mapped to InitHUD
    // like the other viewport children reset there.
    InstallChainedUserMessage("InitHUD", Init, previousInit);
    if (!extension)
    {
        const auto factory = api->GetEngineFactory();
        surface = factory ? static_cast<vgui::ISurface*>(factory(VGUI_SURFACE_INTERFACE_VERSION, nullptr)) : nullptr;
        const auto module = api->GetPluginModuleHandleByBaseFileName("VGUI2Extension");
        const auto pluginFactory = module ? Sys_GetFactory(module) : nullptr;
        extension = pluginFactory ? static_cast<IVGUI2Extension*>(pluginFactory(VGUI2_EXTENSION_INTERFACE_VERSION, nullptr)) : nullptr;
        if (extension && surface) extension->RegisterBaseUICallbacks(&overlay);
    }
}

void PrepareZeCounterHud(int intermission)
{
    requested = false;
    if (!shown || !surface || intermission) return;
    if (!zc::Visible(shown, updated, float(engine.GetClientTime()))) return;
    if (engine.pfnGetCvarFloat("hud_draw") == 0) return;
    int screenWidth{}, screenHeight{};
    surface->GetScreenSize(screenWidth, screenHeight);
    if (titleFont && (screenWidth != fontScreenWidth || screenHeight != fontScreenHeight))
    { titleFont = countFont = 0; retry = 0; }
    if (!LoadResources(screenWidth, screenHeight)) return;
    if (textDirty)
    {
        titleText = Localize(label);
        countText = std::to_wstring(count); // sprintf "%d"
        int width{}, height{};
        const auto& p = zc::Panel;
        surface->GetTextSize(titleFont, titleText.c_str(), width, height);
        titleX = p.x + zc::Centered(zc::Title.x, zc::Title.w, width);
        titleY = p.y + zc::Centered(zc::Title.y, zc::Title.h, height);
        surface->GetTextSize(countFont, countText.c_str(), width, height);
        countX = p.x + zc::Centered(zc::Count.x, zc::Count.w, width);
        countY = p.y + zc::Centered(zc::Count.y, zc::Count.h, height);
        textDirty = false;
    }
    requested = true;
}

void ResetZeCounterHud()
{
    shown = false; updated = 0; label.clear(); count = 0; requested = false; textDirty = true;
}

void InvalidateZeCounterResources()
{
    ++epoch;
    const int retired = texture;
    texture = 0; titleFont = countFont = 0; retry = 0; reported = false; textDirty = true; requested = false;
    localization.clear(); localizationLoaded = false; labels.clear();
    if (surface && retired) surface->DeleteTextureByID(retired);
}

void ShutdownZeCounterHud()
{
    ResetZeCounterHud();
    InvalidateZeCounterResources();
    if (privateFont) RemoveFontMemResourceEx(privateFont);
    privateFont = nullptr;
    if (extension && surface) extension->UnregisterBaseUICallbacks(&overlay);
    extension = nullptr; surface = nullptr; schemes = nullptr; gameUI = console = false;
}
}
