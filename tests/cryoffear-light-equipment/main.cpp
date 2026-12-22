// SPDX-License-Identifier: GPL-3.0-or-later
// Compile this harness and the real client equipment source as separate units.
// The SDK callbacks record submissions. No Renderer or game assets are needed.
#include "../../native/csol/client/runtime.hpp"
#include "../../native/csol/client/weapons/guest_cof_light_equipment.hpp"
#include "../../native/csol/client/weapons/guest_cof_scene.hpp"
#include "../../native/csol/client/weapons/weapon_inventory.hpp"
#include "../../native/guest/cof/client/muzzle_flash.hpp"
#include "../../native/guest/cof/light_equipment.hpp"
#include <event_api.h>
#include <r_efx.h>
#include <dlight.h>
#include <pmtrace.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <string_view>

namespace fixture
{
using namespace csol::client;
namespace gear = guest::cof::light;
unsigned checks{}, failures{};
void Check(bool ok, const char* label)
{
    ++checks;
    if (!ok) { ++failures; std::cerr << "FAIL " << label << '\n'; }
}

enum Slot { LanternView, LanternPlayer, LanternWorld, FlareView, FlarePlayer, FlareWorld, Count };
constexpr const char* names[Count] = { gear::Lantern.view, gear::Lantern.player, gear::Lantern.world,
    gear::Flare.view, gear::FlareLitPlayer, gear::Flare.world };
struct Geometry
{
    studiohdr_t header;
    mstudioattachment_t points[2];
};
struct Model
{
    model_t model{};
    Geometry geometry{};
    int index{}, searches{};
};
Model slots[Count];
float bones[2][3][4];
cl_entity_t local{}, item{};
clientdata_t owner{};
ref_params_t ref{};
event_api_t events{};
efx_api_t effects{};
pmtrace_t hit{};
dlight_t lights[64];
guest::cof::client::PointLight brush{};
unsigned allocations{}, fallbacks{}, traces{}, matrices{}, throws{}, strikes{}, lookups{};
float now{};
bool lantern{}, flare{}, traceAvailable{}, nativeAvailable{};
constexpr int Key(int entity) { return -0x4c00 - entity; }

dlight_t* Light(int entity)
{
    for (auto& light : lights) if (light.key == Key(entity)) return &light;
    return nullptr;
}
bool At(int entity, float x, float y, float z, float radius)
{
    const auto* light = Light(entity);
    return light && light->origin[0] == x && light->origin[1] == y &&
        light->origin[2] == z && light->radius == radius && light->die > now;
}
bool Off(int entity)
{
    return !Light(entity) || Light(entity)->radius == 0;
}
void Setup(bool hasLantern, bool hasFlare)
{
    ResetCofLightEquipment();
    engine = {}; studio = {}; events = {}; effects = {}; ref = {};
    owner = {}; local = {}; item = {}; hit = {}; brush = {};
    for (auto& light : lights) light = {};
    lantern = hasLantern; flare = hasFlare;
    traceAvailable = nativeAvailable = true;
    now = 8;
    allocations = fallbacks = traces = matrices = throws = strikes = lookups = 0;
    for (int i = 0; i < Count; ++i) {
        auto& slot = slots[i]; slot = {};
        slot.index = i + 10;
        slot.model.type = mod_studio;
        std::strcpy(slot.model.name, names[i]);
        auto& h = slot.geometry.header;
        h.length = sizeof(Geometry); h.numattachments = 2; h.numbones = 2;
        h.attachmentindex = offsetof(Geometry, points);
        for (int j = 0; j < 2; ++j) {
            auto& point = slot.geometry.points[j];
            point.bone = j;
            for (int k = 0; k < 3; ++k) {
                point.org[k] = float(k + 1);
                bones[j][k][k] = 1;
                bones[j][k][3] = float(j * 10);
            }
        }
    }
    local.index = 1; local.player = 1;
    item.model = &slots[LanternView].model;
    ref.health = owner.health = 100;
    ref.viewentity = local.index;
    ref.simorg[0] = 7; ref.simorg[1] = 11; ref.simorg[2] = 20; ref.viewheight[2] = 16;
    owner.viewmodel = slots[LanternView].index;
    engine.GetClientTime = [] { return now; };
    engine.GetLocalPlayer = [] { return &local; };
    engine.GetViewModel = [] { return &item; };
    engine.pfnRandomLong = [](int32 lo, int32 hi) -> int32 { return (lo + hi) / 2; };
    engine.pfnRandomFloat = [](float lo, float hi) { return (lo + hi) * .5f; };
    engine.pfnServerCmd = [](const char* name) {
        Check(std::string_view(name) == gear::ThrowCommand, "throw event uses its own command");
        ++throws; return 1;
    };
    engine.PM_TraceLine = [](float* start, float* end, int flags, int hull, int skip) -> pmtrace_s* {
        ++traces;
        Check(start[0] == 1 && start[1] == 2 && start[2] == 3 &&
            end[0] == 11 && end[1] == 12 && end[2] == 13, "two transformed attachment positions");
        Check(flags == 0 && hull == 1 && skip == -1, "lamp traces with the expected hull");
        hit.endpos[0] = 21; hit.endpos[1] = 22; hit.endpos[2] = 23;
        return traceAvailable ? &hit : nullptr;
    };
    events.EV_FindModelIndex = [](const char* name) {
        for (int i = 0; i < Count; ++i)
            if (std::strcmp(name, names[i]) == 0) { ++slots[i].searches; return slots[i].index; }
        Check(false, "unexpected resource lookup"); return 0;
    };
    events.EV_PlaySound = [](int entity, float*, int channel, const char* name, float, float, int, int) {
        Check(entity == 1 && channel == CHAN_WEAPON &&
            std::string_view(name) == "guest/cof/flare/flare_strike2.wav", "one strike on the local owner");
        ++strikes;
    };
    engine.pEventAPI = &events;
    studio.GetModelByIndex = [](int index) -> model_t* {
        for (auto& slot : slots) if (slot.index == index) return &slot.model;
        return nullptr;
    };
    studio.Mod_Extradata = [](model_t* model) -> void* {
        for (auto& slot : slots) if (&slot.model == model) return &slot.geometry.header;
        return nullptr;
    };
    studio.StudioGetLightTransform = [] { ++matrices; return reinterpret_cast<float****>(bones); };
    effects.CL_AllocDlight = [](int key) -> dlight_t* {
        if (!nativeAvailable) return nullptr;
        ++allocations;
        for (auto& light : lights) if (light.key == key) return &light;
        for (auto& light : lights) if (!light.key || light.radius == 0) {
            light = {}; light.key = key; return &light;
        }
        Check(false, "native fixture exhausted"); return nullptr;
    };
    engine.pEfxAPI = &effects;
    ReadLocalCofLightEquipment(&owner);
}

void Pose(Slot id, cl_entity_t& who = item)
{
    CofLightEquipmentPose(&who, &slots[id].model, &slots[id].geometry.header);
}
void View() { CofLightEquipmentView(ref); }
void Retire() { View(); View(); }
int Searches()
{
    int n{};
    for (const auto& slot : slots) n += slot.searches;
    return n;
}
}
namespace csol::client
{
metahook_api_t* api{};
cl_enginefunc_t engine{};
engine_studio_api_t studio{};
const WeaponDefinition* FindWeaponDefinition(int id)
{
    ++fixture::lookups;
    static const WeaponDefinition lamp{guest::cof::light::Lantern.id};
    static const WeaponDefinition signal{guest::cof::light::Flare.id};
    if (fixture::lantern && id == lamp.id) return &lamp;
    if (fixture::flare && id == signal.id) return &signal;
    return nullptr;
}
guest::cof::client::PointLight* AllocateGuestCofPointLight(int key) noexcept
{
    ++fixture::fallbacks; fixture::brush.key = key; return &fixture::brush;
}
}

namespace fixture
{
void LateModels()
{
    Setup(false, false);
    PrepareCofLightEquipment(); View();
    Check(!Searches() && !allocations, "no advertised equipment");
    lantern = flare = true;
    slots[LanternView].index = 0;
    slots[LanternPlayer].geometry.points[1].bone = 2;
    slots[FlareView].geometry.header.attachmentindex = sizeof(Geometry);
    slots[FlareWorld].index = -1;
    PrepareCofLightEquipment(); View();
    Check(Searches() == 6 && !allocations, "pending lamp is not model zero");
    cl_entity_t prop{};
    prop.index = 44;
    prop.curstate.modelindex = slots[LanternWorld].index;
    CofLightEquipmentEntity(prop);
    Check(At(44, 0, 0, 6, 440), "loaded world lamp works while view model is absent");
    slots[LanternView].index = 10;
    slots[LanternPlayer].geometry.points[1].bone = 1;
    slots[FlareView].geometry.header.attachmentindex = offsetof(Geometry, points);
    slots[FlareWorld].index = 15;
    now = 8.249f;
    for (int i = 0; i < 50; ++i) PrepareCofLightEquipment();
    Check(Searches() == 6, "no model scans in the retry window");
    now = 8.25f;
    PrepareCofLightEquipment();
    Check(Searches() == 10, "four missing or malformed slots retry exactly at the deadline");
    Check(slots[LanternWorld].searches == 1 && slots[FlarePlayer].searches == 1,
        "retained both valid indices");
    Pose(LanternView); Pose(LanternView); View();
    Check(matrices == 1 && traces == 1 && At(1, 21, 22, 23, 440),
        "view lamp recovers at the traced position without duplicate pose work");
    const auto before = lookups;
    for (int i = 0; i < 1000; ++i) { now += .1f; PrepareCofLightEquipment(); }
    Check(Searches() == 10 && lookups == before, "complete models and definitions stay cached");
    ResetCofLightEquipment();
    Check(Off(1) && Off(44), "reset revokes existing lights");
    now = 0;
    PrepareCofLightEquipment(); View();
    Check(Searches() == 16 && Off(1), "new map reacquires indices and clears the saved owner");
    ReadLocalCofLightEquipment(&owner); View();
    Check(At(1, 7, 11, 28, 440), "new owner snapshot relights without a stale pose");
}
void ClockAndCatalog()
{
    Setup(true, false);
    now = std::numeric_limits<float>::quiet_NaN();
    PrepareCofLightEquipment();
    Check(!Searches(), "invalid engine time cannot poison the retry deadline");
    now = 30; slots[LanternView].model.type = mod_brush;
    PrepareCofLightEquipment();
    Check(Searches() == 3, "only lantern advertised");
    slots[LanternView].model.type = mod_studio;
    slots[LanternView].model.name[0] = 'x';
    now = 2; PrepareCofLightEquipment(); View();
    Check(Searches() == 4 && Off(1), "clock rewind retries but refuses a different model");
    slots[LanternView].model.name[0] = names[LanternView][0];
    now = 2.25f; PrepareCofLightEquipment(); View();
    Check(Searches() == 5 && At(1, 7, 11, 28, 440), "lamp works without a flare definition");
    flare = true; now = 3; PrepareCofLightEquipment();
    Check(Searches() == 8 && slots[LanternPlayer].searches == 1,
        "late second definition does not replace the working first set");
    Setup(true, true);
    engine.pEventAPI = nullptr;
    PrepareCofLightEquipment();
    Check(!Searches(), "partial engine table never dereferenced");
    engine.pEventAPI = &events; PrepareCofLightEquipment();
    Check(Searches() == 6, "engine services can arrive later");
}
void OwnerStates()
{
    Setup(true, false);
    PrepareCofLightEquipment(); View();
    Check(At(1, 7, 11, 28, 440) && !fallbacks, "first frame lamp uses native light");
    const auto count = allocations;
    ref.nextView = 1; View(); View();
    Check(allocations == count && !Off(1), "auxiliary view does not age or duplicate lights");
    ref.nextView = 0;
    Pose(LanternView); traceAvailable = false; View();
    Check(traces == 1 && At(1, 7, 11, 28, 440), "missing trace falls back to eye position");
    traceAvailable = true; View();
    Check(traces == 1, "no replay of stale Studio pose");
    for (bool held : {true, false}) for (int bits : {0, 1, 2, 3}) {
        owner.viewmodel = held ? slots[LanternView].index : 99;
        item.model = held ? &slots[LanternView].model : &slots[FlareView].model;
        owner.iuser4 = bits;
        ReadLocalCofLightEquipment(&owner);
        Retire();
        const bool on = held ? bits < 2 : bits >= 2;
        Check(Off(1) != on, "held/carried inversion ignores vehicle bit");
    }
    for (int reason = 0; reason < 8; ++reason) {
        clientdata_t state = owner;
        auto visible = ref;
        ReadLocalCofLightEquipment(&state); View();
        Check(!Off(1), "lamp reacquired on active owner");
        if (reason == 0) state.deadflag = 1;
        if (reason == 1) state.health = 0;
        if (reason == 2) state.iuser1 = 1;
        if (reason == 3) ref.spectator = 1;
        if (reason == 4) ref.intermission = 1;
        if (reason == 5) ref.viewentity = 2;
        if (reason == 6) ref.health = 0;
        ReadLocalCofLightEquipment(reason == 7 ? nullptr : &state);
        Retire();
        Check(Off(1), "invalid spectator, view or life stops submissions");
        ref = visible;
    }
    nativeAvailable = false;
    ReadLocalCofLightEquipment(&owner); View();
    Check(fallbacks == 1 && brush.key == Key(1) && brush.radius == 440 &&
        brush.origin[2] == 28 && brush.die > now, "brush fallback when native allocation fails");
}
void Flares()
{
    Setup(false, true);
    owner.viewmodel = slots[FlareView].index;
    item.model = &slots[FlareView].model;
    local.curstate.weaponmodel = slots[FlarePlayer].index;
    ReadLocalCofLightEquipment(&owner);
    PrepareCofLightEquipment();
    Pose(FlareView); View();
    Check(Searches() == 3 && At(2049, 1, 2, 3, 220) && Off(1), "independent lit flare");
    mstudioevent_t evt{};
    evt.event = 5050;
    Check(!CofLightEquipmentEvent(&evt, &local) && !strikes, "foreign strike is ignored");
    Check(CofLightEquipmentEvent(&evt, &item) && strikes == 1, "local strike");
    evt.event = 5051;
    Check(CofLightEquipmentEvent(&evt, &item) && throws == 1, "local throw");
    evt.event = 5049;
    Check(!CofLightEquipmentEvent(&evt, &item) && throws == 1 && strikes == 1, "unrelated event");
    local.curstate.weaponmodel = 0;
    Retire();
    Check(Off(2049), "unlit model does not refresh hand flare");
    cl_entity_t prop{}; prop.index = 50;
    prop.curstate.modelindex = slots[FlareWorld].index;
    prop.origin[0] = 4; prop.origin[1] = 5; prop.origin[2] = 6;
    CofLightEquipmentEntity(prop);
    Check(Off(50), "unlit airborne flare");
    prop.curstate.body = 1; CofLightEquipmentEntity(prop);
    Check(At(50, 4, 5, 11, 220), "burning airborne flare");
    prop.curstate.solid = SOLID_TRIGGER;
    prop.origin[2] = 2; CofLightEquipmentEntity(prop);
    Check(At(50, 4, 5, 7, 220), "landed flare updates its existing light");
    const auto* light = Light(50);
    Check(light && light->color.r == 255 && light->color.g == 51 && light->color.b == 26,
        "native flare color clipped to one byte per channel");
    prop.curstate.body = 0; CofLightEquipmentEntity(prop);
    Check(Off(50), "burned-out ground flare releases immediately");
    prop.curstate.body = 1; prop.curstate.effects = EF_NODRAW;
    CofLightEquipmentEntity(prop);
    Check(Off(50), "hidden flare remains unlit");
}
void RemoteAndExpiry()
{
    Setup(true, true);
    PrepareCofLightEquipment();
    ReadLocalCofLightEquipment(nullptr);
    cl_entity_t other{}; other.index = 2; other.player = 1;
    other.curstate.solid = SOLID_SLIDEBOX;
    other.curstate.weaponmodel = slots[LanternPlayer].index;
    other.origin[0] = 5; other.origin[1] = 6; other.origin[2] = 7;
    Pose(LanternPlayer, other); CofLightEquipmentEntity(other);
    Check(At(2, 21, 22, 23, 440), "remote held lantern uses the merged pose");
    other.curstate.weaponmodel = slots[FlarePlayer].index;
    other.curstate.iuser4 = gear::LanternStateBit;
    Pose(FlarePlayer, other); CofLightEquipmentEntity(other);
    Check(At(2, 5, 6, 15.5f, 440) && At(2050, 1, 2, 3, 220),
        "remote carried lantern and held flare have separate light keys");
    other.curstate.usehull = 1; CofLightEquipmentEntity(other);
    Check(At(2, 5, 6, 13, 440), "crouch changes remote eye offset");
    other.curstate.spectator = 1;
    const auto before = allocations; CofLightEquipmentEntity(other);
    Check(allocations == before, "remote spectator never refreshes lights");
    View();
    Check(!Off(2) && !Off(2050), "retain through the next renderer collection");
    View();
    Check(Off(2) && Off(2050), "removed owner retires both sources");
    other.curstate.spectator = 0; other.curstate.weaponmodel = 0;
    CofLightEquipmentEntity(other);
    if (auto* slot = Light(2)) {
        slot->key = 12345;
        slot->radius = 128;
        ResetCofLightEquipment();
        Check(slot->key == 12345 && slot->radius == 128, "do not clear a reassigned engine slot");
    } else Check(false, "expected a live remote light");
}
}

int main()
{
    using namespace fixture;
    LateModels();
    ClockAndCatalog();
    OwnerStates();
    Flares();
    RemoteAndExpiry();
    csol::client::ResetCofLightEquipment();
    std::cout << checks << " checks, " << failures << " failures\n";
    return failures ? 1 : 0;
}
