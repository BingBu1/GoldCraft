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
#include <array>
#include <bitset>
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
    bool outside{}, lostCityRamp{};
    struct Reverse;
    std::unique_ptr<Reverse> reverse;
    bool Excluded(const Node* node, float cost) const;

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

// Built once after ladder registration. The reverse graph includes every
// possible ladder exit, even restricted ones. Extra choices only lower the
// bound on competing paths, and no cached route can actually take a ladder.
struct CCSOLScenarioNavWorld::RouteIndex::Reverse
{
    static constexpr unsigned MaxAreas = 8192;
    static constexpr unsigned Limit = 1u << 26;
    struct Incoming
    {
        unsigned from, weight;
        const Edge* ground;
    };
    struct Label
    {
        unsigned best{Limit}, alternative{Limit};
        const Edge* step{};
    };
    struct Field
    {
        Node* goal{};
        std::vector<Label> labels;
    };
    struct Work
    {
        unsigned cost, index;
        bool operator<(const Work& other) const { return cost > other.cost; }
    };

    Node* base{};
    std::vector<unsigned> offsets, reachable, queue;
    std::vector<Incoming> incoming;
    std::vector<Work> pending;
    struct Hop { const Edge* edge; float cost, score; };
    std::vector<Hop> path;
    std::array<Node*, 32> walkingGoals{};
    std::array<Field, 4> fields;
    const Field* active{};
    double ceiling{};
    std::array<Node*, 8> recent{};
    unsigned walkSlot{}, fieldSlot{}, request{};

    static bool Bounded(const Vector& v)
    {
        // Even a path through the entire index must have finite SDK scores.
        return std::abs(v.x) <= 1e12f && std::abs(v.y) <= 1e12f && std::abs(v.z) <= 1e12f;
    }

    static unsigned LowerCost(float cost)
    {
        // Below 2^26 one binary32 addition can lose at most 2 units.
        // Subtract a full spacing so every sum of these integer weights
        // bounds the forward float accumulation, independent of its order.
        if (cost >= Limit) return Limit;
        return cost > 4 ? static_cast<unsigned>(cost) - 4 : 0;
    }

    bool Build(RouteIndex& graph)
    {
        const auto count = graph.nodes.size();
        if (count > MaxAreas || graph.links.size() > 65536) return false;
        base = graph.nodes.data();
        offsets.resize(count + 1);
        std::size_t total = 0;
        const auto visit = [&](auto emit)
        {
            for (unsigned i = 0; i < count; ++i)
            {
                auto* area = base[i].area;
                if (!Bounded(*area->GetCenter())) return false;
                for (unsigned j = base[i].first; j < base[i].first + base[i].count; ++j)
                {
                    const auto& edge = graph.links[j];
                    if (edge.target && edge.target != &base[i])
                        emit(edge.target, Incoming{i, LowerCost(edge.distance), &edge});
                }
                const auto ladderExit = [&](CNavArea* next)
                {
                    if (!next || next == area) return true;
                    const auto it = graph.lookup.find(next);
                    if (it == graph.lookup.end() || !Bounded(*next->GetCenter())) return false;
                    const auto cost = DistanceSquared(*area->GetCenter(), *next->GetCenter());
                    emit(it->second, Incoming{i, LowerCost(cost), nullptr});
                    return true;
                };
                for (auto* ladder : *area->GetLadderList(LADDER_UP))
                    if (!ladder || !ladderExit(ladder->m_topForwardArea) ||
                        !ladderExit(ladder->m_topLeftArea) || !ladderExit(ladder->m_topRightArea))
                        return false;
                for (auto* ladder : *area->GetLadderList(LADDER_DOWN))
                    if (!ladder || !ladderExit(ladder->m_bottomArea)) return false;
            }
            return true;
        };
        if (!visit([&](Node* to, Incoming) { ++offsets[to - base]; ++total; }) || total > 65536)
            return false;
        unsigned end = 0;
        for (auto& offset : offsets) { end += offset; offset = end; }
        incoming.resize(total);
        if (!visit([&](Node* to, Incoming arc) { incoming[--offsets[to - base]] = arc; }))
            return false;
        reachable.resize(count);
        queue.reserve(count);
        path.reserve(count);
        pending.reserve(total + 1);
        for (auto& field : fields) field.labels.resize(count);
        return true;
    }

    // Only a boolean is needed here. A blocked query must never publish
    // its partial traversal into a column shared by other actors.
    bool WalkBlocked(Node* start, Node* goal, std::span<const CSOLNavBlockedEdge> blocked)
    {
        std::bitset<MaxAreas> seen;
        queue.clear();
        queue.push_back(static_cast<unsigned>(goal - base));
        seen[goal - base] = true;
        for (std::size_t head = 0; head < queue.size(); ++head)
        {
            const auto node = queue[head];
            const auto to = base[node].area->GetID();
            for (auto j = offsets[node]; j < offsets[node + 1]; ++j)
            {
                const auto& arc = incoming[j];
                if (!arc.ground || !arc.ground->walkable || seen[arc.from]) continue;
                // Incoming arcs are traversed backwards. Blocks use the
                // original directed edge, including for bidirectional links.
                const auto from = base[arc.from].area->GetID();
                if (std::any_of(blocked.begin(), blocked.end(), [=](const CSOLNavBlockedEdge& edge)
                    { return edge.from == from && edge.to == to; })) continue;
                if (base + arc.from == start) return true;
                seen[arc.from] = true;
                queue.push_back(arc.from);
            }
        }
        return false;
    }

    bool Walk(Node* start, Node* goal)
    {
        const auto slot = std::find(walkingGoals.begin(), walkingGoals.end(), goal);
        if (slot != walkingGoals.end())
            return (reachable[start - base] & (1u << (slot - walkingGoals.begin()))) != 0;
        const unsigned column = walkSlot++ % walkingGoals.size();
        const unsigned bit = 1u << column;
        if (walkingGoals[column])
            for (auto& row : reachable) row &= ~bit;
        walkingGoals[column] = goal;
        queue.clear();
        queue.push_back(static_cast<unsigned>(goal - base));
        reachable[goal - base] |= bit;
        for (std::size_t head = 0; head < queue.size(); ++head)
        {
            const auto node = queue[head];
            for (auto j = offsets[node]; j < offsets[node + 1]; ++j)
            {
                const auto& arc = incoming[j];
                if (!arc.ground || !arc.ground->walkable || (reachable[arc.from] & bit)) continue;
                reachable[arc.from] |= bit;
                queue.push_back(arc.from);
            }
        }
        return (reachable[start - base] & bit) != 0;
    }

    const Field* Distances(Node* goal)
    {
        for (const auto& field : fields)
            if (field.goal == goal) return &field;
        // Avoid a full reverse search on isolated requests or rapidly moving goals.
        const auto frequency = std::count(recent.begin(), recent.end(), goal);
        recent[request++ % recent.size()] = goal;
        if (frequency < 2) return nullptr;
        auto& field = fields[fieldSlot++ % fields.size()];
        field.goal = goal;
        auto& labels = field.labels;
        std::fill(labels.begin(), labels.end(), Label{});
        labels[goal - base].best = 0;
        pending.clear();
        pending.push_back({0, static_cast<unsigned>(goal - base)});
        while (!pending.empty())
        {
            std::pop_heap(pending.begin(), pending.end());
            const auto item = pending.back();
            pending.pop_back();
            if (item.cost != labels[item.index].best) continue;
            for (auto j = offsets[item.index]; j < offsets[item.index + 1]; ++j)
            {
                const auto& arc = incoming[j];
                auto& label = labels[arc.from];
                const auto cost = item.cost + arc.weight;
                if (cost < label.best)
                {
                    label.alternative = label.best;
                    label.best = cost;
                    label.step = arc.ground;
                    pending.push_back({cost, arc.from});
                    std::push_heap(pending.begin(), pending.end());
                }
                else if (cost < label.alternative) label.alternative = cost;
            }
        }
        return &field;
    }

    bool UniquePath(Node* start, Node* goal, const Vector& destination)
    {
        const auto* field = Distances(goal);
        if (!field) return false;
        // Every other route has a first differing edge. Its final g is at
        // least the exact shared prefix g plus that branch's lower bound.
        // A strictly smaller peak f on our path guarantees A* cannot pop a
        // competing goal first or replace a prefix with an equal/better one.
        // Ties, ladders and incomplete paths always use the original search.
        const float initial = Remaining(*start->area, destination);
        float cost = 0, peak = initial;
        double alternative = Limit;
        path.clear();
        for (auto* node = start; node != goal; )
        {
            const auto& label = field->labels[node - base];
            const auto* edge = label.step;
            if (!edge || path.size() >= field->labels.size()) return false;
            alternative = std::min(alternative, static_cast<double>(cost) + label.alternative);
            cost = edge->distance + cost;
            node = edge->target;
            const float score = cost + Remaining(*node->area, destination);
            peak = std::max(peak, score);
            if (peak >= Limit) return false;
            path.push_back({edge, cost, score});
        }

        if (peak >= alternative)
        {
            // The witness guarantees a goal can be popped by this peak f.
            // Keep the original A* order for every competitive prefix. Also
            // retain one full spacing for an earlier open-list insertion
            // whose later decrease may round to exactly the same f.
            active = field;
            ceiling = static_cast<double>(peak) + 4;
            return false;
        }
        CNavArea::ClearSearchLists();
        auto* previous = start->area;
        previous->SetParent(nullptr);
        previous->SetTotalCost(initial);
        previous->SetCostSoFar(0);
        for (const auto& hop : path)
        {
            auto* area = hop.edge->target->area;
            previous->AddToClosedList();
            area->SetParent(previous, static_cast<NavTraverseType>(hop.edge->how));
            area->SetCostSoFar(hop.cost);
            area->SetTotalCost(hop.score);
            previous = area;
        }
        return true;
    }
};

bool CCSOLScenarioNavWorld::RouteIndex::Excluded(const Node* node, float cost) const
{
    return static_cast<double>(cost) +
        reverse->active->labels[node - reverse->base].best > reverse->ceiling;
}

void CCSOLScenarioNavWorld::BindLostCityRamp()
{
    if (m_routes) m_routes->lostCityRamp = true;
}

bool CCSOLScenarioNavWorld::HasLostCityRamp() const
{
    return m_routes && m_routes->lostCityRamp;
}

bool CCSOLScenarioNavWorld::PrepareSharedRoutes()
{
    if (!m_routes) return false;
    m_routes->reverse.reset();
    try
    {
        auto reverse = std::make_unique<RouteIndex::Reverse>();
        if (!reverse->Build(*m_routes)) return false;
        m_routes->reverse = std::move(reverse);
        return true;
    }
    catch (const std::bad_alloc&) { return false; }
}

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

template<bool UseBounds = false, class Graph>
static CSOLNavSearchResult Search(Graph& graph, CNavArea* start, CNavArea* goal,
    const Vector& destination, bool climber,
    std::span<const CNavLadder* const> climberLadders, CNavArea*& closest, bool allowLadders,
    std::span<const CSOLNavBlockedEdge> blocked)
{
    using namespace csol::scenario::perf;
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
            if constexpr (UseBounds)
                if (graph.Excluded(target, cost)) return;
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
    csol::scenario::perf::Scope performance(csol::scenario::perf::Timer::Search);
    return Search(graph, start, goal, destination, climber, climberLadders, closest, allowLadders, blocked);
}

bool CCSOLScenarioNavWorld::CanWalkTo(CNavArea* start, CNavArea* goal, const Vector& destination,
    std::span<const CSOLNavBlockedEdge> blocked) const
{
    if (!Ready() || !start || !goal || !Finite(destination)) return false;
    if (m_routes && m_routes->reverse && RouteIndex::Reverse::Bounded(destination))
    {
        auto& graph = *m_routes;
        const auto from = graph.lookup.find(start), to = graph.lookup.find(goal);
        if (from != graph.lookup.end() && to != graph.lookup.end())
        {
            using namespace csol::scenario::perf;
            Scope performance(Timer::Search);
            const bool reached = start == goal || (blocked.empty()
                ? graph.reverse->Walk(from->second, to->second)
                : graph.reverse->WalkBlocked(from->second, to->second, blocked));
            Add(reached ? Counter::SearchReached : Counter::SearchPartial);
            return reached;
        }
    }
    CNavArea* closest{};
    return FindRoute(start, goal, destination, false, {}, closest, false, blocked) == CSOLNavSearchResult::Reached;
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
        using namespace csol::scenario::perf;
        Scope performance(Timer::Search);
        bool bounded = false;
        if (m_routes->reverse && allowLadders && blocked.empty() && start && goal && start != goal &&
            RouteIndex::Reverse::Bounded(destination))
        {
            m_routes->reverse->active = nullptr;
            const auto from = m_routes->lookup.find(start), to = m_routes->lookup.find(goal);
            if (from != m_routes->lookup.end() && to != m_routes->lookup.end() &&
                m_routes->reverse->UniquePath(from->second, to->second, destination))
            {
                closest = goal;
                Add(Counter::SearchReached);
                return CSOLNavSearchResult::Reached;
            }
            bounded = m_routes->reverse->active != nullptr;
        }
        m_routes->Begin();
        // Dispatch once per request. The ordinary heap loop never reads the
        // optional reverse field for cold targets or per-agent exclusions.
        const auto result = bounded
            ? Search<true>(*m_routes, start, goal, destination, climber, climberLadders, closest, true, {})
            : Search(*m_routes, start, goal, destination, climber, climberLadders, closest, allowLadders, blocked);
        if (!m_routes->outside) return result;
    }
    // A late-bound ladder can point outside the compiled graph. Re-run on
    // the complete SDK graph before returning a partial or choosing a path.
    return CSOL_FindScenarioRoute(start, goal, destination, climber, climberLadders, closest, allowLadders, blocked);
}
