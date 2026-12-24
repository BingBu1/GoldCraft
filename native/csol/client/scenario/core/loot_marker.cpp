// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../runtime.hpp"
#include "../../user_message_chain.hpp"
#include "loot_marker.hpp"
#include "../../../scenario/custom/road_supply.hpp"
#include <charconv>
#include <cmath>
#include <entity_types.h>
#include <event_api.h>
#include <triangleapi.h>
#include <algorithm>
#include <cstring>
#include <utility>

namespace csol::client
{
namespace
{
scenario::supply::Snapshot supplies;
pfnUserMsgHook previousSupplySound{};
int ReceiveSupplySound(const char* name, int size, void* data)
{
    namespace road = scenario::supply;
    const auto* bytes = static_cast<const unsigned char*>(data);
    if (size == 2 && bytes && bytes[0] == road::SoundOpcode && bytes[1] == road::SpawnCue)
    {
        if (engine.pfnPlaySoundByNameAtPitch)
            engine.pfnPlaySoundByNameAtPitch(road::SpawnSound, 1.0f, 100);
        return 1;
    }
    return previousSupplySound ? previousSupplySound(name, size, data) : 1;
}

int ReceiveSupplies(const char*, int size, void* data)
{
    SynchronizeSession();
    return supplies.Read(data, size) ? 1 : 0;
}
}

void InitializeRoadSupplyMarkers()
{
    if (engine.pfnHookUserMsg)
    {
        engine.pfnHookUserMsg(scenario::supply::Message, ReceiveSupplies);
        if (api && api->HookUserMsg)
            InstallChainedUserMessage("MPToCL", ReceiveSupplySound, previousSupplySound);
    }
}

// The public snapshot stays visible across PVS changes.
void DrawRoadSupplyMarkers(int intermission)
{
    if (!supplies.count || intermission || view.spectator || view.health <= 0 ||
        !engine.pTriAPI || !engine.pTriAPI->WorldToScreen || !engine.pfnFillRGBA ||
        !engine.pfnGetScreenInfo || !engine.pfnDrawString ||
        (engine.pfnGetCvarFloat && engine.pfnGetCvarFloat("hud_draw") == 0)) return;
    SCREENINFO screen{};
    screen.iSize = sizeof(screen);
    if (!engine.pfnGetScreenInfo(&screen) || screen.iWidth < 160 || screen.iHeight < 120) return;
    const float w = screen.iWidth * .5f, h = screen.iHeight * .5f;
    const int scale = std::clamp(std::min(screen.iHeight / 540, screen.iWidth / 320), 1, 3);
    const int inset = 26 * scale + 14;
    const auto fill = engine.pfnFillRGBA;
    scenario::supply::MarkerLayout layout;
    for (std::size_t i = 0; i < supplies.count; ++i)
    {
        auto world = supplies.boxes[i];
        world[2] += 32;
        float ndc[3]{}, side{}, up{}, distance{};
        for (int axis = 0; axis < 3; ++axis)
        {
            const float delta = world[axis] - view.vieworg[axis];
            side += delta * view.right[axis];
            up += delta * view.up[axis];
            distance += delta * delta;
        }
        if (!std::isfinite(distance) || distance < 1) continue;
        const bool behind = engine.pTriAPI->WorldToScreen(world.data(), ndc) != 0;
        float dx = ndc[0] * w, dy = -ndc[1] * h;
        if (behind)
        {
            // Mirrored projections are ambiguous behind the eye. Keep the
            // arrow on the side the player should turn towards.
            dx = std::copysign(w, side);
            dy = std::clamp(-up, -h, h);
        }
        if (!std::isfinite(dx) || !std::isfinite(dy)) continue;
        const float ratio = std::max(std::abs(dx) / (w - inset), std::abs(dy) / (h - inset));
        if (ratio > 1) { dx /= ratio; dy /= ratio; }
        const auto [x,y] = layout.Place({static_cast<int>(w + dx),static_cast<int>(h + dy)},
            screen.iWidth,screen.iHeight,scale,inset);
        // A high-contrast crate and cross remain legible against both sky
        // and dark interiors. Drawing uses only the HUD's native primitives.
        const auto rect = [&](int a, int b, int width, int height, int r, int g, int blue, int alpha)
        {
            fill(x + a*scale, y + b*scale, width*scale, height*scale, r, g, blue, alpha);
        };
        rect(-11,-9,22,18,4,21,25,220);
        rect(-10,-8,20,3,73,245,206,255);
        rect(-9,-4,18,12,28,144,126,248);
        rect(-4,1,8,2,246,255,251,255);
        rect(-1,-2,2,8,246,255,251,255);
        const bool edge = ratio > 1;
        const bool horizontal = edge && std::abs(dx) * (h - inset) >= std::abs(dy) * (w - inset);
        for (int k = 0; k < 4; ++k)
        {
            if (horizontal) rect((dx < 0 ? -13-k : 12+k), k-3, 1, 7-2*k, 127,255,221,255);
            else rect(k-3, (edge && dy < 0 ? -11-k : 10+k), 7-2*k, 1, 127,255,221,255);
        }
        char label[16]{};
        const int meters = std::max(1, static_cast<int>(std::sqrt(distance) / 39.37f + .5f));
        const auto end = std::to_chars(label, label+12, meters).ptr;
        *end = 'm';
        const int tx = x - static_cast<int>(end - label + 1)*4, ty = y + 15*scale;
        engine.pfnDrawString(tx+1, ty+1, label, 1, 7, 9);
        engine.pfnDrawString(tx, ty, label, 176, 255, 229);
    }
}

void ResetScenarioLootMarkers()
{
    supplies = {};
}
}
