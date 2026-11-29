// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "director.h"
#include "scp682.h"
#include "../core/game_rules_gate.h"
#include "../core/scenario_entity_lookup.h"
#include "../core/scenario_session.h"
#include "../../custom/gameplay_settings.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace
{
struct View { Vector feet, eye, facing; };
struct Candidate { CNavArea* area; int parent; NavDirType back; };
constexpr size_t SearchBudget = 96;
constexpr float Minimum = 450, Maximum = 1100;

struct Survey
{
    CCSOLScenarioSession& session;
    const std::shared_ptr<const CSOLScenarioEntityAccess> access;
    const std::uint64_t round;
    const CSOLScenarioSdkScope& scope;
    std::array<View, 32> views;
    int count{};

    bool Current() const
    {
        return access->Allowed() && scope.Current() && session.Map().RoundGeneration() == round &&
            session.Map().State() == CSOLScenarioMapState::RoundActive;
    }
    bool Collect()
    {
        for (int i=1; i<=gpGlobals->maxClients && count<int(views.size()); ++i)
        {
            auto* p = dynamic_cast<CBasePlayer*>(CSOL_ScenarioPlayerEntity(i, access));
            if (!Current()) return false;
            if (!p || !(p->pev->flags & FL_CLIENT) || p->m_iJoiningState != JOINED || p->m_iTeam != CT ||
                p->has_disconnected || p->pev->deadflag != DEAD_NO || p->pev->health <= 0 ||
                (p->pev->flags & (FL_FAKECLIENT | FL_PROXY | FL_KILLME | FL_SPECTATOR | FL_DORMANT))) continue;
            auto& v = views[count++];
            v.feet = p->pev->origin + Vector(0,0,p->pev->mins.z);
            v.eye = p->pev->origin + p->pev->view_ofs;
            UTIL_MakeVectorsPrivate(p->pev->v_angle, v.facing, nullptr, nullptr);
            if (!Current()) return false;
        }
        return count != 0;
    }

    bool Hidden(const Vector& feet) const
    {
        for (int i=0; i<count; ++i)
        {
            const auto& viewer = views[i];
            if ((feet-viewer.feet).LengthSquared() < Minimum*Minimum) return false;
            for (float height : {28.f, 56.f})
            {
                const Vector sample = feet + Vector(0,0,height);
                if (DotProduct(sample-viewer.eye, viewer.facing) <= 0) continue;
                TraceResult tr{};
                UTIL_TraceLine(viewer.eye, sample, ignore_monsters, dont_ignore_glass, nullptr, &tr);
                if (!Current() || tr.fStartSolid || tr.flFraction >= 1) return false;
            }
        }
        return true;
    }

    bool ClearLeg(Vector from, Vector to) const
    {
        // ReHLDS's standing human hull is 32 by 32 by 72. A 36-unit duck
        // hull is swept at two heights for the reptile's 56-unit torso.
        for (float z : {19.f, 39.f})
        {
            TraceResult tr{};
            UTIL_TraceHull(from + Vector(0,0,z), to + Vector(0,0,z), ignore_monsters, head_hull, nullptr, &tr);
            if (!Current() || tr.fStartSolid || tr.fAllSolid || tr.flFraction < 1) return false;
        }
        return true;
    }

    bool Reachable(const std::array<Candidate, SearchBudget>& nodes, int index, const Vector& anchor) const
    {
        while (nodes[index].parent >= 0)
        {
            const auto& entry = nodes[index];
            const auto& next = nodes[entry.parent];
            Vector portal;
            float width{};
            entry.area->ComputePortal(next.area, entry.back, &portal, &width);
            if (width < 18) return false;
            portal.z = entry.area->GetZ(&portal);
            Vector landing = portal;
            landing.z = next.area->GetZ(&landing);
            if (landing.z-portal.z > StepHeight || portal.z-landing.z > 64 ||
                !ClearLeg(*entry.area->GetCenter(), portal) || !ClearLeg(portal, landing) ||
                !ClearLeg(landing, *next.area->GetCenter())) return false;
            index = entry.parent;
        }
        return ClearLeg(*nodes[0].area->GetCenter(), anchor);
    }

    bool Spawn(const Vector& at, const Vector& toward) const
    {
        auto* ed = CREATE_NAMED_ENTITY(MAKE_STRING("monster_scp682"));
        if (!Current() || !ed || ed->free) return false;
        const EHANDLE entity(ed);
        ed->v.origin = at + Vector(0,0,1);
        ed->v.angles = Vector(0,UTIL_VecToYaw(toward-at),0);
        const int result = DispatchSpawn(ed);
        if (!Current()) return false;
        auto* monster = session.Monsters().At(CCSOLMonsterPool::Scp682Slot);
        return result >= 0 && monster && entity.Get<CBaseEntity>() == monster &&
            session.Monsters().Borrowed(*monster) && monster->pev->takedamage != DAMAGE_NO;
    }

    bool Search(int player, unsigned rotation) const
    {
        auto nav = session.ScenarioNavigation();
        if (!nav || !nav->World().Ready()) return false;
        const Vector anchor = views[player].feet;
        auto* start = nav->World().AreaAt(anchor + Vector(0,0,4));
        if (!Current() || !start) return false;
        std::array<Candidate, SearchBudget> nodes{};
        nodes[0] = {start, -1, NORTH};
        size_t used = 1;
        int traces = 0;
        for (size_t i=0; i<used && Current(); ++i)
        {
            const auto* area = nodes[i].area;
            const Vector pos = *area->GetCenter();
            const float distance = (pos-anchor).LengthSquared();
            if (distance >= Minimum*Minimum && distance <= Maximum*Maximum && Hidden(pos))
            {
                if (Reachable(nodes,int(i),anchor) && Spawn(pos,anchor)) return true;
                if (++traces >= 12 || !Current()) return false;
            }
            if (!Current() || distance > Maximum*Maximum) continue;
            for (unsigned side=0; side<NUM_DIRECTIONS && used<nodes.size(); ++side)
            {
                const auto dir = static_cast<NavDirType>((side+rotation)%NUM_DIRECTIONS);
                const auto back = OppositeDirection(dir);
                for (const auto& edge : *area->GetAdjacentList(dir))
                {
                    auto* adjacent = edge.area;
                    // Traverse back toward the survivor. A one-way drop out
                    // of their room does not prove a route into that room.
                    if (!adjacent || !adjacent->IsConnected(area,back) ||
                        std::any_of(nodes.begin(), nodes.begin()+used,
                            [adjacent](const auto& n){return n.area==adjacent;})) continue;
                    nodes[used++] = {adjacent, int(i), back};
                    if (used == nodes.size()) break;
                }
            }
        }
        return false;
    }
};

bool BossPresent(CCSOLMonsterPool& pool)
{
    if (pool.CategoryCount(2)) return true;
    for (size_t i=0; i<pool.Capacity; ++i)
    {
        const auto* mon = pool.At(i);
        if (mon && mon->Type() && mon->Type()->skill >= 1000 && pool.Borrowed(*mon)) return true;
    }
    return false;
}
}

void CSOLSpecialDirector::Update(CCSOLScenarioSession& session, csol::scenario::custom::Phase phase, int aliveCtCount)
{
    using namespace csol::scenario::custom;
    if (!CSOL_CustomFeatureEnabled(Feature::SpecialInfected) || aliveCtCount <= 0)
    {
        nextCheck = nextSpawn = 0;
        return;
    }
    const float now = gpGlobals->time;
    if (now < nextCheck) return;
    nextCheck = now + 1;
    auto& pool = session.Monsters();
    if (pool.Busy() || pool.At(pool.Scp682Slot) || BossPresent(pool)) { nextSpawn = 0; return; }
    CSOLScenarioSdkScope scope(CSOL_ScenarioOwnerRules(&session));
    Survey survey{session, session.Map().EntityAccess(), session.Map().RoundGeneration(), scope, {}};
    if (!survey.Current()) return;
    if (!nextSpawn)
    {
        const float seconds = RANDOM_FLOAT(90,150);
        if (survey.Current()) nextSpawn = now + seconds * (phase == Phase::Night ? .75f : phase == Phase::Dusk ? .9f : 1.f);
        return;
    }
    if (now < nextSpawn || !survey.Collect()) return;
    const int player = RANDOM_LONG(0,survey.count-1);
    if (!survey.Current() || player < 0 || player >= survey.count) return;
    const auto rotation = unsigned(RANDOM_LONG(0,3));
    if (!survey.Current()) return;
    const bool spawned = survey.Search(player,rotation);
    if (survey.Current()) nextSpawn = spawned ? 0 : now + 5;
}
