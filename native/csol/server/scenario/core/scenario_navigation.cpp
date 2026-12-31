// SPDX-License-Identifier: GPL-3.0-or-later
// NAV field/portal semantics adapted from ReGameDLL_CS (GPL-2.0-or-later
// with its Half-Life Engine linking exception); storage is local to CSOL.
#include "precompiled.h"
#include "scenario_navigation.h"
#include "scenario_lostcity_ramp.h"

#include <algorithm>
#include <unordered_map>
#include <utility>

// Do not call stock Initialize/constructors: they increment global IDs or
// register hiding spots. The scenario graph has its own file IDs and lifetime.
CNavArea::CNavArea(CSOLNavigationStorageTag)
    : m_id{}, m_extent{}, m_center{}, m_attributeFlags{},
      m_place{}, m_neZ{}, m_swZ{}, m_clearedTimestamp{}, m_danger{}, m_dangerTimestamp{},
      m_approach{}, m_approachCount{}, m_marker{}, m_parent{}, m_parentHow(GO_NORTH),
      m_totalCost{}, m_costSoFar{}, m_nextOpen{}, m_prevOpen{}, m_openMarker{},
      m_node{}, m_prevHash{}, m_nextHash{}, m_scenarioOwned(true)
{
}

HidingSpot::HidingSpot(CSOLNavigationStorageTag)
    : m_pos{}, m_id{}, m_marker{}, m_flags{}
{
}

namespace
{
Vector Point(const csol::scenario::NavPoint& point) { return {point.x, point.y, point.z}; }
// The current Dead End BSP has a walkable spawn platform at points
// 121-124, but its paired NAV starts on the street below it. Preserve
// the original mismatch diagnostic and change only our private v5 data.
void ConnectDeadEndPlatform(csol::scenario::NavigationFile& file,
    std::span<const unsigned char> bytes)
{
    if (file.bspSize != 7361964 || file.areas.size() != 1247 || bytes.size() != 101509) return;
    std::uint64_t fingerprint = 14695981039346656037ull;
    for (const auto byte : bytes) fingerprint = (fingerprint ^ byte) * 1099511628211ull;
    if (fingerprint != 0x20ba1ddbdc6bc89aull) return;

    // The highest ID in this NAV is 4768. The two slope portals are
    // bidirectional. Only the last edge drops down to existing area 3024.
    const auto add = [&](std::uint32_t id, float y0, float z0, float y1, float z1,
                         std::uint32_t north, std::uint32_t south)
    {
        auto& area = file.areas.emplace_back();
        area.id = id;
        area.low = {1368.f, y0, z0};
        area.high = {1559.f, y1, z1};
        area.northEastZ = z0;
        area.southWestZ = z1;
        if (north) area.connections[NORTH].push_back(north);
        area.connections[SOUTH].push_back(south);
    };
    add(4769, -1056, 176, -848, 176, 0, 4770);
    add(4770, -848, 176, -736, 204, 4769, 4771);
    add(4771, -736, 208, -608, 208, 4770, 3024);
}

bool MapName(std::string_view name)
{
    if (name.empty() || name.size() > 63) return false;
    return std::all_of(name.begin(), name.end(), [](unsigned char c)
    {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '_' || c == '-';
    });
}
}

std::shared_ptr<CCSOLScenarioNavigation> CCSOLScenarioNavigation::Load(std::string_view mapName,
    csol::scenario::ResourceFileApi files, csol::scenario::ResourceError& error,
    std::optional<std::uint32_t> actualBspSize, PlaceResolver places)
{
    error = {};
    if (!MapName(mapName) || !files.load || !files.release)
    {
        error = {"", {0, "invalid scenario navigation map or file services"}};
        return {};
    }
    // Original mode15 selects .nav. Other modes' .znav selection is separate.
    const auto path = "maps/" + std::string(mapName) + ".nav";
    int length{};
    auto* bytes = files.load(path.c_str(), &length);
    const std::unique_ptr<unsigned char, void (*)(void*)> allocation(bytes, files.release);
    csol::scenario::NavigationFile file;
    if (!bytes || length < 0)
    {
        error = {path, {0, "scenario navigation file is unavailable"}};
        return {};
    }
    if (!csol::scenario::ReadNavigationV5({reinterpret_cast<const std::byte*>(bytes),
        static_cast<std::size_t>(length)}, file, error.detail))
    {
        error.path = path;
        return {};
    }
    auto owner = std::make_shared<CCSOLScenarioNavigation>();
    owner->m_bspSizeMismatch = actualBspSize && *actualBspSize != file.bspSize;
    if (mapName == "zs_deadend" && actualBspSize == 7053952)
        ConnectDeadEndPlatform(file, {bytes, static_cast<std::size_t>(length)});
    if (!owner->Initialize(std::move(file), places, error.detail))
    {
        error.path = path;
        return {};
    }
    if (actualBspSize && !owner->m_bspSizeMismatch &&
        csol::scenario::lostcity::Matches(mapName, *actualBspSize, {bytes, static_cast<std::size_t>(length)}))
        owner->m_world.BindLostCityRamp();
    return owner;
}

bool CCSOLScenarioNavigation::Initialize(csol::scenario::NavigationFile file,
    PlaceResolver places, csol::scenario::ConfigError& error)
{
    m_file = std::move(file);
    std::unordered_map<std::uint32_t, CNavArea*> areas;
    std::unordered_map<std::uint32_t, HidingSpot*> spots;
    std::vector<Place> directory;
    // Resolve names without changing the CS bot phrase table. Unknown names
    // and duplicates are omitted before interpreting one-based place entries.
    for (const auto& name : m_file.places)
    {
        const Place place = places ? places(name.c_str()) : UNDEFINED_PLACE;
        if (place != UNDEFINED_PLACE && std::find(directory.begin(), directory.end(), place) == directory.end())
            directory.push_back(place);
    }
    m_areas.reserve(m_file.areas.size());
    m_areaPointers.reserve(m_file.areas.size());
    for (const auto& record : m_file.areas)
    {
        auto area = std::make_unique<CNavArea>(CSOLNavigationStorageTag{});
        area->m_id = record.id;
        area->m_attributeFlags = record.attributes;
        area->m_extent = {Point(record.low), Point(record.high)};
        area->m_center = (area->m_extent.lo + area->m_extent.hi) / 2.0f;
        area->m_neZ = record.northEastZ;
        area->m_swZ = record.southWestZ;
        if (record.place && record.place <= directory.size()) area->m_place = directory[record.place - 1];
        for (const auto& recordSpot : record.hidingSpots)
        {
            auto spot = std::make_unique<HidingSpot>(CSOLNavigationStorageTag{});
            spot->m_id = recordSpot.id;
            spot->m_pos = Point(recordSpot.position);
            spot->m_flags = recordSpot.flags;
            area->m_hidingSpotList.push_back(spot.get());
            spots.emplace(recordSpot.id, spot.get());
            m_spots.push_back(std::move(spot));
        }
        areas.emplace(record.id, area.get());
        m_areaPointers.push_back(area.get());
        m_areas.push_back(std::move(area));
    }
    const auto resolveArea = [&](std::uint32_t id, bool reportZero = false) -> CNavArea*
    {
        const auto found = areas.find(id);
        auto* area = id && found != areas.end() ? found->second : nullptr;
        if (!area && (id || reportZero)) ++m_unresolvedReferences;
        return area;
    };
    for (std::size_t index = 0; index < m_areas.size(); ++index)
    {
        auto& area = *m_areas[index];
        const auto& record = m_file.areas[index];
        for (std::size_t direction = 0; direction < record.connections.size(); ++direction)
            for (const auto id : record.connections[direction])
            {
                NavConnect connection{};
                connection.area = resolveArea(id);
                // Keep file order, duplicates and null connections, as Load
                // does; ConnectTo would silently deduplicate this sequence.
                area.m_connect[direction].push_back(connection);
            }
        area.m_approachCount = static_cast<unsigned char>(record.approaches.size());
        for (std::size_t item = 0; item < record.approaches.size(); ++item)
        {
            const auto& source = record.approaches[item];
            auto& target = area.m_approach[item];
            target.here.area = resolveArea(source.here);
            target.prev.area = resolveArea(source.previous);
            target.next.area = resolveArea(source.next);
            target.prevToHereHow = static_cast<NavTraverseType>(source.previousHow);
            target.hereToNextHow = static_cast<NavTraverseType>(source.nextHow);
        }
        for (const auto& source : record.encounters)
        {
            SpotEncounter encounter{};
            encounter.from.area = resolveArea(source.from, true);
            encounter.to.area = resolveArea(source.to, true);
            encounter.fromDir = static_cast<NavDirType>(source.fromDirection);
            encounter.toDir = static_cast<NavDirType>(source.toDirection);
            if (encounter.from.area && encounter.to.area)
            {
                float halfWidth{};
                area.ComputePortal(encounter.to.area, encounter.toDir, &encounter.path.to, &halfWidth);
                area.ComputePortal(encounter.from.area, encounter.fromDir, &encounter.path.from, &halfWidth);
                encounter.path.from.z = encounter.from.area->GetZ(&encounter.path.from) + 36.0f;
                encounter.path.to.z = encounter.to.area->GetZ(&encounter.path.to) + 36.0f;
            }
            for (const auto& sourceSpot : source.spots)
            {
                SpotOrder order{};
                order.t = static_cast<float>(sourceSpot.position) / 255.0f;
                const auto found = spots.find(sourceSpot.id);
                order.spot = found != spots.end() ? found->second : nullptr;
                if (!order.spot) ++m_unresolvedReferences;
                encounter.spotList.push_back(order);
            }
            area.m_spotEncounterList.push_back(std::move(encounter));
        }
    }
    csol::scenario::VisitNavigationOverlaps(m_file.areas,
        [&](std::size_t i, std::size_t j) { return m_areaPointers[i]->IsOverlapping(m_areaPointers[j]); },
        [&](std::size_t i, std::size_t j) { m_areaPointers[i]->m_overlapList.push_back(m_areaPointers[j]); });
    // Original count0 remains an empty, valid file; Ready stays false so a
    // gameplay owner can explain why it cannot create a navigable round.
    if (!m_areas.empty() && !m_world.InitializeRoutes(m_areaPointers))
    {
        error = {0, "scenario navigation grid could not be initialized"};
        return false;
    }
    error = {};
    return true;
}

void CCSOLScenarioNavigation::Invalidate()
{
    m_world.Reset();
    // Retain areas/ladders until shared leases return; never free an active
    // path iterator or let an old query access a newly loaded map's edicts.
}

CCSOLScenarioNavigation::~CCSOLScenarioNavigation()
{
    // A successful A* can leave unvisited areas on the SDK's static open
    // list. Never leave that global head pointing at released owned storage.
    // Preserve a list belonging to an independent CS bot search.
    if (std::find(m_areaPointers.begin(), m_areaPointers.end(), CNavArea::m_openList) != m_areaPointers.end())
        CNavArea::ClearSearchLists();
}
