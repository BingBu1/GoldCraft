// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "../../native/csol/server/scenario/special/siren_terrain.h"
#include "../../native/csol/server/scenario/special/director.h"
#include <cstdio>

namespace
{
using namespace csol::siren;
mplane_t planes[5]{}, brushPlanes[6]{};
dclipnode_t nodes[5]{}, brushNodes[6]{};
hull_t world{}, brush{};
edict_t ents[2]{};
bool brushActive{}, clipOnly{};
float grade;
int failures;
struct Guard { bool Current() const { return true; } };

void Plane(mplane_t& p, int axis, float dist)
{
    p.normal[axis] = 1;
    p.dist = dist;
}
void Landscape(float slope)
{
    grade = slope;
    const auto norm = Vector(-slope,0,1).Normalize();
    norm.CopyToArray(planes[3].normal);
    planes[4].dist = 128*slope;
}
void Brush(float x0, float x1, float y0, float y1, float z0, float z1)
{
    const Vector lo(x0,y0,z0), hi(x1,y1,z1);
    for (int a = 0; a < 3; ++a)
    {
        const int n = 2*a;
        Plane(brushPlanes[n],a,lo[a]);
        Plane(brushPlanes[n+1],a,hi[a]);
        brushNodes[n] = {n,{short(n+1),CONTENTS_EMPTY}};
        brushNodes[n+1] = {n+1,{CONTENTS_EMPTY,short(a==2 ? CONTENTS_SOLID : n+2)}};
    }
    brush.clipnodes=brushNodes;
    brush.planes=brushPlanes;
    brush.lastclipnode=5;
    ents[1].v.solid=SOLID_BSP;
    ents[1].v.modelindex=1;
    ents[1].v.absmin=lo;
    ents[1].v.absmax=hi;
    brushActive=true;
}
float Floor(float x) { return std::clamp(x,0.f,128.f)*grade; }
void Check(bool pass, const char* what)
{
    std::printf("%s %s\n",pass ? "PASS" : "FAIL",what);
    if (!pass) ++failures;
}
}
const Vector g_vecZero{};
bool g_bAllowedCSBot=false;
class IRehldsServerData {};
CSOLBrushScene CSOL_ScenarioBrushScene(IRehldsServerData&)
{
    return {&world,ents,brushActive ? 2 : 1};
}
const hull_t* CSOL_ScenarioSolidHull(IRehldsServerData&,int) { return &brush; }
void UTIL_TraceLine(const Vector& a,const Vector& b,IGNORE_MONSTERS,edict_t*,TraceResult* tr)
{
    *tr={};
    tr->vecEndPos=b;
    tr->flFraction=1;
    const float ground=Floor(a.x);
    if (a.z < ground) { tr->fStartSolid=1; return; }
    if (b.z >= ground) return;
    tr->flFraction=(a.z-ground)/(a.z-b.z);
    tr->vecEndPos=a+(b-a)*tr->flFraction;
    tr->vecPlaneNormal=(a.x > 0 && a.x < 128) ? Vector(planes[3].normal) : Vector(0,0,1);
    tr->pHit=ents;
}
void UTIL_TraceHull(const Vector& a,const Vector& b,IGNORE_MONSTERS,int,edict_t*,TraceResult* tr)
{
    *tr={};
    const bool blocked=clipOnly || a.z-18 < Floor(a.x+16) || b.z-18 < Floor(b.x+16);
    tr->flFraction=blocked ? 0 : 1;
    tr->fStartSolid=a.z-18 < Floor(a.x+16);
    tr->pHit=blocked ? ents : nullptr;
}
int main()
{
    Plane(planes[0],0,0); Plane(planes[1],0,128); Plane(planes[2],2,0); Plane(planes[4],2,0);
    nodes[0]={0,{1,2}};nodes[1]={1,{4,3}};
    for (int i=2;i<5;++i) nodes[i]={i,{CONTENTS_EMPTY,CONTENTS_SOLID}};
    world.clipnodes=nodes;world.planes=planes;world.lastclipnode=4;ents[0].v.solid=SOLID_BSP;
    IRehldsServerData server;
    ModelData model{};
    model.hullMin={-57,-57,0};model.hullMax={57,57,422.75f};model.standMax.z=457.44f;
    model.collision=&server;
    Guard guard;
    Terrain t{guard,nullptr,model};
    for (float rise : {.27f,.50f,.85f})
    {
        Landscape(rise);
        for (float yaw : {0.f,45.f,90.f})
        {
            const Vector f=Facing(yaw);
            Vector at(-80,0,1);
            int walked=0,low=0;
            for (int i=0;i<80;++i)
            {
                Vector next=at+Vector(4,0,0);
                if (!t.Footing(next) || !t.Step(at,next)) break;
                low+=t.Passage(next,f)!=Clearance::Open;
                at=next; ++walked;
            }
            std::printf("grade=%.2f yaw=%.0f x=%.1f z=%.1f blockedOrLow=%d ",rise,yaw,at.x,at.z,low);
            Check(walked==80 && low==0 && std::abs(at.z-(128*rise+1))<.1f,"walk from floor to crest upright");
        }
    }
    Landscape(0);
    const Vector f=Facing(0), at(250,0,1);
    Brush(235,270,-96,96,110,126); Check(t.Passage(at,f)==Clearance::LowCeiling,"solid beam over low passage");
    Brush(235,270,42,96,110,126); Check(t.Passage(at,f)==Clearance::SideBlocked,"side overhang outside the foot path");
    Brush(235,270,-96,96,-12,600); Check(t.Passage(at,f)==Clearance::SideBlocked,"full solid wall");
    brushActive=false;
    clipOnly=true;
    const Vector from(190,0,1), to(305,0,1);
    Check(t.Duck(from,to) && t.Step(from,to) && t.Duck(at,at), "ignore player clip on steps, sweeps and placement");
    Brush(235,270,-96,96,-12,600);
    Check(!t.Duck(from,to) && !t.Duck(at,at), "real brush behind clip still blocks");
    ents[1].v.flags=FL_MONSTERCLIP;
    Check(t.Duck(from,to) && t.Passage(at,f,true)==Clearance::Open, "monster clip is not a physical wall");
    ents[1].v.flags=0;
    ents[1].v.solid=SOLID_TRIGGER;
    Check(t.Duck(from,to), "non-solid trigger behind clip");
    for (int solid : {SOLID_BBOX,SOLID_SLIDEBOX})
    {
        auto& actor=ents[1].v;
        actor.solid=solid;
        actor.movetype=MOVETYPE_WALK;
        actor.origin=at;
        actor.mins=Vector(-16,-16,0);
        actor.maxs=Vector(16,16,72);
        actor.absmin=at+actor.mins;
        actor.absmax=at+actor.maxs;
        Check(!t.Duck(from,to) && !t.Duck(at,at), "solid entity behind clip blocks feet");
        Check(t.Duck(from,to,false), "path planning ignores transient crowds");
        Terrain self{guard,ents+1,model};
        Check(self.Duck(from,to), "continuing actor ignores its own body");
        actor.movetype=MOVETYPE_PUSHSTEP;
        Check(!t.Duck(from,to,false), "movable map solid remains a path obstacle");
        actor.movetype=MOVETYPE_WALK;
        actor.origin.z+=125;
        actor.absmin=actor.origin+actor.mins;
        actor.absmax=actor.origin+actor.maxs;
        Check(t.Duck(at,at) && t.Passage(at,f,true)==Clearance::SideBlocked,
            "spawn never overlaps an actor above the feet");
        Check(t.Passage(at,f)==Clearance::Open, "an actor cannot force a low-ceiling pose while walking");
    }
    clipOnly=brushActive=false;
    Vector unsupported(-100,0,54);
    Check(!t.Footing(unsupported),"no floating step above a drop");
    Landscape(1.5f);
    Vector steep(60,0,91);
    Check(!t.Footing(steep),"unwalkable steep face");
    for (float duration : {120.f,180.f})
    {
        CSOLSpecialDirector director{};
        director.BeginRound(false);
        director.ActiveFrame(20);
        director.nextSiren=320;
        director.nextSpawn=120;
        director.ActiveFrame(20+duration);
        director.BeginRound(true);
        Check(director.resumeSiren==300-duration && !director.nextSiren && !director.nextSpawn,
            "only unused siren cooldown carries across survival rounds");
        director.ActiveFrame(500);
        director.ActiveFrame(515);
        Check(director.nextSiren==800-duration && director.resumeSiren<0, "freeze excluded and remainder applied once");
        if (duration==120)
        {
            director.ActiveFrame(620);
            director.BeginRound(true);
            director.ActiveFrame(720);
            Check(director.nextSiren==780, "third short round reaches the longest daytime cooldown");
        }
        director.warningEnds=director.nextSiren+=2.5f;
        director.warningRotation=3;
        director.warningFeet={1,2,3};
        director.warningStanding=true;
        director.ActiveFrame(director.warningEnds-1);
        director.BeginRound(true);
        Check(!director.warningEnds && !director.warningRotation && !director.warningStanding &&
            director.warningFeet==std::array<float,3>{}, "never reuse a previous warning or brush position");
        director.ActiveFrame(1000);
        Check(director.nextSiren==1000, "expired warning requires fresh site and full warning");
        director.nextSiren=1200;
        director.BeginRound(false);
        director.ActiveFrame(1300);
        Check(!director.nextSiren && director.resumeSiren<0, "map, replay and non-survival begin with fresh clocks");
    }
    return failures!=0;
}
