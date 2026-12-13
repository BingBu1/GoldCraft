// SPDX-License-Identifier: GPL-3.0-or-later
// Adapted from ReGameDLL_CS game_shared/bot/nav_area.h (GPL-2.0-or-later
// with its Half-Life Engine linking exception). CSO's mode15 edge cost and
// climber ladder restrictions replace the ordinary CS navigation policy.
#include "precompiled.h"
#include "scenario_nav_search.h"
#include "scenario_nav_world.h"
#include "../special/walking_portal.h"
#include "scenario_performance.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace
{
bool Finite(const Vector& point)
{
    return std::isfinite(point.x) && std::isfinite(point.y) && std::isfinite(point.z);
}

float DistanceSquared(const Vector& a, const Vector& b)
{
    const float x = a.x - b.x;
    const float y = a.y - b.y;
    const float z = a.z - b.z;
    const float xy = y * y + x * x;
    return xy + z * z;
}

float Remaining(const CNavArea& area, const Vector& destination)
{
    return static_cast<float>(std::sqrt(static_cast<double>(
        DistanceSquared(*area.GetCenter(), destination))));
}

bool Walkable(const CNavArea& from, const CNavArea& to, NavTraverseType how)
{
    Vector crossing;
    return !csol::special::JumpPortal(from, to) ||
        csol::special::WalkingPortal(from, to, how, crossing);
}

// Mutable SDK graphs retain the original live-list implementation.
struct LiveGraph
{
    using Node = CNavArea;
    static Node* Lookup(CNavArea* area) { return area; }
    static CNavArea* Area(Node* node) { return node; }
    static bool Seen(Node* node) { return node->IsOpen() || node->IsClosed(); }
    static bool Open(Node* node) { return node->IsOpen(); }
    static void Push(Node* node, bool decrease)
    {
        if (decrease) node->UpdateOnOpenList();
        else node->AddToOpenList();
    }
    static Node* Pop() { return CNavArea::PopOpenList(); }
    template<class Visit>
    static void Ground(Node* area, Visit visit)
    {
        for (int direction = NORTH; direction < NUM_DIRECTIONS; ++direction)
            for (const auto& connection : *area->GetAdjacentList(static_cast<NavDirType>(direction)))
                visit(connection.area, static_cast<NavTraverseType>(direction));
    }
};
}

// One fixed workspace per map. The server thread runs each query to completion
// without callbacks. Only ladder endpoints and the start need a pointer lookup.
struct CCSOLScenarioNavWorld::RouteIndex
{
    struct Node
    {
        CNavArea* area{};
        unsigned first{}, count{};
        unsigned epoch{}, position{};
    };
    struct Edge
    {
        Node* target;
        float distance;
        unsigned char how;
        bool walkable;
    };
    struct Entry
    {
        Node* node;
        float total;
        std::uint64_t order;
        bool Before(const Entry& other) const
        {
            return total < other.total || (total == other.total && order < other.order);
        }
    };
    std::vector<Node> nodes;
    std::vector<Edge> links;
    std::unordered_map<CNavArea*, Node*> lookup;
    std::vector<Entry> heap;
    unsigned epoch{}, size{};
    std::uint64_t order{};
    bool outside{};

    bool Build(std::span<CNavArea* const> areas)
    {
        // Optional index only. Bound all storage even on a sparse or malformed NAV.
        if (areas.size() > 65536) return false;
        std::size_t count = 0;
        nodes.resize(areas.size());
        lookup.reserve(areas.size());
        for (std::size_t i = 0; i < areas.size(); ++i)
        {
            auto* area = areas[i];
            if (!lookup.emplace(area, &nodes[i]).second || !Finite(*area->GetCenter())) return false;
            nodes[i].area = area;
            for (int d = NORTH; d < NUM_DIRECTIONS; ++d)
            {
                const auto n = area->GetAdjacentList(static_cast<NavDirType>(d))->size();
                if (n > 1048576 - count) return false;
                count += n;
            }
        }
        links.reserve(count);
        heap.resize(nodes.size());
        for (auto& node : nodes)
        {
            node.first = static_cast<unsigned>(links.size());
            LiveGraph::Ground(node.area, [&](CNavArea* next, NavTraverseType how)
            {
                auto* target = Lookup(next);
                const float distance = target ? DistanceSquared(*next->GetCenter(), *node.area->GetCenter()) : 0;
                links.push_back({target, distance, static_cast<unsigned char>(how),
                    target && next != node.area && Walkable(*node.area, *next, how)});
            });
            node.count = static_cast<unsigned>(links.size()) - node.first;
        }
        return !outside;
    }

    void Begin()
    {
        if (++epoch == 0)
        {
            for (auto& node : nodes) node.epoch = 0;
            ++epoch;
        }
        size = 0;
        order = 0;
        outside = false;
    }
    Node* Lookup(CNavArea* area)
    {
        if (!area) return nullptr;
        const auto it = lookup.find(area);
        if (it != lookup.end()) return it->second;
        outside = true;
        return nullptr;
    }
    static CNavArea* Area(Node* node) { return node ? node->area : nullptr; }
    bool Seen(const Node* node) const { return node->epoch == epoch; }
    bool Open(const Node* node) const { return Seen(node) && node->position != ~0u; }
    template<class Visit>
    void Ground(Node* node, Visit visit) const
    {
        for (unsigned i = node->first; i < node->first + node->count; ++i)
        {
            const auto& edge = links[i];
            visit(edge.target, static_cast<NavTraverseType>(edge.how), edge.distance, edge.walkable);
        }
    }
    void Place(unsigned at, const Entry& entry)
    {
        heap[at] = entry;
        entry.node->position = at;
    }
    void Push(Node* node, bool decrease)
    {
        unsigned i = decrease ? node->position : size++;
        const float total = node->area->GetTotalCost();
        // SDK UpdateOnOpenList moves only past strictly higher costs. A real
        // decrease joins the end of its new tie group. A rounded tie stays put.
        if (decrease && total == heap[i].total) return;
        node->epoch = epoch;
        const Entry entry{node, total, ++order};
        while (i)
        {
            const auto parent = (i - 1) / 4;
            if (!entry.Before(heap[parent])) break;
            Place(i, heap[parent]);
            i = parent;
        }
        Place(i, entry);
    }
    Node* Pop()
    {
        if (!size) return nullptr;
        auto* node = heap[0].node;
        node->position = ~0u;
        if (!--size) return node;
        const Entry last = heap[size];
        unsigned i = 0;
        while (4 * i + 1 < size)
        {
            const unsigned first = 4 * i + 1;
            unsigned child = first;
            for (unsigned j = first + 1; j < first + 4 && j < size; ++j)
                if (heap[j].Before(heap[child])) child = j;
            if (!heap[child].Before(last)) break;
            Place(i, heap[child]);
            i = child;
        }
        Place(i, last);
        return node;
    }
};

bool CCSOLScenarioNavWorld::InitializeRoutes(std::span<CNavArea* const> areas)
{
    if (!Initialize(areas)) return false;
    try
    {
        auto index = std::make_shared<RouteIndex>();
        if (index->Build(areas)) m_routes = std::move(index);
    }
    catch (const std::bad_alloc&) { /* The SDK graph is still usable. */ }
    return true;
}

template<class Graph>
static CSOLNavSearchResult Search(Graph& graph, CNavArea* start, CNavArea* goal,
    const Vector& destination, bool climber,
    std::span<const CNavLadder* const> climberLadders, CNavArea*& closest, bool allowLadders,
    std::span<const CSOLNavBlockedEdge> blocked)
{
    using namespace csol::scenario::perf;
    Scope performance(Timer::Search);
    using Result = CSOLNavSearchResult;
    closest = nullptr;
    if (!start || !Finite(destination) || !Finite(*start->GetCenter()) ||
        (goal && !Finite(*goal->GetCenter()))) return Result::Failed;

    start->SetParent(nullptr);
    if (start == goal)
    {
        closest = start;
        Add(Counter::SearchReached);
        return Result::Reached;
    }

    const float initialDistance = Remaining(*start, destination);
    if (!std::isfinite(initialDistance)) return Result::Failed;
    CNavArea::ClearSearchLists();
    start->SetTotalCost(initialDistance);
    start->SetCostSoFar(0);
    auto* root = graph.Lookup(start);
    if (!root) return Result::Failed;
    graph.Push(root, false);
    Add(Counter::SearchInsert);
    closest = start;
    float closestDistance = initialDistance;
    bool valid = true;

    while (auto* node = graph.Pop())
    {
        CNavArea* area = graph.Area(node);
        Add(Counter::SearchExpanded);
        if (area == goal)
        {
            closest = goal;
            Add(Counter::SearchReached);
            return Result::Reached;
        }

        const auto visit = [&](typename Graph::Node* target, NavTraverseType how,
                               float distance = -1.0f, bool walkable = true)
        {
            Add(Counter::SearchEdges);
            auto* next = graph.Area(target);
            if (!valid || !next || next == area) return;
            for (const auto& edge : blocked)
                if (edge.from == area->GetID() && edge.to == next->GetID()) return;
            if (distance < 0)
            {
                if (!allowLadders && !Walkable(*area, *next, how)) return;
                if (!Finite(*next->GetCenter())) { valid = false; return; }
                distance = DistanceSquared(*next->GetCenter(), *area->GetCenter());
            }
            else if (!allowLadders && !walkable) return;
            // MP 109347DB: squared centre distance, including ladder edges.
            // The heuristic below is linear distance. Do not replace this
            // deliberate mismatch with the stock hostage cost functor.
            const float cost = distance + area->GetCostSoFar();
            if (!std::isfinite(cost)) { valid = false; return; }
            if (graph.Seen(target) && next->GetCostSoFar() <= cost) return;
            const float remaining = Remaining(*next, destination);
            const float total = cost + remaining;
            if (!std::isfinite(remaining) || !std::isfinite(total)) { valid = false; return; }
            if (remaining < closestDistance)
            {
                closest = next;
                closestDistance = remaining;
            }
            next->SetParent(area, how);
            next->SetCostSoFar(cost);
            next->SetTotalCost(total);
            const bool decrease = graph.Open(target);
            Add(decrease ? Counter::SearchDecrease : Counter::SearchInsert);
            graph.Push(target, decrease);
        };

        // Preserve N/E/S/W list order, then ascending ladders, then descending.
        graph.Ground(node, visit);

        if (valid && !allowLadders)
        {
            area->AddToClosedList();
            continue;
        }
        const auto restricted = [&](const CNavLadder* ladder)
        {
            return !climber && std::find(climberLadders.begin(), climberLadders.end(), ladder) !=
                climberLadders.end();
        };
        for (const auto* ladder : *area->GetLadderList(LADDER_UP))
        {
            if (!ladder) { valid = false; break; }
            if (ladder->m_isDangling) continue;
            if (!restricted(ladder))
            {
                visit(graph.Lookup(ladder->m_topForwardArea), GO_LADDER_UP);
                visit(graph.Lookup(ladder->m_topLeftArea), GO_LADDER_UP);
                visit(graph.Lookup(ladder->m_topRightArea), GO_LADDER_UP);
            }
            // MP's top-direction cursor is initialized once for the entire
            // up list, not once per ladder (the stock SDK also does this).
            // Even a climber-only first ladder consumes that cursor.
            break;
        }
        for (const auto* ladder : *area->GetLadderList(LADDER_DOWN))
        {
            if (!ladder) { valid = false; break; }
            // The original +41 gate is shared by both ladder directions.
            if (!restricted(ladder)) visit(graph.Lookup(ladder->m_bottomArea), GO_LADDER_DOWN);
        }
        if (!valid)
        {
            closest = nullptr;
            CNavArea::ClearSearchLists();
            return Result::Failed;
        }
        area->AddToClosedList();
    }
    // The caller builds a partial path through closest; lack of a connected
    // goal is not a fabricated direct line through the obstacle.
    Add(Counter::SearchPartial);
    return Result::Partial;
}

CSOLNavSearchResult CSOL_FindScenarioRoute(CNavArea* start, CNavArea* goal,
    const Vector& destination, bool climber,
    std::span<const CNavLadder* const> climberLadders, CNavArea*& closest, bool allowLadders,
    std::span<const CSOLNavBlockedEdge> blocked)
{
    LiveGraph graph;
    return Search(graph, start, goal, destination, climber, climberLadders, closest, allowLadders, blocked);
}

CSOLNavSearchResult CCSOLScenarioNavWorld::FindRoute(CNavArea* start, CNavArea* goal,
    const Vector& destination, bool climber,
    std::span<const CNavLadder* const> climberLadders, CNavArea*& closest, bool allowLadders,
    std::span<const CSOLNavBlockedEdge> blocked) const
{
    if (!Ready())
    {
        closest = nullptr;
        return CSOLNavSearchResult::Failed;
    }
    if (m_routes)
    {
        m_routes->Begin();
        const auto result = Search(*m_routes, start, goal, destination, climber, climberLadders,
            closest, allowLadders, blocked);
        if (!m_routes->outside) return result;
    }
    // A late-bound ladder can point outside the compiled graph. Re-run on
    // the complete SDK graph before returning a partial or choosing a path.
    return CSOL_FindScenarioRoute(start, goal, destination, climber, climberLadders, closest, allowLadders, blocked);
}
