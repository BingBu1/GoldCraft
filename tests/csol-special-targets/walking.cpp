// SPDX-License-Identifier: GPL-3.0-or-later
#include "../csol-scenario-rules-session/sdk_engine.hpp"
#include "../csol-scenario-navigation-loader/support.hpp"
#include "../../native/csol/server/scenario/core/scenario_navigation.h"
#include "../../native/csol/server/scenario/core/scenario_nav_path.h"
#include <fstream>
#include <iterator>

namespace
{
using sdk_test::Check;
using sdk_test::Require;
using sdk_test::Engine;

void CheckStrip(Engine& engine)
{
    using nav_loader_test::Area;
    csol::scenario::NavigationFile graph;
    graph.areas = {Area(1, -25, 0, 0, 12.5f), Area(2, 0, 0, 0, 12.5f),
                   Area(3, 25, 0, 192, 12.5f)};
    auto& strip = graph.areas[1];
    strip.attributes = NAV_JUMP;
    strip.high.z = strip.northEastZ = 192;
    graph.areas[0].connections[EAST] = {2};
    strip.connections[EAST] = {3};
    strip.connections[WEST] = {1};
    graph.areas[2].connections[WEST] = {2};
    for (float rise : {192.f, StepHeight, 0.f})
    {
        strip.high.z = strip.northEastZ = rise;
        graph.areas[2] = Area(3, 25, 0, rise, 12.5f);
        graph.areas[2].connections[WEST] = {2};
        engine.files["maps/strip.nav"] = nav_loader_test::Encode(graph);
        csol::scenario::ResourceError error;
        auto nav = CCSOLScenarioNavigation::Load("strip", {Engine::Load, Engine::Free}, error);
        Require(nav && nav->Areas().size() == 3, "three-area strip loaded");
        auto* low = nav->Areas().front();
        auto* high = nav->Areas().back();
        CNavArea* closest{};
        const auto reached = [&](CNavArea* from, CNavArea* to, bool ordinary) {
            return CSOL_FindScenarioRoute(from, to, *to->GetCenter(), false, {}, closest, ordinary)
                == CSOLNavSearchResult::Reached;
        };
        std::srand(17);
        const int expected = std::rand();
        std::srand(17);
        Check(reached(low, high, false) == (rise <= StepHeight), "upward walking capability");
        Check(reached(high, low, false), "downward link remains reachable");
        Check(reached(low, high, true), "ordinary jumper can use the original link");
        Check(std::rand() == expected, "route search consumes no portal RNG");
    }
}

void CheckTraceMap(Engine& engine, const char* navFile)
{
    std::ifstream input(navFile, std::ios::binary);
    Require(input.good(), "zs_trace NAV readable");
    engine.files["maps/zs_trace.nav"] = {std::istreambuf_iterator<char>(input), {}};
    csol::scenario::ResourceError error;
    auto nav = CCSOLScenarioNavigation::Load("zs_trace", {Engine::Load, Engine::Free}, error);
    Require(nav && nav->World().Ready(), "original zs_trace NAV loaded");
    const Vector start(12, -1062, -191.96f), player(825, -2400, .03125f);
    const CSOLNavBlockedEdge thirdDoor{1708, 1711};
    CSOLScenarioRoute route;
    auto uses = [&](unsigned id) {
        return std::any_of(route.segments.begin(), route.segments.begin() + route.count,
            [id](const auto& s) { return s.area->GetID() == id; });
    };
    for (bool ground : {false, true})
    {
        Require(CSOL_BuildScenarioRoute(route, nav->World(), start, player, false, {}, !ground,
            std::span(&thirdDoor, 1)), "closed third door detour generated");
        Check(route.search == CSOLNavSearchResult::Reached && uses(1728), "detour via fourth door");
        Check(ground ? !uses(3047) : uses(3047), "only ordinary jumper takes the north ledge");
        std::cout << (ground ? "walk" : "ordinary") << " count=" << route.count
                  << " north=" << uses(3047) << " fourth=" << uses(1728) << '\n';
        if (ground)
        {
            Check(uses(1317) && uses(1319), "walking route uses the eastern ramp");
            for (int i = 1; i < route.count; ++i)
                if (route.segments[i].area->GetID() == 1244)
                {
                    const auto& p = route.segments[i].pos;
                    Check(p.y == -1137.5f, "low entrance coincides with native torso step replay");
                    std::cout << "east entrance " << p.x << " " << p.y << " " << p.z << '\n';
                }
        }
    }
    // At this observed foot position the torso can climb the east ramp. A build
    // with the older search objects instead turns west toward a jump-only ledge.
    const Vector rampFoot(367.63f, -1170.00f, -177.69f);
    Require(CSOL_BuildScenarioRoute(route, nav->World(), rampFoot, player, false, {}, false,
        std::span(&thirdDoor, 1)), "route can be built from the measured slope position");
    Check(route.search == CSOLNavSearchResult::Reached && route.count > 2 &&
        route.segments[0].area->GetID() == 1317 && route.segments[1].area->GetID() == 1318 &&
        route.segments[2].area->GetID() == 2505 && uses(1728) && !uses(3047),
        "walking route continues uphill toward the open fourth door");

    Require(CSOL_BuildScenarioRoute(route, nav->World(), start, player, false, {}, false),
            "reopened third door route generated");
    Check(route.search == CSOLNavSearchResult::Reached && uses(1711) && !uses(1728),
          "opening the third door restores the short route");
}
}

int main(int argc, char** argv)
{
    try
    {
        auto engine = std::make_unique<Engine>();
        CheckStrip(*engine);
        if (argc == 2) CheckTraceMap(*engine, argv[1]);
    }
    catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 2; }
    std::cout << "walking checks=" << sdk_test::checks << " failures=" << sdk_test::failures << '\n';
    return sdk_test::failures ? 1 : 0;
}
