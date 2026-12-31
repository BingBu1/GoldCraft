// SPDX-License-Identifier: GPL-3.0-or-later
// Standalone x86 SDK test. Link with the same server objects as mp.dll,
// without mp.def or /DLL. Pass the installed zs_lostcity.nav as argv[1].
#include "precompiled.h"
#include "../csol-scenario-navigation-loader/support.hpp"
#include "../../native/csol/server/scenario/core/scenario_navigation.h"
#include "../../native/csol/server/scenario/core/scenario_nav_path.h"
#include "../../native/csol/server/scenario/core/scenario_lostcity_ramp.h"

namespace
{
using difficulty_test::Require;
namespace ramp = csol::scenario::lostcity;

bool Crosses(const CSOLScenarioRoute& route, unsigned from, unsigned to)
{
    for (int i = 1; i < route.count; ++i)
        if (route.segments[i - 1].area->GetID() == from && route.segments[i].area->GetID() == to)
            return true;
    return false;
}

void Walk(const CCSOLScenarioNavWorld& world, Vector start, Vector goal, unsigned destination)
{
    CSOLScenarioRoute route;
    Require(ramp::Project(goal, true), "upper approach");
    ramp::Project(start, false);
    Require(CSOL_BuildScenarioRoute(route, world, start, goal, false, {}, true, ramp::UnsafeAscent) &&
        route.search == CSOLNavSearchResult::Reached && route.count > 1, "full approach");
    Require(route.segments[route.count - 1].area->GetID() == destination, "upper destination");
    for (auto edge : ramp::UnsafeAscent)
        Require(!Crosses(route, edge.from, edge.to), "no street shortcut");
    if (start.z < 300)
    {
        Require(Crosses(route, 620, 41), "first plate");
        Require(Crosses(route, 675, 534), "second plate");
    }
    else
        Require(route.count <= 6 && !Crosses(route, 724, 712), "no return to street from above");
}

void Exercise(const CCSOLScenarioNavWorld& world)
{
    const Vector street(0, 780, 256.03125f), east(205, 530, 436), lip(135, 509, 436);
    const auto* raw = world.AreaAt(lip);
    Require(raw && raw->GetID() == 730, "unmodified cabinet projection");
    for (int pass = 0; pass < 12; ++pass)
    {
        CSOLScenarioRoute route;
        Require(CSOL_BuildScenarioRoute(route, world, street, east, false, {}), "unfiltered search");
        Require(Crosses(route, 700, 702) && Crosses(route, 699, 712), "original shortcut remains available");
        for (const auto& start : {street, Vector(0, 608, 256.03125f), Vector(-35, 605, 256.03125f)})
        {
            Walk(world, start, lip, 694);
            Walk(world, start, Vector(135, 509, 418), 694);
            Walk(world, start, east, 733);
            Walk(world, start, Vector(139, 555, 436), 733);
            Walk(world, start, Vector(94, 527, 433.8f), 724);
            Walk(world, start, Vector(0, 511, 413.66f), 723);
        }
        Walk(world, Vector(135, 509, 400), east, 733);
        Walk(world, Vector(205, 530, 400), lip, 694);
        Require(CSOL_BuildScenarioRoute(route, world, Vector(205, 530, 400), street, false, {}) &&
            Crosses(route, 724, 712) && Crosses(route, 702, 700), "downhill remains available");
    }
    for (Vector test : {Vector(125, 534, 393), Vector(135, 509, 395), Vector(135, 509, 490),
            Vector(135, 528, 436), Vector(135, 509, 292), Vector(160, 560, 436), Vector(-30, 600, 292)})
    {
        const Vector initial = test;
        Require(!ramp::Project(test, true) && test.x == initial.x && test.y == initial.y &&
            test.z == initial.z, "do not redirect another surface or high airborne goal");
    }
}

void Test(const char* file)
{
    using namespace nav_loader_test;
    Files files;
    auto& data = files.contents["maps/zs_lostcity.nav"];
    data = Read(std::filesystem::path(file));
    files.contents["maps/other.nav"] = data;
    const auto load = [&](const char* name, std::optional<unsigned> size)
    {
        csol::scenario::ResourceError error;
        auto owner = CCSOLScenarioNavigation::Load(name, files.Api(), error, size);
        Require(owner && owner->World().Ready() && owner->Areas().size() == 305, "real NAV");
        // Every graph link resolves. The stock file also contains 1,702
        // stale encounter endpoints and 574 missing hiding spot references.
        Require(owner->UnresolvedReferences() == 2276, "preserve encounter diagnostics");
        for (const auto* area : owner->Areas())
            for (int direction = 0; direction < 4; ++direction)
                for (auto edge : *area->GetAdjacentList(static_cast<NavDirType>(direction)))
                    Require(edge.area != nullptr, "connected graph");
        return owner;
    };
    auto owner = load("zs_lostcity", 2093360);
    const auto& world = owner->World();
    Require(world.HasLostCityRamp(), "map identity");
    Require(!load("other", 2093360)->World().HasLostCityRamp(), "different map name");
    Require(!load("zs_lostcity", 1)->World().HasLostCityRamp(), "BSP mismatch");
    Require(!load("zs_lostcity", {})->World().HasLostCityRamp(), "unknown BSP size");
    data.back() ^= 1;
    Require(!load("zs_lostcity", 2093360)->World().HasLostCityRamp(), "different NAV revision");
    data.back() ^= 1;
    // This BSP contains zero func_ladder entities. Any trace in this
    // all-on-mesh exercise is unexpected, including ground fallbacks.
    globalvars_t globals{};
    globals.pStringBase = "";
    gpGlobals = &globals;
    g_engfuncs.pfnFindEntityByString = [](edict_t* after, const char* key, const char* value) -> edict_t*
    {
        Require(!after && !std::strcmp(key, "classname") && !std::strcmp(value, "func_ladder"),
            "only enumerate map ladders");
        return nullptr;
    };
    g_engfuncs.pfnTraceLine = [](const float*, const float*, int, edict_t*, TraceResult*)
    { throw std::runtime_error("unexpected trace"); };
    Exercise(world);
    ConfigError error;
    Require(owner->BuildLadders(error) && !owner->LadderCount(), "bind shared routes");
    Exercise(world);
    auto generation = world.Generation();
    owner->Invalidate();
    Require(!world.HasLostCityRamp() && !world.Ready() && world.Generation() != generation, "map reset");
    gpGlobals = nullptr;
}
}

int main(int argc, char** argv)
{
    try
    {
        Require(argc == 2, "expected a zs_lostcity.nav path");
        Test(argv[1]);
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "Lost City checks=" << difficulty_test::checks
              << " failures=" << difficulty_test::failures << '\n';
    return difficulty_test::failures ? 1 : 0;
}
