// SPDX-License-Identifier: GPL-3.0-or-later
#include "siren_wave.hpp"
#include "siren_shock.hpp"
#include "../../command_chain.hpp"
#include "../../runtime.hpp"
#include "../../user_message_chain.hpp"
#include "../../../scenario/custom/siren_wave.hpp"
#include <event_api.h>
#include <triangleapi.h>
#include <algorithm>
#include <cstring>
#include <ostream>

namespace csol::client
{
namespace
{
namespace wave = csol::siren_wave;
using wave::Point;
constexpr float TravelTime = .72f, EchoDelay = .16f;
struct Horn
{
    Point origin{};
    wave::Outline rays{};
    std::array<float, wave::Samples> reach{};
};
struct Wave
{
    std::array<Horn, wave::Horns> horns{};
    wave::Outline tangents{};
    double started{};
    bool active{};
} cast;
model_t* sprite{};
pfnUserMsgHook previous{}, previousInit{};
xcommand_t previousReconnect{};
unsigned casts{}, frames{}, segments{}, clipped{};

Point Difference(const Point& a, const Point& b)
{
    return {a[0]-b[0], a[1]-b[1], a[2]-b[2]};
}

void ResolveSprite()
{
    if (sprite || !engine.pEventAPI || !engine.pEventAPI->EV_FindModelIndex || !engine.hudGetModelByIndex) return;
    const int index = engine.pEventAPI->EV_FindModelIndex(wave::Sprite);
    auto* model = index > 0 ? engine.hudGetModelByIndex(index) : nullptr;
    if (model && model->type == mod_sprite && model->numframes > 0 && !std::strcmp(model->name,wave::Sprite))
        sprite = model;
}

int Receive(const char* name, int size, void* data)
{
    if (data && size == wave::MessageBytes)
    {
        std::array<float,10> coordinates;
        std::memcpy(coordinates.data(),data,sizeof coordinates);
        if (std::all_of(coordinates.begin(), coordinates.end(), [](float v)
            { return std::isfinite(v) && std::abs(v) <= 65536.f; }))
        {
            SynchronizeSession();
            ResolveSprite();
            const auto end = wave::WorldOutline({coordinates[0],coordinates[1],coordinates[2]},coordinates[9]);
            const auto* limits = static_cast<const unsigned char*>(data) + sizeof coordinates;
            clipped = frames = segments = 0;
            for (int i = 0; i < wave::Samples; ++i)
                cast.tangents[i] = Difference(end[(i+1)%wave::Samples],end[(i+wave::Samples-1)%wave::Samples]);
            for (int h = 0; h < wave::Horns; ++h)
            {
                auto& horn = cast.horns[h];
                std::copy_n(coordinates.begin()+3+3*h,3,horn.origin.begin());
                for (int i = 0; i < wave::Samples; ++i)
                {
                    horn.rays[i] = Difference(end[i],horn.origin);
                    const unsigned limit = *limits++;
                    horn.reach[i] = float(limit)/255.f;
                    if (limit < 255) ++clipped;
                }
            }
            ++casts;
            cast.started = engine.GetClientTime();
            cast.active = true;
        }
    }
    return previous ? previous(name,size,data) : 1;
}
int Init(const char* name, int size, void* data)
{
    ResetSirenWave();
    return previousInit ? previousInit(name,size,data) : 1;
}

void Reconnect()
{
    // The old map can still be visible and its item-channel sound can still play here.
    ResetSirenWave();
    if (previousReconnect) previousReconnect();
}

struct Edge { Point left, right; };
Edge Ribbon(const Horn& horn, int i, float progress, float width)
{
    const Point& direction = horn.rays[i];
    const Point& tangent = cast.tangents[i];
    Point p, eye;
    for (int axis = 0; axis < 3; ++axis)
    {
        p[axis] = horn.origin[axis] + direction[axis]*progress;
        eye[axis] = view.vieworg[axis]-p[axis];
    }
    const Point n{tangent[1]*eye[2]-tangent[2]*eye[1], tangent[2]*eye[0]-tangent[0]*eye[2],
                  tangent[0]*eye[1]-tangent[1]*eye[0]};
    const float scale = width / std::sqrt(std::max(1.f,n[0]*n[0]+n[1]*n[1]+n[2]*n[2]));
    Edge edge;
    for (int axis = 0; axis < 3; ++axis)
    {
        edge.left[axis] = p[axis] + n[axis]*scale;
        edge.right[axis] = p[axis] - n[axis]*scale;
    }
    return edge;
}

void PaintRing(triangleapi_t& tri, const Horn& horn, float progress, float opacity)
{
    if (progress <= 0 || progress >= 1) return;
    std::array<Edge,wave::Samples> edges;
    const float width = 1.6f + 2.4f*progress;
    for (int i = 0; i < wave::Samples; ++i) edges[i] = Ribbon(horn,i,progress,width);
    for (int i = 0; i < wave::Samples; ++i)
    {
        const int j = (i+1)%wave::Samples;
        const float remaining = std::min(horn.reach[i],horn.reach[j])-progress;
        if (remaining <= 0) continue;
        const float alpha = opacity * std::min(1.f,remaining*12.f) * (1.f-.30f*progress);
        // Additive world rendering uses ONE, ONE on some Renderer paths.
        // Modulate the emitted light itself so overlapping fronts stay translucent.
        tri.Color4f(.40f*alpha,.64f*alpha,.78f*alpha,alpha);
        tri.TexCoord2f(0,0); tri.Vertex3fv(edges[i].left.data());
        tri.TexCoord2f(1,0); tri.Vertex3fv(edges[i].right.data());
        tri.TexCoord2f(1,1); tri.Vertex3fv(edges[j].right.data());
        tri.TexCoord2f(0,1); tri.Vertex3fv(edges[j].left.data());
        ++segments;
    }
}
}

void InitializeSirenWave()
{
    InitializeSirenShock();
    wave::LocalOutline();
    InstallChainedUserMessage(wave::Message,Receive,previous);
    InstallChainedUserMessage("InitHUD",Init,previousInit);
    if (api->HookCmd) InstallChainedCommand("reconnect", Reconnect, previousReconnect);
}

void ResetSirenWave()
{
    ResetSirenShock();
    cast = {};
    sprite = nullptr;
    casts = frames = segments = clipped = 0;
}

void DrawSirenWave()
{
    if (!cast.active) return;
    const float age = float(engine.GetClientTime()-cast.started);
    if (!(age >= 0 && age < TravelTime+EchoDelay))
    {
        cast.active = false;
        return;
    }
    auto* tri = engine.pTriAPI;
    if (!sprite || !tri || !tri->SpriteTexture(sprite,0)) return;
    tri->RenderMode(kRenderTransAdd);
    tri->CullFace(TRI_NONE);
    tri->Begin(TRI_QUADS);
    for (const auto& horn : cast.horns)
    {
        PaintRing(*tri,horn,age/TravelTime,.86f);
        PaintRing(*tri,horn,(age-EchoDelay)/TravelTime,.48f);
    }
    tri->End();
    tri->Color4f(1,1,1,1);
    tri->CullFace(TRI_FRONT);
    tri->RenderMode(kRenderNormal);
    ++frames;
}

void SirenWaveDiagnostics(std::ostream& out)
{
    SirenShockDiagnostics(out);
    out << ",\"sirenWave\":{\"casts\":" << casts << ",\"frames\":" << frames << ",\"segments\":" << segments
        << ",\"blockedRays\":" << clipped << ",\"active\":" << cast.active << ",\"started\":" << cast.started
        << ",\"sprite\":" << (sprite != nullptr) << ",\"horns\":[";
    for (int h = 0; h < wave::Horns; ++h)
    {
        const auto& p = cast.horns[h].origin;
        if (h) out << ',';
        out << '[' << p[0] << ',' << p[1] << ',' << p[2] << ']';
    }
    out << "]}";
}
}
