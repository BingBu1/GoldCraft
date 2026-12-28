// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../runtime.hpp"
#include "../../resource_refresh.hpp"
#include "../../overlay_layers.hpp"
#include "../../user_message_chain.hpp"
#include "boss_health.hpp"
#include "damage_meter.hpp"
#include "../../../scenario/bosses/boss_health.hpp"
#include "../../../scenario/custom/siren_health.hpp"
#include "../../../scenario/core/scenario_round_hud.hpp"
#include <cstring>
#include "../../../image_codec.hpp"
#include <ostream>
#include <cstdlib>
#include <cmath>
#include <algorithm>
#include <cwchar>
#include <map>
#include <string>
#include <VGUI/ISurface.h>
#include <IVGUI2Extension.h>

namespace csol::client
{
namespace
{
boss_health::State state;
siren_health::Health siren;
wchar_t sirenLabel[56]{};
int sirenLabelLength{};
std::uint64_t sirenDraws{};
vgui::ISurface* surface{};
IVGUI2Extension* extension{};
std::array<int, boss_health::Resources.size()> textures{};
std::array<int, boss_health::AbilityResources.size()> abilityTextures{};
// 029C7970 left images by path, loaded on first use. leftPath keeps the last
// non-null table entry, as the original keeps its image for null entries.
std::map<std::string, int> leftTextures;
const char* leftPath{};
int leftAppearance{-1};
vgui::HFont abilityFont{};
HANDLE abilityFontMemory{};
pfnUserMsgHook previousMessage{}, previousInit{}, previousHide{}, previousReset{}, previousSiren{};
bool prepared{}, requested{}, gameUI{}, console{};
int hidden{};
std::uint64_t accepted{}, malformed{};
std::uint64_t drawRequests{}, paintCallbacks{}, draws{};
std::array<float, 2> impact{}; // Original second CRT draw=pitch, first=yaw.
std::uint64_t impacts{}, stuns{};

void Release()
{
    meter::Release(surface);
    if (surface) for (const int texture : textures) if (texture) surface->DeleteTextureByID(texture);
    if (surface) for (const int texture : abilityTextures) if (texture) surface->DeleteTextureByID(texture);
    if (surface) for (const auto& [path, texture] : leftTextures) if (texture) surface->DeleteTextureByID(texture);
    leftTextures.clear();
    leftPath = nullptr;
    leftAppearance = -1;
    textures = {};
    abilityTextures = {};
    prepared = false;
}
void Prepare()
{
    if (prepared || !surface) return;
    prepared = true;
    for (std::size_t i = 0; i != textures.size(); ++i)
    {
        try
        {
            const auto image = DecodeTGA(ReadResource(boss_health::Resources[i]));
            if (image.Width != boss_health::Dimensions[i][0] || image.Height != boss_health::Dimensions[i][1])
                throw std::runtime_error("boss health image dimensions changed");
            const int texture = surface->CreateNewTextureID(true);
            if (texture) surface->DrawSetTextureRGBA(texture, image.RGBA.data(), image.Width, image.Height, 1, true);
            textures[i] = texture;
        }
        catch (const std::exception& error)
        { engine.Con_DPrintf("CSOLSupport: %s: %s\n", boss_health::Resources[i], error.what()); }
    }
    for (std::size_t i = 0; i < abilityTextures.size(); ++i)
    {
        try
        {
            const auto image = DecodeTGA(ReadResource(boss_health::AbilityResources[i]));
            if (image.Height != 24 || image.Width != (i == 1 ? 1 : 10))
                throw std::runtime_error("elite ability image dimensions changed");
            const int texture = surface->CreateNewTextureID(true);
            if (texture) surface->DrawSetTextureRGBA(texture, image.RGBA.data(), image.Width, image.Height, 1, true);
            abilityTextures[i] = texture;
        }
        catch (const std::exception& error)
        { engine.Con_DPrintf("CSOLSupport: %s: %s\n", boss_health::AbilityResources[i], error.what()); }
    }
    if (!abilityFontMemory)
    {
        try
        {
            const auto bytes = ReadResource("resource/font/df_gb_y9.ttf");
            DWORD count{};
            abilityFontMemory = AddFontMemResourceEx(const_cast<std::byte*>(bytes.data()), DWORD(bytes.size()), nullptr, &count);
        }
        catch (const std::exception& error)
        { engine.Con_DPrintf("CSOLSupport: elite font: %s\n", error.what()); }
    }
    if (abilityFontMemory && !abilityFont)
    {
        const auto font = surface->CreateFont();
        // Original ClientScheme ChatDefault: fixed14px, weight300, AA.
        if (font && surface->AddGlyphSetToFont(font, "DFYuanW9-GB", 14, 300, 0, 0,
            vgui::FONTFLAG_ANTIALIAS, 0, 0xffff)) abilityFont = font;
    }
}
void PaintAbilities(int width, int height, int panelX)
{
    const auto abilities = state.Abilities();
    if (!abilityFont || abilities.empty() || std::any_of(abilityTextures.begin(), abilityTextures.end(), [](int n){return !n;})) return;
    //029BAA90 creates the panel at the health background's x,113*h/768;
    // its width scales with screen width, while the labels retain25px height.
    const int panelWidth = int(float(width) * (1.0f/1024.0f) * 578.0f);
    const int panelHeight = int(float(height) / 768.0f * 52.0f);
    const int panelY = int(float(height) / 768.0f * 113.0f);
    int x = 9, y = 0;
    for (const int id : abilities)
    {
        const auto* name = boss_health::AbilityNames[id];
        int textWidth{}, textHeight{};
        surface->GetTextSize(abilityFont, name, textWidth, textHeight);
        const int labelWidth = textWidth + 20;
        if (x + labelWidth > panelWidth) { x = 9; y += 27; }
        if (y + 25 > panelHeight) break;
        const int left = panelX + x, top = panelY + y;
        surface->DrawSetColor(255,255,255,255);
        for (unsigned part = 0; part < abilityTextures.size(); ++part)
        {
            const int a = part == 0 ? left : part == 1 ? left + 10 : left + labelWidth - 10;
            const int b = part == 0 ? left + 10 : part == 1 ? left + labelWidth - 10 : left + labelWidth;
            surface->DrawSetTexture(abilityTextures[part]);
            surface->DrawTexturedRect(a,top,b,top+25);
        }
        surface->DrawSetTextFont(abilityFont); surface->DrawSetTextColor(255,255,255,255);
        surface->DrawSetTextPos(left+10,top+5);
        surface->DrawPrintText(name,static_cast<int>(std::wcslen(name)));
        x += labelWidth + 9;
    }
}
int LeftTexture()
{
    // Before any table entry: the generic left image (Resources[3]).
    if (!leftPath) return textures[3];
    const auto found = leftTextures.find(leftPath);
    if (found != leftTextures.end()) return found->second;
    int texture{};
    try
    {
        const auto image = DecodeTGA(ReadResource(leftPath));
        if (image.Width <= 0 || image.Height <= 0) throw std::runtime_error("empty boss health image");
        texture = surface->CreateNewTextureID(true);
        if (texture) surface->DrawSetTextureRGBA(texture, image.RGBA.data(), image.Width, image.Height, 1, true);
    }
    catch (const std::exception& error)
    { engine.Con_DPrintf("CSOLSupport: %s: %s\n", leftPath, error.what()); }
    leftTextures.emplace(leftPath, texture); // a failed load is not retried every frame
    return texture;
}
void PaintSiren(int width, int height, bool mainBoss)
{
    if (!siren.maximum) return;
    const int barWidth = std::min(width, std::clamp(width / 4, 180, 340));
    const int left = (width - barWidth) / 2;
    constexpr int scoreBottom = scenario_hud::Resources[unsigned(scenario_hud::Image::Background)].height;
    const int y = std::max(scoreBottom + 4, mainBoss ? height * 170 / 768 : 0);
    const int bottom = y + 24;
    surface->DrawSetColor(20, 24, 27, 216);
    surface->DrawFilledRect(left, y, left + barWidth, bottom + 4);
    surface->DrawSetColor(79, 65, 62, 255);
    surface->DrawFilledRect(left + 4, bottom - 3, left + barWidth - 4, bottom + 1);
    surface->DrawSetColor(211, 96, 68, 255);
    const int fill = int((barWidth - 8) * (double(siren.current) / siren.maximum));
    surface->DrawFilledRect(left + 4, bottom - 3, left + 4 + fill, bottom + 1);
    if (abilityFont)
    {
        surface->DrawSetTextFont(abilityFont);
        surface->DrawSetTextColor(255,255,255,255);
        surface->DrawSetTextPos(left + 6, y + 3);
        surface->DrawPrintText(sirenLabel, sirenLabelLength);
    }
    ++sirenDraws;
}

void Paint()
{
    ++paintCallbacks;
    if (!requested) return;
    requested = false;
    const auto* current = state.Current();
    if (!surface || !prepared || (!current && !siren.maximum && !meter::Active()) || gameUI || console || (hidden & 4) ||
        engine.pfnGetCvarFloat("hud_draw") == 0) return;
    int width{}, height{};
    surface->GetScreenSize(width, height);
    const auto root = surface->GetEmbeddedPanel();
    if (!root) return;
    if (meter::Active())
    {
        surface->PushMakeCurrent(root, false);
        meter::Paint(*surface, width);
        surface->DrawFlushText();
        surface->PopMakeCurrent(root);
    }
    if (siren.maximum)
    {
        surface->PushMakeCurrent(root, false);
        PaintSiren(width, height, current != nullptr);
        surface->DrawFlushText();
        surface->PopMakeCurrent(root);
    }
    if (!current) return;
    if (state.Appearance() != leftAppearance)
    {
        leftAppearance = state.Appearance();
        if (const auto* path = boss_health::LeftImage(leftAppearance)) leftPath = path;
    }
    const int left = LeftTexture();
    if (!left || !textures[1] || !textures[2]) return;
    const auto layout = boss_health::MakeLayout(width, height, current->ratio);
    surface->PushMakeCurrent(root, false);
    surface->DrawSetColor(255, 255, 255, 255);
    for (unsigned i = 0; i != layout.background.size(); ++i)
    {
        const auto& rectangle = layout.background[i];
        surface->DrawSetTexture(i == 0 ? left : textures[i]);
        surface->DrawTexturedRect(rectangle.x, rectangle.y,
            rectangle.x + rectangle.width, rectangle.y + rectangle.height);
    }
    const auto& bar = layout.gauge;
    const auto& color = layout.color;
    surface->DrawSetColor(color[0], color[1], color[2], color[3]);
    surface->DrawFilledRect(bar.x, bar.y, bar.x + bar.width, bar.y + bar.height);
    PaintAbilities(width, height, layout.background[0].x);
    surface->DrawFlushText();
    surface->PopMakeCurrent(root);
    ++draws;
}
class BossOverlay final : public IVGUI2Extension_BaseUICallbacks
{
public:
    int GetAltitude() const override { return 23; }
    void Initialize(CreateInterfaceFn*, int) override {}
    void Start(cl_enginefuncs_s*, int) override {}
    void Shutdown() override { ResetBossHealth(); meter::Release(nullptr, true); surface = nullptr; textures = {}; abilityTextures = {}; leftTextures.clear(); leftPath = nullptr; leftAppearance = -1; abilityFont = {}; prepared = false; }
    void Key_Event(int&, int&, const char*&, VGUI2Extension_CallbackContext*) override {}
    void CallEngineSurfaceAppProc(void*&, void*&, VGUI2Extension_CallbackContext*) override {}
    void CallEngineSurfaceWndProc(void*&, unsigned int&, unsigned int&, long&, VGUI2Extension_CallbackContext*) override {}
    void Paint(int&, int&, int&, int&, VGUI2Extension_CallbackContext* context) override
    { if (context->IsPost) QueueOverlayPaint(OverlayLayer::BossHealth, csol::client::Paint); }
    void HideGameUI(VGUI2Extension_CallbackContext* context) override { if (context->IsPost) gameUI = false; }
    void ActivateGameUI(VGUI2Extension_CallbackContext* context) override { if (!context->IsPost) gameUI = true; }
    void HideConsole(VGUI2Extension_CallbackContext* context) override { if (context->IsPost) console = false; }
    void ShowConsole(VGUI2Extension_CallbackContext* context) override { if (!context->IsPost) console = true; }
} overlay;
int Receive(const char* name, int size, void* data)
{
    SynchronizeSession();
    if (data && size >= 0)
    {
        const auto* bytes = static_cast<const unsigned char*>(data);
        const auto ranked = meter::Receive({static_cast<const std::byte*>(data), std::size_t(size)});
        if (ranked == damage_meter::Result::Malformed) { ++malformed; return 1; }
        if (ranked == damage_meter::Result::Accepted) { ++accepted; return 1; }
        boss_health::AbilityMessage abilities;
        const auto abilityParsed = boss_health::DecodeAbilities({static_cast<const std::byte*>(data), std::size_t(size)}, abilities);
        if (abilityParsed == boss_health::ParseResult::Malformed) { ++malformed; return 1; }
        if (abilityParsed == boss_health::ParseResult::Accepted) { state.ApplyAbilities(abilities); ++accepted; return 1; }
        if (size >= 2 && bytes[0] == 27 && bytes[1] == 26)
        {
            if (size != 4) { ++malformed; return 1; }
            const unsigned raw = unsigned(bytes[2]) | (unsigned(bytes[3]) << 8);
            const int appearance = raw < 0x8000 ? int(raw) : int(raw) - 0x10000;
            // Original02A5BAEC ->029CAB40 removes by appearance. Negative
            // types clear the whole table; no entity index is transmitted.
            if (appearance < 0) state.Reset();
            else state.Apply({appearance, 0, 0, 0, false});
            ++accepted;
            return 1;
        }
        if (size == 1 && bytes[0] == 3)
        {
            const int yaw = std::rand() % 10 + 10, pitch = std::rand() % 10 + 10;
            impact = {float(pitch & 1 ? -pitch : pitch), float(yaw & 1 ? -yaw : yaw)};
            ++impacts;
            return 1;
        }
        if (size == 2 && bytes[0] == 15 && bytes[1] == 3)
        {
            if (engine.pfnPlaySoundByNameAtPitch)
            { engine.pfnPlaySoundByNameAtPitch("zombi/TD_Stun.wav", 1, 100); ++stuns; }
            return 1;
        }
        boss_health::Message message;
        const auto parsed = boss_health::Decode({static_cast<const std::byte*>(data), std::size_t(size)}, message);
        if (parsed == boss_health::ParseResult::Malformed) { ++malformed; return 1; }
        if (parsed == boss_health::ParseResult::Accepted) { state.Apply(message); ++accepted; }
    }
    return previousMessage ? previousMessage(name, size, data) : 1;
}
int ReceiveSiren(const char*, int size, void* data)
{
    SynchronizeSession();
    static_assert(sizeof(siren) == siren_health::Bytes);
    if (!data || size != sizeof(siren)) { ++malformed; return 1; }
    siren_health::Health next{};
    std::memcpy(&next, data, sizeof(next));
    if (next.current < 0 || next.maximum < next.current || (next.current == 0 && next.maximum != 0))
    { ++malformed; return 1; }
    siren = next;
    if (siren.maximum)
        sirenLabelLength = std::swprintf(sirenLabel, std::size(sirenLabel), L"\u8b66\u7b1b\u5934   %d / %d",
                                         siren.current, siren.maximum);
    return 1;
}
int Init(const char* name, int size, void* data)
{ ResetBossHealth(); return previousInit ? previousInit(name, size, data) : 1; }
int ResetLife(const char* name, int size, void* data)
{
    impact = {};
    return previousReset ? previousReset(name, size, data) : 1;
}
int Hide(const char* name, int size, void* data)
{
    if (data && size == 1) hidden = *static_cast<unsigned char*>(data);
    return previousHide ? previousHide(name, size, data) : 1;
}
void Install(const char* name, pfnUserMsgHook hook, pfnUserMsgHook& previous)
{
    InstallChainedUserMessage(name, hook, previous);
}
}
void InitializeBossHealth()
{
    Install(siren_health::Message, ReceiveSiren, previousSiren);
    Install("MPToCL", Receive, previousMessage);
    Install("InitHUD", Init, previousInit);
    Install("ResetHUD", ResetLife, previousReset);
    Install("HideWeapon", Hide, previousHide);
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
void ResetBossHealth() { meter::Reset(); state.Reset(); siren = {}; hidden = 0; requested = false; impact = {}; }
void BossHealthFrame()
{
    if (!surface || !ResourceReadsAllowed() || (!state.Current() && !siren.maximum && !meter::Active())) return;
    Prepare();
    if (state.Current() || meter::Active()) meter::Prepare(*surface, abilityFont);
}
void BossImpactCreateMove(int active)
{
    if (!active || (impact[0] == 0 && impact[1] == 0) || !engine.GetViewAngles || !engine.SetViewAngles) return;
    float angles[3]{};
    engine.GetViewAngles(angles);
    const auto pending = impact;
    impact = {};
    if (!std::isfinite(angles[0]) || !std::isfinite(angles[1])) return;
    angles[0] += pending[0];
    angles[1] += pending[1];
    // The following stock CreateMove clamps pitch and normalizes angles in
    // its normal input stage. This is an aim change, not a one-frame overlay.
    engine.SetViewAngles(angles);
}
void BossHealthVideoInit() { meter::Reset(); Release(); }
void DrawBossHealth(int intermission)
{
    requested = !intermission && (state.Current() || siren.maximum || meter::Active());
    if (requested) ++drawRequests;
}
void ShutdownBossHealth()
{
    ResetBossHealth(); Release(); meter::Release(nullptr, true);
    if (extension && surface) extension->UnregisterBaseUICallbacks(&overlay);
    extension = nullptr; surface = nullptr; gameUI = console = false;
    abilityFont = {};
    if (abilityFontMemory) { RemoveFontMemResourceEx(abilityFontMemory); abilityFontMemory = nullptr; }
}
void BossHealthDiagnostics(std::ostream& out)
{
    meter::Diagnostics(out);
    const auto* current = state.Current();
    out << "sirenHealth current=" << siren.current << " maximum=" << siren.maximum << " draws=" << sirenDraws << '\n';
    out << "bossHealth appearance=" << state.Appearance() << " entity=" << (current ? current->entity : 0)
        << " ratio=" << (current ? current->ratio : 0) << " prepared=" << prepared
        << " accepted=" << accepted << " rejected=" << malformed << " impacts=" << impacts
        << " stuns=" << stuns << " surface=" << (surface != nullptr)
        << " extension=" << (extension != nullptr) << " gameUI=" << gameUI
        << " console=" << console << " hidden=" << hidden
        << " requests=" << drawRequests << " callbacks=" << paintCallbacks << " draws=" << draws
        << " textures=";
    for (const auto texture : textures) out << (texture != 0);
    out << " abilityTextures=";
    for (const auto texture : abilityTextures) out << (texture != 0);
    out << " abilityFont=" << (abilityFont != 0) << '\n';
}
}
