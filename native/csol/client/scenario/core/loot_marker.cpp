// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../runtime.hpp"
#include "../../user_message_chain.hpp"
#include "loot_marker.hpp"
#include "../../../scenario/core/loot_marker.hpp"
#include "../../../scenario/core/enchant_pickup.hpp"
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
namespace marker = csol::scenario::loot_marker;
namespace pickup = csol::scenario::enchant::pickup;

struct EnchantMarker { float x, y, z; bool core; };
std::array<EnchantMarker, pickup::MaxCores + pickup::MaxBags> enchantMarkers;
std::size_t enchantCount{};

std::array<std::array<float, 3>, 50> positions;
std::size_t count{};
model_t* sprite{};
float hudTime{};
bool precacheChecked{};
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

// Host HUD extension. The public snapshot stays visible across PVS changes,
// while the personal zbsitem effect below remains strictly owner-only.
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

void PrepareScenarioLootMarker()
{
    if (precacheChecked || !engine.pEventAPI || !engine.pEventAPI->EV_FindModelIndex ||
        !engine.hudGetModelByIndex || !engine.GetEntityByIndex) return;
    const auto* world = engine.GetEntityByIndex(0);
    if (!world || !world->model) return;

    // The engine has already loaded the server's non-player model precache.
    // Resolve the sprite once per session or resource invalidation.
    precacheChecked = true;
    const int index = engine.pEventAPI->EV_FindModelIndex(marker::Sprite);
    auto* model = index > 0 ? engine.hudGetModelByIndex(index) : nullptr;
    if (model && model->type == mod_sprite && model->numframes > 0 &&
        std::strcmp(model->name, marker::Sprite) == 0)
        sprite = model;
}

void SetScenarioLootMarkerTime(float time)
{
    hudTime = time;
}

void CollectScenarioLootMarker(int type, const cl_entity_t& entity)
{
    const auto& state = entity.curstate;
    if (type != ET_NORMAL || !sprite || !entity.model || (state.effects & EF_NODRAW)) return;
    if (state.iuser4 & marker::OwnerBit)
    {
        if (count < positions.size() && std::strcmp(entity.model->name, marker::BoxModel) == 0)
            positions[count++] = {entity.origin[0], entity.origin[1], entity.origin[2] + 5.0f};
        return;
    }
    if (state.solid != SOLID_TRIGGER || state.movetype != MOVETYPE_NONE ||
        view.spectator || view.health <= 0 || enchantCount == enchantMarkers.size()) return;
    const auto color = state.rendercolor;
    const bool halo = entity.model == sprite && state.renderfx == kRenderFxNone && state.rendermode == kRenderTransAdd;
    const bool box = state.renderfx == kRenderFxGlowShell && state.rendermode == kRenderNormal &&
        std::strcmp(entity.model->name, marker::BoxModel) == 0;
    const auto kind = pickup::Visual(halo, box, color.r, color.g, color.b);
    if (kind == pickup::Kind::None || !std::isfinite(entity.origin[0]) ||
        !std::isfinite(entity.origin[1]) || !std::isfinite(entity.origin[2])) return;
    enchantMarkers[enchantCount++] = {entity.origin[0], entity.origin[1], entity.origin[2], kind == pickup::Kind::Core};
}

namespace
{
void DrawPersonalMarkers(triangleapi_t& tri, std::size_t size, float ticks)
{
    // CSOL client 02A56910: a 310-tick, folded alpha using HUD time.
    const int phase = static_cast<int>(ticks) % 310;
    const float alpha = (100 + std::min(phase, 310 - phase)) / 255.0f;
    tri.RenderMode(kRenderTransTexture);
    tri.CullFace(TRI_NONE);
    tri.Begin(TRI_QUADS);
    tri.Color4f(0.5f, 0.5f, 1.0f, alpha);
    for (std::size_t i = 0; i < size; ++i)
    {
        const auto [x, y, z] = positions[i];
        tri.TexCoord2f(1.0f, 1.0f);
        tri.Vertex3f(x + 16.0f, y + 16.0f, z);
        tri.TexCoord2f(0.0f, 1.0f);
        tri.Vertex3f(x + 16.0f, y - 16.0f, z);
        tri.TexCoord2f(0.0f, 0.0f);
        tri.Vertex3f(x - 16.0f, y - 16.0f, z);
        tri.TexCoord2f(1.0f, 0.0f);
        tri.Vertex3f(x - 16.0f, y + 16.0f, z);
    }
    tri.End();
}

void DrawEnchantMarkers(triangleapi_t& tri, std::size_t size)
{
    // World-space geometry only. No per-player particles, client traces,
    // extra precache slots or dynamic lights are needed for the marker.
    const float phase = hudTime * 2.3f;
    const float pulse = std::sin(phase);
    const float u = std::cos(phase) * 5.5f;
    const float v = pulse * 5.5f;
    bool crystals{};
    tri.RenderMode(kRenderTransAdd);
    tri.CullFace(TRI_NONE);
    tri.Begin(TRI_QUADS);
    for (std::size_t i = 0; i < size; ++i)
    {
        const auto [x, y, z, core] = enchantMarkers[i];
        crystals |= core;
        const float floor = z - pickup::Height + 1.5f;
        const auto color = core ? pickup::CoreColor : pickup::BountyColor;
        const auto glow = [&](float alpha) {
            tri.Color4f(color.r / 255.f, color.g / 255.f, color.b / 255.f, alpha);
        };
        glow(.69f + .16f * pulse);
        tri.TexCoord2f(1, 1); tri.Vertex3f(x+20, y+20, floor);
        tri.TexCoord2f(0, 1); tri.Vertex3f(x+20, y-20, floor);
        tri.TexCoord2f(0, 0); tri.Vertex3f(x-20, y-20, floor);
        tri.TexCoord2f(1, 0); tri.Vertex3f(x-20, y+20, floor);

        // The white top arc of zbt_supplybox.spr supplies a solid texel
        // for the beam and facets without changing the bound texture.
        tri.TexCoord2f(.5f, 15.5f / 128.f);
        for (int axis = 0; axis < 2; ++axis)
        {
            const float dx = axis ? 0.f : 4.f, dy = axis ? 4.f : 0.f;
            const float top = z + (core ? 36.f : 25.f);
            glow(.23f + .04f * pulse);
            tri.Vertex3f(x-dx, y-dy, floor);
            tri.Vertex3f(x+dx, y+dy, floor);
            glow(0.f);
            tri.Vertex3f(x+.5f*dx, y+.5f*dy, top);
            tri.Vertex3f(x-.5f*dx, y-.5f*dy, top);
        }
    }
    tri.End();
    if (!crystals) return;
    const float dx[]{u,-v,-u,v,u}, dy[]{v,u,-v,-u,v};
    tri.Begin(TRI_TRIANGLES);
    tri.TexCoord2f(.5f, 15.5f / 128.f);
    for (std::size_t i = 0; i < size; ++i)
    {
        const auto [x, y, z, core] = enchantMarkers[i];
        if (!core) continue;
        const float middle = z + pulse * 2;
        for (int side = 0; side < 4; ++side)
        {
            const float brightness = (side & 1) ? .52f : .29f;
            tri.Color4f(.72f, .98f, 1, .88f);
            tri.Vertex3f(x, y, middle+9);
            tri.Color4f(.06f, .83f, 1, brightness);
            tri.Vertex3f(x+dx[side], y+dy[side], middle);
            tri.Vertex3f(x+dx[side+1], y+dy[side+1], middle);
            tri.Color4f(.03f, .52f, 1, brightness);
            tri.Vertex3f(x+dx[side+1], y+dy[side+1], middle);
            tri.Vertex3f(x+dx[side], y+dy[side], middle);
            tri.Color4f(.43f, .92f, 1, .71f);
            tri.Vertex3f(x, y, middle-8);
        }
    }
    tri.End();
}
}

void DrawScenarioLootMarkers(bool resourcesAllowed)
{
    const auto size = std::exchange(count, 0u);
    const auto pickups = std::exchange(enchantCount, 0u);
    if ((!size && !pickups) || !resourcesAllowed || !sprite || !engine.pTriAPI) return;
    const float ticks = hudTime * 400.0f;
    if (!(ticks >= 0.0f && ticks < 0x1p31f)) return;
    auto& tri = *engine.pTriAPI;
    if (!tri.SpriteTexture || !tri.RenderMode || !tri.CullFace || !tri.Begin || !tri.End ||
        !tri.Color4f || !tri.TexCoord2f || !tri.Vertex3f || !tri.SpriteTexture(sprite, 0)) return;
    if (size) DrawPersonalMarkers(tri, size, ticks);
    if (pickups && !view.spectator && view.health > 0) DrawEnchantMarkers(tri, pickups);
    tri.CullFace(TRI_FRONT);
    tri.RenderMode(kRenderNormal);
    tri.Color4f(1.0f, 1.0f, 1.0f, 1.0f);
}

void ResetScenarioLootMarkers()
{
    supplies = {};
    InvalidateScenarioLootMarkerResources();
}

void InvalidateScenarioLootMarkerResources()
{
    count = enchantCount = 0;
    sprite = nullptr;
    hudTime = 0.0f;
    precacheChecked = false;
}
}
