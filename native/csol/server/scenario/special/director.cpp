// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "director.h"
#include "raid.h"
#include "../core/scenario_runtime.h"
#include "../core/scenario_playerclip.h"
#include "scp682.h"
#include "siren_head.h"
#include "siren_terrain.h"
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
struct Profile
{
    CSOLSpecialKind kind;
    float minimum, maximum, cooldownLow, cooldownHigh;
};
constexpr float SpecialMinimum = 450;
constexpr std::array Profiles{
    Profile{CSOLSpecialKind::Scp682,SpecialMinimum,1100,90,150},
    Profile{CSOLSpecialKind::SirenHead,800,1800,180,300}
};
struct Site { Vector feet; bool standing{}; };

struct Survey
{
    CCSOLScenarioSession& session;
    const std::shared_ptr<const CSOLScenarioEntityAccess> access;
    const std::uint64_t round;
    const CSOLScenarioSdkScope& scope;
    const Profile& profile;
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

    bool Hidden(const Vector& feet, float top, float minimum) const
    {
        for (int i=0; i<count; ++i)
        {
            const auto& viewer = views[i];
            if ((feet-viewer.feet).LengthSquared() < minimum*minimum) return false;
            for (float height : {top*.5f, top})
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
        if (profile.kind == CSOLSpecialKind::SirenHead)
        {
            const auto* model = csol::siren::CurrentModel(access);
            if (!model) return false;
            return csol::siren::Terrain{*this, nullptr, *model}.Duck(from + Vector(0,0,1), to + Vector(0,0,1), false);
        }
        constexpr int layers = 2;
        for (int layer = 0; layer < layers; ++layer)
        {
            TraceResult tr{};
            const float z = layer == 0 ? 19.f : 39.f;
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
            // Thin NAV subdivisions are not walls. The siren sweeps its
            // actual foot volume along both legs and through the portal.
            if (profile.kind != CSOLSpecialKind::SirenHead && width < 18.f) return false;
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
        const char* classname = CSOLSpecialClassnames[static_cast<size_t>(profile.kind)];
        auto* ed = CREATE_NAMED_ENTITY(MAKE_STRING(classname));
        if (!Current() || !ed || ed->free) return false;
        const EHANDLE entity(ed);
        ed->v.origin = at + Vector(0,0,1);
        ed->v.angles = Vector(0,UTIL_VecToYaw(toward-at),0);
        const int result = DispatchSpawn(ed);
        if (!Current()) return false;
        auto* monster = session.Monsters().At(CCSOLMonsterPool::SpecialSlot(profile.kind));
        return result >= 0 && monster && entity.Get<CBaseEntity>() == monster &&
            session.Monsters().Borrowed(*monster) && monster->pev->takedamage != DAMAGE_NO;
    }

    bool SirenSite(const csol::siren::ModelData& model, const Vector& pos, const Vector& anchor,
        Site& result, const Site* required, float minimum) const
    {
        csol::siren::Terrain terrain{*this,nullptr,model};
        const Vector f = csol::siren::Facing(UTIL_VecToYaw(anchor-pos));
        Vector feet = pos;
        if (!Current() || !terrain.Footing(feet) || !terrain.Duck(feet,feet)) return false;
        const auto passage = terrain.Passage(feet,f,true);
        const bool standing = passage == csol::siren::Clearance::Open;
        const float top = standing ? model.standMax.z : model.crouchTop;
        if (!Current() || passage == csol::siren::Clearance::SideBlocked ||
            (required && required->standing != standing) || !Hidden(feet,top,minimum) || !Current()) return false;
        result = {pos,standing};
        return true;
    }

    bool Search(int player, unsigned rotation, Site& result, const Site* required = nullptr, const Vector* reserved = nullptr) const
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
        bool fallback = false;
        const auto* model = profile.kind == CSOLSpecialKind::SirenHead ? csol::siren::CurrentModel(access) : nullptr;
        if (profile.kind == CSOLSpecialKind::SirenHead && !model) return false;
        for (size_t i=0; i<used && Current(); ++i)
        {
            const auto* area = nodes[i].area;
            const Vector pos = *area->GetCenter();
            const float distance = (pos-anchor).LengthSquared();
            if (distance >= profile.minimum*profile.minimum && distance <= profile.maximum*profile.maximum &&
                (!required || (required->feet-pos).LengthSquared() < 4) &&
                (!reserved || (pos-*reserved).LengthSquared()>=256*256) && Hidden(pos,56,profile.minimum))
            {
                if (!Current()) return false;
                if (!model)
                {
                    if (Reachable(nodes,int(i),anchor))
                    {
                        if (reserved) { result={pos,false}; return true; }
                        if (Spawn(pos,anchor)) return true;
                    }
                }
                else
                {
                    Site found{};
                    if (SirenSite(*model,pos,anchor,found,required,profile.minimum) && Reachable(nodes,int(i),anchor))
                    {
                        result = found;
                        if (required || found.standing) return true;
                        fallback = true;
                    }
                }
                if (++traces >= 12 || !Current()) break;
            }
            if (!Current() || distance > profile.maximum*profile.maximum) continue;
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
        if (fallback) return Current();
        if (reserved && !model && Current())
        {
            // Single-area survival arenas have no neighbour centres to reserve.
            const auto& bounds=*start->GetExtent();
            for (int i=0;i<4 && Current();++i)
            {
                Vector pos((i&1) ? bounds.hi.x-60 : bounds.lo.x+60,
                           (i&2) ? bounds.hi.y-60 : bounds.lo.y+60,0);
                pos.z=start->GetZ(&pos);
                if ((pos-*reserved).LengthSquared()<256*256 || (pos-anchor).LengthSquared()>profile.maximum*profile.maximum ||
                    nav->World().AreaAt(pos+Vector(0,0,4))!=start || !Hidden(pos,56,profile.minimum) ||
                    !Current() || !ClearLeg(pos,anchor)) continue;
                result={pos,false};
                return true;
            }
        }
        if (!model || !Current() || !session.Map().Tables() ||
            session.Map().Tables()->scenarioType != 0) return false;

        // A single broad floor can cover most of a survival arena. Its
        // centre is near the survivors even when a distant corner is safe.
        const auto& bounds = *start->GetExtent();
        const float radius = std::hypot(std::max(-model->hullMin.x,model->hullMax.x),
                                        std::max(-model->hullMin.y,model->hullMax.y));
        const float dx = (bounds.hi.x-bounds.lo.x)*.5f-radius, dy = (bounds.hi.y-bounds.lo.y)*.5f-radius;
        if (dx <= 0 || dy <= 0) return false;
        // A central survivor can be nearer than 800 to every usable corner
        // (zs_trap). Bound that distance by the inset half-diagonal without
        // ever placing a warning inside the shared special spawn exclusion.
        const Vector center = *start->GetCenter();
        for (float inset : {0.f,radius})
        {
            // Elevated solid ledges can occupy the outer shoulder space.
            if (dx <= inset || dy <= inset || !Current()) return false;
            const float x = dx-inset, y = dy-inset;
            const float minimum = std::clamp(std::hypot(x,y),SpecialMinimum,profile.minimum);
            float best = -1;
            for (unsigned i=0; i<4 && Current(); ++i)
            {
                const auto corner = (i+rotation)%4;
                Vector pos = center + Vector((corner&1) ? x : -x,(corner&2) ? y : -y,0);
                pos.z = start->GetZ(&pos);
                const float distance = (pos-anchor).LengthSquared();
                if (distance <= best || distance > profile.maximum*profile.maximum ||
                    (required && (required->feet-pos).LengthSquared() >= 4) ||
                    (reserved && (pos-*reserved).LengthSquared()<256*256) ||
                    !Hidden(pos,56,minimum) || !Current()) continue;
                Site found{};
                if (SirenSite(*model,pos,anchor,found,required,minimum) && ClearLeg(pos,anchor))
                {
                    best = distance;
                    result = found;
                }
            }
            if (best >= 0) return Current();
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

// The ritual uses the same brush, hull and return-route checks as the
// roaming director. Reserve both positions before attaching the first AI.
bool csol::raid::SpawnPair(CCSOLScenarioSession& session)
{
    auto& pool=session.Monsters();
    if (!CSOL_CustomFeatureEnabled(scenario::custom::Feature::SpecialInfected) ||
        !CSOL_SirenHeadReady() || !CSOL_Scp682Ready() || pool.Busy() || BossPresent(pool)) return false;
    const auto reptile=pool.SpecialSlot(CSOLSpecialKind::Scp682);
    const auto siren=pool.SpecialSlot(CSOLSpecialKind::SirenHead);
    auto* oldSmall=pool.At(reptile);
    auto* oldBig=pool.At(siren);
    const auto living=[&](CCSOLScenarioMonster* monster)
    {
        return monster && pool.Borrowed(*monster) && monster->pev->health>0 &&
            monster->pev->deadflag==DEAD_NO && monster->pev->takedamage!=DAMAGE_NO;
    };
    if ((oldSmall && !living(oldSmall)) || (oldBig && !living(oldBig))) return false;
    if (oldSmall && oldBig) return true;
    CSOLScenarioSdkScope scope(CSOL_ScenarioOwnerRules(&session));
    const auto access=session.Map().EntityAccess();
    const auto round=session.Map().RoundGeneration();
    Survey big{session,access,round,scope,Profiles[1],{}};
    Survey small{session,access,round,scope,Profiles[0],{}};
    if (!big.Collect() || !small.Collect()) return false;
    ::Site a{},b{};
    if (oldSmall || oldBig)
    {
        // A roaming special can fulfil one side of the contract.
        auto* existing=oldSmall ? oldSmall : oldBig;
        const auto slot=existing->Slot();
        const auto lease=pool.Lease(*existing);
        const auto avoid=existing->pev->origin;
        auto& missing=oldSmall ? big : small;
        const auto created=oldSmall ? siren : reptile;
        for (int i=0;i<std::min(4,missing.count) && missing.Current();++i)
        {
            if (!missing.Search(i,i,a,nullptr,&avoid) || !missing.Current()) continue;
            if ((a.feet-avoid).LengthSquared()<256*256 || !living(pool.ResolveLease(slot,lease,true))) continue;
            if (!missing.Spawn(a.feet,missing.views[i].feet) || !missing.Current()) return false;
            if (living(pool.ResolveLease(slot,lease,true))) return true;
            if (auto* orphan=pool.At(created)) pool.Free(*orphan);
            return false;
        }
        return false;
    }
    for (int i=0; i<std::min(4,big.count) && big.Current(); ++i)
    {
        const int j=i%small.count;
        if (!big.Search(i,i,a) || !small.Search(j,i+2,b,nullptr,&a.feet) || !big.Current()) continue;
        if (!big.Spawn(a.feet,big.views[i].feet) || !big.Current()) return false;
        auto* first=pool.At(siren);
        if (!first) return false;
        const auto lease=pool.Lease(*first);
        const bool spawned=small.Spawn(b.feet,small.views[j].feet);
        if (!big.Current()) return false;
        if (spawned && pool.ResolveLease(siren,lease,true)) return true;
        if (auto* left=pool.ResolveLease(siren,lease,true)) pool.Free(*left);
        if (spawned && big.Current())
            if (auto* other=pool.At(reptile)) pool.Free(*other);
        return false;
    }
    return false;
}

bool csol::raid::Site(CCSOLScenarioSession& session,Vector& at,float height,bool defense)
{
    auto nav=session.ScenarioNavigation();
    if (!nav || !nav->World().Ready()) return false;
    CSOLScenarioSdkScope scope(CSOL_ScenarioOwnerRules(&session));
    Survey view{session,session.Map().EntityAccess(),session.Map().RoundGeneration(),scope,Profiles[0],{}};
    if (!view.Collect()) return false;
    const auto runtime=CSOL_ScenarioRuntimeForAccess(view.access.get());
    CCSOLScenarioPlayerClips::WalkClips clips;
    if (!runtime || !view.Current() ||
        (runtime->playerClips && !runtime->playerClips->GetWalkClips(clips))) return false;
    // Search outwards from the team, preferring visible through routes on
    // pursuit maps and intersections close to several defenders on survival.
    const int start=RANDOM_LONG(0,view.count-1);
    if (!view.Current() || start<0 || start>=view.count) return false;
    float best=-1e8f;
    int traces=0;
    for (int n=0; n<std::min(view.count,4) && traces<24; ++n)
    {
        const auto& anchor=view.views[(start+n)%view.count];
        auto* first=nav->World().AreaAt(anchor.feet+Vector(0,0,4));
        if (!first || !view.Current()) continue;
        std::array<CNavArea*,48> seen{};
        seen[0]=first;
        int used=1;
        const auto offer=[&](Vector p,int links)
        {
            const Vector delta=p-anchor.feet;
            const float distance=delta.Length();
            if (!(distance>=100 && distance<=600) || std::abs(delta.z)>72 || traces>=24) return;
            float score=std::min(links,4)*42.f-std::abs(distance-(defense ? 190.f : 325.f));
            if (!defense) score+=DotProduct(anchor.facing,delta)*.55f;
            for (int j=0; j<view.count; ++j)
            {
                const float square=(view.views[j].feet-p).LengthSquared();
                if (square<90*90) return;
                if (defense && square<400*400) score+=18;
            }
            if (score<=best || !OpenSite(p)) return;
            ++traces;
            TraceResult hit{};
            UTIL_TraceLine(p+Vector(0,0,28),p-Vector(0,0,34),ignore_monsters,nullptr,&hit);
            if (!view.Current() || hit.fAllSolid || hit.fStartSolid || hit.flFraction>=1 ||
                hit.vecPlaneNormal.z<.85f || (hit.pHit && hit.pHit!=ENT(0))) return;
            p=hit.vecEndPos+Vector(0,0,1);
            const auto middle=p+Vector(0,0,36);
            UTIL_TraceLine(anchor.eye,middle,ignore_monsters,dont_ignore_glass,nullptr,&hit);
            if (!view.Current() || hit.fStartSolid || hit.flFraction<1) return;
            for (const auto& offset : {Vector(8,8,0),Vector(-8,8,0),Vector(8,-8,0),Vector(-8,-8,0)})
            {
                const auto from=middle+offset;
                UTIL_TraceHull(from,from+Vector(0,0,std::max(0.f,height-72)),dont_ignore_monsters,
                               human_hull,nullptr,&hit);
                if (!view.Current() || hit.fStartSolid || hit.fAllSolid || hit.flFraction<1) return;
            }
            for (std::size_t j=0; j<clips.count; ++j)
            {
                auto* brush=clips.entities[j].Get();
                if (!brush) return;
                UTIL_TraceModel(middle,middle,human_hull,brush,&hit);
                if (!view.Current() || hit.fStartSolid || hit.fAllSolid || hit.flFraction<1) return;
            }
            at=p;
            best=score;
        };
        for (int i=0; i<used && view.Current() && traces<24; ++i)
        {
            const auto* area=seen[i];
            int links=0;
            for (int side=0; side<NUM_DIRECTIONS; ++side)
            {
                const auto dir=static_cast<NavDirType>(side);
                for (const auto& edge : *area->GetAdjacentList(dir))
                {
                    auto* next=edge.area;
                    if (!next || !next->IsConnected(area,OppositeDirection(dir))) continue;
                    ++links;
                    if (used<int(seen.size()) && std::find(seen.begin(),seen.begin()+used,next)==seen.begin()+used)
                        seen[used++]=next;
                }
            }
            if (i && !defense && links<2) continue;
            offer(*area->GetCenter(),links);
            if (!view.Current()) return false;
            if (i) continue;
            // The area centre can be under the team in a single-room arena.
            for (int j=0; j<8 && view.Current(); ++j)
            {
                const float angle=j*.785398163f;
                auto p=anchor.feet+Vector(std::cos(angle),std::sin(angle),0)*(defense ? 170.f : 220.f);
                p.z=area->GetZ(&p);
                if (nav->World().AreaAt(p+Vector(0,0,4))==first) offer(p,links);
            }
        }
    }
    return best>-1e8f && view.Current();
}

void CSOLSpecialDirector::Update(CCSOLScenarioSession& session, csol::scenario::custom::Phase phase, int aliveCtCount)
{
    using namespace csol::scenario::custom;
    if (!CSOL_CustomFeatureEnabled(Feature::SpecialInfected) || aliveCtCount <= 0)
    {
        *this = {};
        return;
    }
    const float now = gpGlobals->time;
    ActiveFrame(now);
    if (now < nextCheck) return;
    nextCheck = now + 1;
    auto& pool = session.Monsters();
    if (pool.Busy()) return;
    if (BossPresent(pool))
    {
        nextSpawn = nextSiren = warningEnds = 0;
        return;
    }
    CSOLScenarioSdkScope scope(CSOL_ScenarioOwnerRules(&session));
    for (const auto& profile : Profiles)
    {
        const bool siren = profile.kind == CSOLSpecialKind::SirenHead;
        float& deadline = siren ? nextSiren : nextSpawn;
        Survey survey{session, session.Map().EntityAccess(), session.Map().RoundGeneration(), scope, profile, {}};
        if (!survey.Current()) return;
        if (pool.At(pool.SpecialSlot(profile.kind)) || !(siren ? CSOL_SirenHeadReady() : CSOL_Scp682Ready()))
        {
            deadline = 0;
            if (siren) warningEnds = 0;
            continue;
        }
        if (!deadline)
        {
            const float seconds = RANDOM_FLOAT(profile.cooldownLow,profile.cooldownHigh);
            if (!survey.Current()) return;
            const float scale = phase == Phase::Night ? (siren ? .65f : .75f) :
                phase == Phase::Dusk ? (siren ? .8f : .9f) : 1.f;
            deadline = now + seconds*scale;
            continue;
        }
        if (now < deadline)
        {
            if (siren && warningEnds) nextCheck = std::min(nextCheck,warningEnds);
            continue;
        }
        if (!survey.Collect()) continue;
        const unsigned rotation = siren && warningEnds ? warningRotation : unsigned(RANDOM_LONG(0,3));
        if (!survey.Current()) return;
        const int player = RANDOM_LONG(0,survey.count-1);
        if (!survey.Current() || player < 0 || player >= survey.count) return;
        Site found{};
        if (siren && warningEnds)
        {
            if (now < warningEnds) { nextCheck = std::min(nextCheck,warningEnds); continue; }
            const Site reserved{Vector(warningFeet.data()),warningStanding};
            warningEnds = 0;
            bool spawned = false;
            for (int n = 0; n < survey.count && !spawned; ++n)
            {
                const int viewer = (player+n) % survey.count;
                if (survey.Search(viewer,rotation,found,&reserved))
                    spawned = survey.Spawn(found.feet,survey.views[viewer].feet);
                if (!survey.Current()) return;
            }
            deadline = spawned ? 0 : now+5;
            continue;
        }
        const bool selected = survey.Search(player,rotation,found);
        if (!survey.Current()) return;
        if (!selected) { deadline = now+5; continue; }
        if (!siren) { deadline = 0; continue; }
        warningFeet = {found.feet.x,found.feet.y,found.feet.z};
        warningStanding = found.standing;
        warningRotation = rotation;
        warningEnds = now + 2.5f;
        deadline = warningEnds;
        // A positional warning can be heard before the entity exists. At its
        // deadline Search repeats LOS, current door/hull clearance and route.
        UTIL_EmitAmbientSound(ENT(0),found.feet+Vector(0,0,36),"siren_head/flinch.wav",1,.35f,0,82);
        if (!survey.Current()) return;
    }
}
