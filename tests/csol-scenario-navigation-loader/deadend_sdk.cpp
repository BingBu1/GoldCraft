// SPDX-License-Identifier: GPL-3.0-or-later
// Standalone SDK test. Pass the game directory containing maps/zs_deadend.nav.
#include "precompiled.h"
#include "tests/csol-scenario-rules-session/sdk_engine.hpp"
#include "native/csol/server/scenario/core/scenario_navigation.h"

#include <filesystem>
#include <fstream>
#include <iterator>

namespace
{
using namespace sdk_test;
using Owner = CCSOLScenarioNavigation;

CNavArea* Find(const Owner& owner, unsigned id)
{
    for (auto* area : owner.Areas())
        if (area->GetID() == id) return area;
    throw std::runtime_error("missing area " + std::to_string(id));
}

void Test(const std::filesystem::path& game)
{
    auto engine = std::make_unique<Engine>();
    std::ifstream input(game / "maps" / "zs_deadend.nav", std::ios::binary);
    Require(input.good(), "input NAV");
    auto& nav = engine->files["maps/zs_deadend.nav"];
    nav.assign(std::istreambuf_iterator<char>(input), {});
    Require(nav.size() == 101509, "reference navigation size");
    engine->files["maps/other.nav"] = nav;
    auto load = [&](const char* name, std::optional<unsigned> bspSize, std::size_t expected)
    {
        csol::scenario::ResourceError error;
        auto owner = Owner::Load(name, {Engine::Load, Engine::Free}, error, bspSize);
        Require(owner && owner->World().Ready() && owner->Areas().size() == expected, "area count");
        Require(engine->buffers.empty(), "navigation file released");
        Check(owner->StoredBspSize() == 7361964 && owner->UnresolvedReferences() == 640,
            "original metadata and unresolved references retained");
        Check(!owner->World().HasLostCityRamp(), "no Lost City bindings");
        const auto* east = Find(*owner, 3148)->GetAdjacentList(EAST);
        Check(east->size() == 1 && east->front().area == Find(*owner, 3133),
            "unrelated link unaffected");
        return owner;
    };
    auto owner = load("zs_deadend", 7053952, 1250);
    Check(owner->BspSizeMismatch(), "preserve historical size mismatch");
    auto* platform = Find(*owner, 4769);
    auto* slope = Find(*owner, 4770);
    auto* rim = Find(*owner, 4771);
    auto* street = Find(*owner, 3024);
    const auto& world = owner->World();
    for (const auto& spawn : {Vector(1464,-832,240), Vector(1528,-1024,288),
                              Vector(1424,-912,240), Vector(1504,-912,240)})
    {
        auto* area = world.AreaAt(spawn);
        Require(area == (spawn.y == -832 ? slope : platform), "spawn has a local floor");
        Check(world.CanWalkTo(area, street, *street->GetCenter()), "spawn can reach street");
    }
    const auto single = [](const CNavArea* area, NavDirType direction, const CNavArea* destination)
    {
        const auto* links = area->GetAdjacentList(direction);
        return links->size() == 1 && links->front().area == destination;
    };
    Check(single(platform, SOUTH, slope) && single(slope, NORTH, platform) &&
        single(slope, SOUTH, rim) && single(rim, NORTH, slope), "two-way slope");
    Check(single(rim, SOUTH, street) && street->GetAdjacentList(NORTH)->empty() &&
        !world.CanWalkTo(street, platform, *platform->GetCenter()), "one-way drop only");

    load("other", 7053952, 1247);
    load("zs_deadend", {}, 1247);
    load("zs_deadend", 7053953, 1247);
    Check(!load("zs_deadend", 7361964, 1247)->BspSizeMismatch(), "matching original size");
    nav.back() ^= 1;
    load("zs_deadend", 7053952, 1247);
    nav.back() ^= 1;
    owner->Invalidate();
    Check(!world.Ready(), "no route survives map shutdown");
    Check(load("zs_deadend", 7053952, 1250)->World().Ready(), "fresh graph on reload");
}
}

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    try { Test(argv[1]); }
    catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
    std::printf("deadend checks=%d failures=%d\n", sdk_test::checks, sdk_test::failures);
    return sdk_test::failures ? 1 : 0;
}
