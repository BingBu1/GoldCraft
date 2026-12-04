// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "../../native/csol/server/scenario/special/siren_terrain.h"
#include <cstdio>

namespace
{
using namespace csol::siren;
mplane_t planes[5]{}, brushPlanes[6]{};
dclipnode_t nodes[5]{}, brushNodes[6]{};
hull_t world{}, brush{};
edict_t ents[2]{};
bool brushActive{};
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
    const bool blocked=a.z-18 < Floor(a.x+16) || b.z-18 < Floor(b.x+16);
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
    Vector unsupported(-100,0,54);
    Check(!t.Footing(unsupported),"no floating step above a drop");
    Landscape(1.5f);
    Vector steep(60,0,91);
    Check(!t.Footing(steep),"unwalkable steep face");
    return failures!=0;
}
