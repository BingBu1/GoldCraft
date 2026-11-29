// SPDX-License-Identifier: GPL-3.0-or-later
#include "runtime.hpp"
#include "overlay_layers.hpp"
#include "scenario/core/siren_shock.hpp"
#include "scenario/core/scenario_upgrades.hpp"
#include "weapons/weapon_inventory.hpp"
#include <IVGUI2Extension.h>
#include <VGUI/ISurface.h>
#include <algorithm>
#include <cstdint>
#include <utility>

namespace csol::client
{
namespace
{
IVGUI2Extension* extension{};
bool gameUiVisible{};

using NativeMenuDraw = int (__thiscall *)(void*, float);
NativeMenuDraw originalMenuDraw{};
hook_t* menuDrawHook{};
struct MenuPaint
{
    void* menu{};
    float time{};
} pendingMenuPaint;

using NativeRadarDraw = void (__thiscall *)(void*, float);
NativeRadarDraw originalRadarDraw{};
hook_t* radarDrawHook{};
const unsigned char* radarPlayerDead{};
vgui::ISurface* radarSurface{};
constexpr int SnowSize = 128;
constexpr unsigned SnowFrames = 16;
std::array<int, SnowFrames> snowTextures{};
int radarSize{};
bool snowUploadAttempted{}, paintRadarSnow{};

void MakeSnowFrame(std::array<unsigned char, SnowSize * SnowSize * 4>& pixels, unsigned frame)
{
    std::uint32_t noise = 0x9e3779b9u * (frame + 1);
    for (int y = 0; y < SnowSize; ++y)
    {
        const int dy = 2 * y + 1 - SnowSize;
        const int band = (y + int(frame) * 13) % SnowSize;
        const int rowBias = (band < 2 ? 24 : band < 7 ? -18 : 0) - (y % 2) * 14;
        for (int x = 0; x < SnowSize; ++x)
        {
            const int dx = 2 * x + 1 - SnowSize;
            const int radiusSquared = dx * dx + dy * dy;
            const int coverage = std::clamp((128 * 128 - radiusSquared) / 2, 0, 255);
            noise ^= noise << 13;
            noise ^= noise >> 17;
            noise ^= noise << 5;
            const int grain = int(noise & 255);
            const int snow = std::clamp(16 + grain * 2 / 3 + rowBias, 12, 210);
            const auto gray = static_cast<unsigned char>(radiusSquared < 121 * 121 ? snow : 25);
            const auto offset = (y * SnowSize + x) * 4;
            pixels[offset] = pixels[offset + 1] = pixels[offset + 2] = gray;
            pixels[offset + 3] = static_cast<unsigned char>(coverage);
        }
    }
}

bool MenuPaintAllowed()
{
    return !gameUiVisible && !(engine.Con_IsVisible && engine.Con_IsVisible());
}

void PaintTextMenu()
{
    const auto paint = std::exchange(pendingMenuPaint, {});
    if (paint.menu && WeaponTextMenuVisible() && MenuPaintAllowed())
        originalMenuDraw(paint.menu, paint.time);
}

int __fastcall QueueTextMenu(void* menu, void*, float time)
{
    if (!overlay_detail::active || !ResourceReadsAllowed() || !WeaponTextMenuVisible() ||
        ScenarioHudLevel() < 0 || !MenuPaintAllowed())
        return originalMenuDraw(menu, time);

    // Host CHudMenu::Draw returns 1. Preserve its layout, lifetime and text
    // renderer by calling it once after the gameplay HUD paints.
    pendingMenuPaint = {menu, time};
    QueueOverlayPaint(OverlayLayer::TextMenu, PaintTextMenu);
    return 1;
}

void PaintRadarSnow()
{
    if (!std::exchange(paintRadarSnow, false) || !radarSize ||
        !ResourceReadsAllowed() || ScenarioHudLevel() < 0 || !MenuPaintAllowed()) return;

    const auto root = radarSurface->GetEmbeddedPanel();
    if (!root) return;
    const auto frame = (GetTickCount64() / 42) % SnowFrames;
    radarSurface->PushMakeCurrent(root, false);
    radarSurface->DrawSetColor(255, 255, 255, 255);
    radarSurface->DrawSetTexture(snowTextures[frame]);
    radarSurface->DrawTexturedRect(0, 0, radarSize, radarSize);
    radarSurface->PopMakeCurrent(root);
}

void __fastcall QueueRadarSnow(void* hud, void*, float time)
{
    if (!overlay_detail::active || !radarSize || ScenarioHudLevel() < 0)
    {
        originalRadarDraw(hud, time);
        return;
    }

    // The caller at 1004DA50 already checked the native radar and observer
    // gates. Keep the local-player branch at 1004E711 inside the painter.
    constexpr std::size_t LocalPlayerSlotOffset = 0x7c;
    constexpr unsigned PlayerInfoStride = 0x74;
    const auto slot = *reinterpret_cast<const unsigned*>(
        static_cast<const std::byte*>(hud) + LocalPlayerSlotOffset);
    if (slot > 63)
    {
        originalRadarDraw(hud, time);
        return;
    }
    paintRadarSnow = radarPlayerDead[slot * PlayerInfoStride] != 1;
}

class Compositor final : public IVGUI2Extension_BaseUICallbacks
{
public:
    // Below every CSOL overlay (20..35) so it runs after their post-paints,
    // above VGUI2Extension's own altitude 0 callbacks.
    int GetAltitude() const override { return 1; }
    void Initialize(CreateInterfaceFn*, int) override {}
    void Start(cl_enginefuncs_s*, int) override {}
    void Shutdown() override
    {
        ResetNativeOverlayPaint();
        ResetScenarioRadarVideo();
        overlay_detail::queued = {};
        overlay_detail::active = false;
    }
    void Key_Event(int&, int&, const char*&, VGUI2Extension_CallbackContext*) override {}
    void CallEngineSurfaceAppProc(void*&, void*&, VGUI2Extension_CallbackContext*) override {}
    void CallEngineSurfaceWndProc(void*&, unsigned int&, unsigned int&, long&, VGUI2Extension_CallbackContext*) override {}
    void Paint(int&, int&, int&, int&, VGUI2Extension_CallbackContext* context) override
    {
        if (!context->IsPost) return;
        PaintRadarSnow();
        PaintQueuedOverlays(MenuPaintAllowed() ? PaintSirenShock : nullptr);
    }
    void HideGameUI(VGUI2Extension_CallbackContext* context) override
    { if (context->IsPost) gameUiVisible = false; }
    void ActivateGameUI(VGUI2Extension_CallbackContext* context) override
    { if (!context->IsPost) gameUiVisible = true; }
    void HideConsole(VGUI2Extension_CallbackContext*) override {}
    void ShowConsole(VGUI2Extension_CallbackContext*) override {}
} compositor;
}

void ResetNativeOverlayPaint()
{
    pendingMenuPaint = {};
    paintRadarSnow = false;
}

void ResetScenarioRadarVideo()
{
    ReleaseSirenShockVideo();
    radarSize = 0;
    paintRadarSnow = false;
    snowUploadAttempted = false;
    for (auto& texture : snowTextures)
        if (texture) radarSurface->DeleteTextureByID(std::exchange(texture, 0));
}

void PrepareScenarioRadar()
{
    PrepareSirenShockVideo();
    if (!radarDrawHook || snowUploadAttempted || ScenarioHudLevel() < 0) return;
    SCREENINFO screen{};
    screen.iSize = sizeof(screen);
    if (!engine.pfnGetScreenInfo(&screen) || screen.iWidth <= 0) return;

    std::array<unsigned char, SnowSize * SnowSize * 4> pixels;
    for (unsigned frame = 0; frame < SnowFrames; ++frame)
    {
        const int texture = radarSurface->CreateNewTextureID(true);
        if (!texture) break;
        snowTextures[frame] = texture;
        MakeSnowFrame(pixels, frame);
        radarSurface->DrawSetTextureRGBA(texture, pixels.data(), SnowSize, SnowSize, 0, true);
        if (!radarSurface->IsTextureIDValid(texture)) break;
        if (frame + 1 == SnowFrames) radarSize = screen.iWidth < 640 ? 64 : 128;
    }
    if (!radarSize) ResetScenarioRadarVideo();
    snowUploadAttempted = true;
}

void InitializeOverlayCompositor()
{
    if (overlay_detail::active) return;
    overlay_detail::queued = {};
    if (!extension)
    {
        const auto module = api->GetPluginModuleHandleByBaseFileName("VGUI2Extension");
        const auto factory = module ? Sys_GetFactory(module) : nullptr;
        extension = factory ? static_cast<IVGUI2Extension*>(factory(VGUI2_EXTENSION_INTERFACE_VERSION, nullptr)) : nullptr;
        if (!extension) return;
        extension->RegisterBaseUICallbacks(&compositor);
    }
    gameUiVisible = false;
    if (!menuDrawHook)
    {
        void* address{};
        if (api->ResolveGameSymbol(api->GetClientBase(), "GoldCraftTextMenu_Draw",
                MH_GAMESYMBOL_KIND_FUNCTION, &address) == MH_GAMESYMBOL_OK && address)
            menuDrawHook = api->InlineHook(address, reinterpret_cast<void*>(QueueTextMenu),
                reinterpret_cast<void**>(&originalMenuDraw));
    }
    if (!radarDrawHook)
    {
        void* draw{};
        void* playerDead{};
        const auto base = api->GetClientBase();
        const auto factory = api->GetEngineFactory();
        if (factory && api->ResolveGameSymbol(base, "GoldCraftRadar_Draw",
                MH_GAMESYMBOL_KIND_FUNCTION, &draw) == MH_GAMESYMBOL_OK && draw &&
            api->ResolveGameSymbol(base, "GoldCraftRadar_PlayerDead",
                MH_GAMESYMBOL_KIND_GLOBAL, &playerDead) == MH_GAMESYMBOL_OK && playerDead)
        {
            radarSurface = static_cast<vgui::ISurface*>(factory(VGUI_SURFACE_INTERFACE_VERSION, nullptr));
            radarPlayerDead = static_cast<const unsigned char*>(playerDead);
            if (radarSurface)
                radarDrawHook = api->InlineHook(draw, reinterpret_cast<void*>(QueueRadarSnow),
                    reinterpret_cast<void**>(&originalRadarDraw));
        }
    }
    overlay_detail::active = true;
}

void ShutdownOverlayCompositor()
{
    // BaseUI::Shutdown disables painting while its callback is still registered.
    // Retire that registration even when painting has already been disabled.
    if (extension) extension->UnregisterBaseUICallbacks(&compositor);
    overlay_detail::queued = {};
    overlay_detail::active = false;
    extension = nullptr;
    ResetNativeOverlayPaint();
    ResetScenarioRadarVideo();
    if (radarDrawHook)
    {
        api->UnHook(radarDrawHook);
        radarDrawHook = nullptr;
        originalRadarDraw = nullptr;
    }
    radarSurface = nullptr;
    radarPlayerDead = nullptr;
    if (menuDrawHook)
    {
        api->UnHook(menuDrawHook);
        menuDrawHook = nullptr;
        originalMenuDraw = nullptr;
    }
}
}
