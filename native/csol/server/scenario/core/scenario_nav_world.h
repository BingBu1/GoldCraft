// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "game_shared/bot/nav_area.h"
#include "scenario_nav_search.h"
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

// Indexes the map owner's actual SDK NAV areas in load order. Reset before
// deleting those areas or releasing map edicts; callbacks may reset this
// object, but its owner must outlive an in-progress query.
class CCSOLScenarioNavWorld
{
public:
    bool Initialize(std::span<CNavArea* const> areas);
    // Map owners with immutable compass links and geometry may precompute
    // their ground graph. Ladder links and exclusions are read per query.
    bool InitializeRoutes(std::span<CNavArea* const> areas);
    bool HasLostCityRamp() const;
    bool HasRouteIndex() const { return bool(m_routes); }
    // Only the map owner may freeze the topology after the last ladder is bound.
    // Moving targets, per-agent restrictions and blocked links remain live.
    bool PrepareSharedRoutes();
    bool CanWalkTo(CNavArea* start, CNavArea* goal, const Vector& destination,
        std::span<const CSOLNavBlockedEdge> blocked = {}) const;
    CSOLNavSearchResult FindRoute(CNavArea* start, CNavArea* goal, const Vector& destination,
        bool climber, std::span<const CNavLadder* const> climberLadders, CNavArea*& closest,
        bool allowLadders = true, std::span<const CSOLNavBlockedEdge> blocked = {}) const;
    void Reset();
    std::uint64_t Generation() const { return m_generation; }
    // Reset/failed Initialize also advance generation. A nonzero generation
    // is a cancellation identity, never proof that usable areas were loaded.
    bool Ready() const { return !m_search.offsets.empty(); }
    CNavArea* AreaAt(const Vector& point, float beneath = 120.0f) const;
    CNavArea* Nearest(const Vector& point, bool anyZ = false, bool skipGround = false) const;
    bool GroundHeight(const Vector& point, float& height, Vector* normal = nullptr) const;
    bool SimpleGroundHeight(const Vector& point, float& height, Vector* normal = nullptr) const;

private:
    friend class CCSOLScenarioNavigation;
    void BindLostCityRamp();
    int GridX(float x) const;
    int GridY(float y) const;
    struct Grid
    {
        std::vector<std::size_t> offsets;
        std::vector<CNavArea*> entries;
        std::span<CNavArea* const> Cell(int index) const
        {
            return std::span<CNavArea* const>(entries).subspan(
                offsets[index], offsets[index + 1] - offsets[index]);
        }
    };
    Grid m_search, m_points;
    struct RouteIndex;
    std::shared_ptr<RouteIndex> m_routes;
    float m_minX{}, m_minY{};
    int m_sizeX{}, m_sizeY{};
    std::uint64_t m_generation{};
};
