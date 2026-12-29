// SPDX-License-Identifier: GPL-3.0-or-later
// Link the complete client marker translation unit. The engine boundary
// records actual geometry, modulation and resource lookup calls.
#include "native/csol/client/runtime.hpp"
#include "native/csol/client/scenario/core/loot_marker.hpp"
#include "native/csol/scenario/core/loot_marker.hpp"
#include "native/csol/scenario/core/enchant_pickup.hpp"
#include <entity_types.h>
#include <event_api.h>
#include <triangleapi.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace csol::client
{
cl_enginefunc_t engine{};
ref_params_t view{};
metahook_api_t* api{};
void SynchronizeSession() {}
}

namespace
{
using namespace csol::client;
namespace marker = csol::scenario::loot_marker;
namespace pickup = csol::scenario::enchant::pickup;
unsigned checks{}, findCalls{};
bool textureReady{true};
void Check(bool ok, const char* description)
{
    ++checks;
    if (ok) return;
    std::fprintf(stderr, "FAIL %s\n", description);
    std::exit(1);
}

struct Trace
{
    int begins{}, ends{}, binds{}, vertices{}, triangles{}, quads{}, mode{}, primitive{};
    bool open{};
    float firstFacet{}, x{}, y{}, z{}, r{}, g{}, b{}, a{};
    TRICULLSTYLE cull{};
} trace;
cl_entity_t world{};
model_t halo{}, box{}, invalid{};
event_api_t event{};
triangleapi_t tri{};

void Setup()
{
    view.health = 100;
    world.model = &invalid;
    std::snprintf(halo.name, sizeof(halo.name), "%s", marker::Sprite);
    std::snprintf(box.name, sizeof(box.name), "%s", marker::BoxModel);
    halo.type = mod_sprite;
    halo.numframes = 1;
    engine.GetEntityByIndex = [](int id) -> cl_entity_t* { return id ? nullptr : &world; };
    engine.hudGetModelByIndex = [](int id) -> model_t* { return id == 7 ? &halo : nullptr; };
    event.EV_FindModelIndex = [](const char* name) {
        ++findCalls;
        return std::strcmp(name, marker::Sprite) == 0 ? 7 : 0;
    };
    engine.pEventAPI = &event;
    tri.SpriteTexture = [](model_t* model, int frame) {
        ++trace.binds;
        Check(model == &halo && frame == 0, "shared precached sprite bound once");
        return int(textureReady);
    };
    tri.Begin = [](int kind) {
        Check(!trace.open && (kind == TRI_QUADS || kind == TRI_TRIANGLES), "valid primitive");
        trace.open = true;
        trace.primitive = kind;
        ++trace.begins;
    };
    tri.End = [] {
        Check(trace.open, "End balances a Begin");
        trace.open = false;
        ++trace.ends;
    };
    tri.Color4f = [](float r, float g, float b, float a) {
        Check(r>=0 && r<=1 && g>=0 && g<=1 && b>=0 && b<=1 && a>=0 && a<=1, "bounded modulation");
        trace.r=r; trace.g=g; trace.b=b; trace.a=a;
    };
    tri.TexCoord2f = [](float u,float v) { Check(u>=0 && u<=1 && v>=0 && v<=1, "UV bounds"); };
    tri.Vertex3f = [](float x,float y,float z) {
        Check(trace.open && trace.cull==TRI_NONE && std::isfinite(x) && std::isfinite(y) && std::isfinite(z),
            "well-formed vertex");
        if (!trace.vertices) { trace.x=x; trace.y=y; trace.z=z; }
        ++trace.vertices;
        if (trace.primitive == TRI_TRIANGLES)
        {
            Check(trace.mode == kRenderTransAdd, "facet pass is additive");
            if (++trace.triangles == 2) trace.firstFacet = x;
        }
        else ++trace.quads;
    };
    tri.RenderMode = [](int mode) { trace.mode = mode; };
    tri.CullFace = [](TRICULLSTYLE cull) { trace.cull = cull; };
    engine.pTriAPI=&tri;
    PrepareScenarioLootMarker();
    PrepareScenarioLootMarker();
    Check(findCalls == 1, "one-time preparation");
    SetScenarioLootMarkerTime(1.f);
}

void Empty()
{
    trace={};
    DrawScenarioLootMarkers(true);
    Check(!trace.vertices && !trace.binds, "queue drained or rejected");
}

void Draw(int quads, int triangles, int passes)
{
    trace={};
    DrawScenarioLootMarkers(true);
    Check(trace.quads==quads && trace.triangles==triangles && trace.begins==passes &&
        trace.ends==passes && trace.binds==1, "batched geometry counts");
    Check(trace.cull == TRI_FRONT && trace.mode==kRenderNormal && !trace.open &&
        trace.r==1 && trace.g==1 && trace.b==1 && trace.a==1, "render state restored");
}

cl_entity_t Entity(bool core)
{
    cl_entity_t item{};
    item.model = core ? &halo : &box;
    auto& state = item.curstate;
    state.solid = SOLID_TRIGGER;
    state.movetype = MOVETYPE_NONE;
    state.rendermode = core ? kRenderTransAdd : kRenderNormal;
    state.renderfx = core ? kRenderFxNone : kRenderFxGlowShell;
    const auto color = core ? pickup::CoreColor : pickup::BountyColor;
    state.rendercolor.r = color.r;
    state.rendercolor.g = color.g;
    state.rendercolor.b = color.b;
    item.origin[2] = pickup::Height;
    return item;
}

void Render()
{
    const auto core = Entity(true), bag = Entity(false);
    auto personal = bag;
    personal.curstate.iuser4 = marker::OwnerBit;
    personal.curstate.renderfx = kRenderFxNone;
    personal.curstate.rendercolor = {};
    CollectScenarioLootMarker(ET_NORMAL, personal);
    Draw(4,0,1);
    Check(trace.x==16 && trace.y==16 && trace.z==pickup::Height+5, "unchanged original owner marker");
    Empty();
    CollectScenarioLootMarker(ET_NORMAL, core);
    Draw(12,24,2);
    Check(trace.x==20 && trace.y==20 && trace.z==1.5f, "crystal ground marker stays on floor");
    const auto facet = trace.firstFacet;
    SetScenarioLootMarkerTime(2.f);
    CollectScenarioLootMarker(ET_NORMAL, core);
    Draw(12,24,2);
    Check(facet != trace.firstFacet, "core rotates over time");
    CollectScenarioLootMarker(ET_NORMAL, bag);
    Draw(12,0,1);
    for (int i=0; i<80; ++i)
    {
        CollectScenarioLootMarker(ET_NORMAL, personal);
        CollectScenarioLootMarker(ET_NORMAL, i%2 ? bag : core);
    }
    Draw(50*4 + 12*12, 6*24, 3);
    Check(findCalls == 1, "no per-frame model lookup");
    Empty();
}

void Reject()
{
    auto core=Entity(true);
    CollectScenarioLootMarker(ET_PLAYER, core);
    core.curstate.effects = EF_NODRAW;
    CollectScenarioLootMarker(ET_NORMAL, core);
    core.curstate.effects = 0;
    ++core.curstate.rendercolor.r;
    CollectScenarioLootMarker(ET_NORMAL, core);
    core=Entity(true);
    core.curstate.renderfx = kRenderFxGlowShell;
    CollectScenarioLootMarker(ET_NORMAL, core);
    core=Entity(true);
    core.model=&invalid;
    CollectScenarioLootMarker(ET_NORMAL, core);
    core=Entity(true);
    core.origin[0]=std::numeric_limits<float>::quiet_NaN();
    CollectScenarioLootMarker(ET_NORMAL, core);
    core=Entity(true);
    view.health=0;
    CollectScenarioLootMarker(ET_NORMAL, core);
    view.health=100;
    view.spectator=1;
    CollectScenarioLootMarker(ET_NORMAL, core);
    view.spectator=0;
    Empty();
    CollectScenarioLootMarker(ET_NORMAL, core);
    DrawScenarioLootMarkers(false);
    Empty();
    CollectScenarioLootMarker(ET_NORMAL, core);
    textureReady=false;
    DrawScenarioLootMarkers(true);
    Check(!trace.open && !trace.vertices && trace.binds==1, "missing texture fails cleanly");
    textureReady=true;
    Empty();
    CollectScenarioLootMarker(ET_NORMAL, core);
    InvalidateScenarioLootMarkerResources();
    Empty();
    CollectScenarioLootMarker(ET_NORMAL, core);
    PrepareScenarioLootMarker();
    Empty();
    Check(findCalls == 2, "marker reacquired only after invalidation");
    CollectScenarioLootMarker(ET_NORMAL, core);
    ResetScenarioLootMarkers();
    Empty();
}
}
int main()
{
    Setup();
    Render();
    Reject();
    std::printf("PASS %u client marker checks with controlled TriAPI\n",checks);
}
