// SPDX-License-Identifier: GPL-3.0-or-later
#include "fixture.hpp"
#include "../../native/csol/server/scenario/core/scenario_performance.h"
namespace navigation_test
{
void SearchCases()
{
    using R=CSOLNavSearchResult;
    {
        using namespace csol::scenario::perf;
        Graph graph;
        for (int i=0;i<42;++i) graph.Flat(i*60.f,0);
        for (unsigned i=1;i<graph.areas.size();++i) Connect(graph.areas[i-1],graph.areas[i],EAST,false);
        auto* start=graph.areas.front();
        auto* goal=graph.areas.back();
        CCSOLScenarioNavWorld world;
        Require(world.InitializeRoutes(graph.areas) && world.PrepareSharedRoutes(),"reverse index installed");
        for (auto* target:graph.areas)
        {
            Check(world.CanWalkTo(start,target,*target->GetCenter()),"outbound walking links reach goal");
            Check(world.CanWalkTo(goal,target,*target->GetCenter())==(goal==target),"directed reach columns wrap without stale bits");
        }
        const CSOLNavBlockedEdge block{start->GetID(),graph.areas[1]->GetID()};
        Check(!world.CanWalkTo(start,goal,*goal->GetCenter(),{&block,1}) &&
            world.CanWalkTo(start,goal,*goal->GetCenter()),"temporary block bypasses shared reachability");
        CNavArea* closest{};
        for (unsigned i=1;i<graph.areas.size();++i)
        {
            auto* target=graph.areas[i];
            for (int pass=0;pass<4;++pass)
            {
                const Vector destination=*target->GetCenter()+Vector(pass,3,1);
                Reset(true);
                const auto result=world.FindRoute(start,target,destination,false,{},closest);
                const auto expanded=measurements.counters[std::size_t(Counter::SearchExpanded)];
                Reset(false);
                Check(result==R::Reached && closest==target && target->GetParent()==graph.areas[i-1] &&
                    target->GetCostSoFar()==3600.f*i,"shared goal produces exact parent and forward cost");
                Check(pass<2 ? expanded>0 : expanded==0,"repeated unique path bypasses A* after promotion");
            }
        }
        Check(world.FindRoute(start,goal,*goal->GetCenter(),false,{},closest,true,{&block,1})==R::Partial &&
            closest==start,"blocked pursuit ignores a hot distance field");
        Check(world.FindRoute(start,nullptr,*goal->GetCenter(),false,{},closest)==R::Partial &&
            closest==goal,"missing goal still resolves closest via full search");
        world.Reset();
        Check(!world.CanWalkTo(start,goal,*goal->GetCenter()) && !world.PrepareSharedRoutes(),
            "reset invalidates all shared fields");
    }
    {
        Graph graph;
        auto* start=graph.Flat(0,0);
        auto* north=graph.Flat(60,-10);
        auto* east=graph.Flat(60,10);
        auto* goal=graph.Flat(120,0);
        auto* deadEnd=graph.Flat(-1,0);
        Connect(start,east,EAST); Connect(start,north,NORTH); Connect(north,goal,EAST); Connect(east,goal,EAST);
        Connect(start,deadEnd,WEST,false);
        CCSOLScenarioNavWorld world;
        Require(world.InitializeRoutes(graph.areas) && world.PrepareSharedRoutes(),"ambiguous diamond prepared");
        const CSOLNavBlockedEdge closures[]{{north->GetID(),goal->GetID()},
            {goal->GetID(),east->GetID()},{east->GetID(),goal->GetID()}};
        const auto firstTwo = std::span(closures).first(2);
        Check(world.CanWalkTo(start,goal,*goal->GetCenter()),"warm unblocked diamond");
        Check(world.CanWalkTo(start,goal,*goal->GetCenter(),firstTwo),"reverse block still allows east exit");
        Check(!world.CanWalkTo(start,goal,*goal->GetCenter(),closures),"both incoming routes blocked");
        Check(world.CanWalkTo(goal,start,*start->GetCenter(),std::span(closures).first(1)),
            "directed closure does not block return");
        Check(world.CanWalkTo(start,start,*goal->GetCenter(),closures),"zero hop ignores closures");
        Check(world.CanWalkTo(start,goal,*goal->GetCenter()),"temporary closures leave shared column intact");
        CNavArea* closest{};
        for (int i=0;i<5;++i)
        {
            using namespace csol::scenario::perf;
            Reset(true);
            Check(world.FindRoute(start,goal,*goal->GetCenter(),false,{},closest)==R::Reached &&
                goal->GetParent()==north,"ambiguous reverse field preserves the original forward tie order");
            Check(measurements.counters[std::size_t(Counter::SearchExpanded)]==(i<2 ? 5 : 4),
                "upper bound eliminates only the unreachable spur and keeps both tied branches");
            Reset(false);
        }
        Check(world.FindRoute(start,deadEnd,*deadEnd->GetCenter(),false,{},closest)==R::Reached &&
            closest==deadEnd,"bounds do not leak to the next query");
    }
    for (bool rounded : {false, true})
    {
        Graph graph;
        const float step=rounded ? 1.0f : 5.0f;
        auto* start=graph.Flat(0,0);
        auto* via=graph.Flat(step,0);
        auto* reduced=graph.Flat(2*step,0);
        auto* tied=graph.Flat(step,step);
        auto* goal=graph.Flat(step,0);
        Connect(start,via,NORTH,false);
        Connect(start,reduced,EAST,false);
        Connect(start,tied,SOUTH,false);
        Connect(via,reduced,EAST,false);
        Connect(reduced,goal,WEST,false);
        Connect(tied,goal,NORTH,false);
        const Vector destination=rounded ? Vector(134217728,0,0) : *goal->GetCenter();
        CCSOLScenarioNavWorld world;
        Require(world.InitializeRoutes(graph.areas) && world.HasRouteIndex(),"static search graph indexed");
        CNavArea* closest{};
        auto* expected=rounded ? reduced : tied;
        Check(CSOL_FindScenarioRoute(start,goal,destination,false,{},closest)==R::Reached &&
            goal->GetParent()==expected,"SDK tie order after decreasing an open node");
        Check(world.FindRoute(start,goal,destination,false,{},closest)==R::Reached &&
            goal->GetParent()==expected && reduced->GetParent()==via,
            "decrease goes behind ties unless total rounds to the previous value");
        const CSOLNavBlockedEdge block{expected->GetID(),goal->GetID()};
        Check(world.FindRoute(start,goal,destination,false,{},closest,false,{&block,1})==R::Reached &&
            goal->GetParent()==(rounded ? tied : reduced),"live excluded edge changes just this query");
        Check(world.FindRoute(start,goal,destination,false,{},closest)==R::Reached &&
            goal->GetParent()==expected,"next search forgets blocked edge and queue state");
        world.Reset();
        Check(!world.HasRouteIndex() && world.FindRoute(start,goal,destination,false,{},closest)==R::Failed &&
            !closest,"reset releases index and rejects stale requests");
    }
    {
        Graph graph;
        auto* low=graph.Flat(0,0);
        auto* top=graph.Flat(0,0,100);
        CCSOLScenarioNavWorld world;
        Require(world.InitializeRoutes(graph.areas) && world.HasRouteIndex(),"indexed before ladder binding");
        auto ladder=Ladder(low,top);
        low->AddLadderUp(&ladder);
        top->AddLadderDown(&ladder);
        std::array<const CNavLadder*,1> restricted{&ladder};
        CNavArea* closest{};
        Require(world.PrepareSharedRoutes(),"prepare after binding ladders");
        Check(!world.CanWalkTo(low,top,*top->GetCenter()),"reverse walking cannot climb ladders");
        for (int pass=0;pass<4;++pass)
            Check(world.FindRoute(low,top,*top->GetCenter(),true,restricted,closest)==R::Reached &&
                top->GetParentHow()==GO_LADDER_UP,"hot ladder path still observes SDK traversal");
        Check(world.FindRoute(low,top,*top->GetCenter(),false,restricted,closest)==R::Partial &&
            closest==low,"late ladder observes climber gate");
        Check(world.FindRoute(low,top,*top->GetCenter(),true,restricted,closest)==R::Reached &&
            top->GetParentHow()==GO_LADDER_UP,"late ladder available for climber");
        Check(world.FindRoute(top,low,*low->GetCenter(),false,{},closest,false)==R::Partial &&
            closest==top,"walking mode excludes indexed ladder");
        Check(world.FindRoute(top,low,*low->GetCenter(),false,{},closest)==R::Reached &&
            low->GetParentHow()==GO_LADDER_DOWN,"late descending ladder retained");
        auto* extra=graph.Flat(0,0,200);
        Require(world.InitializeRoutes(std::span(graph.areas).first(2)),"unfreeze before ladder change");
        ladder.m_topForwardArea=extra;
        Check(!world.PrepareSharedRoutes(),"external ladder endpoint disables shared search");
        Check(world.FindRoute(low,extra,*extra->GetCenter(),true,{},closest)==R::Reached &&
            closest==extra && extra->GetParent()==low,"ladder leaving indexed graph uses SDK fallback");
    }
    {
        Graph graph; auto* a=graph.Flat(0,0); auto* b=graph.Flat(60,0); auto* goal=graph.Flat(120,0);
        Connect(a,goal,EAST); Connect(a,b,NORTH); Connect(b,goal,EAST);
        CNavArea* closest{};
        Check(CSOL_FindScenarioRoute(a,goal,*goal->GetCenter(),false,{},closest)==R::Reached,"connected goal reached");
        Check(closest==goal && goal->GetParent()==b && b->GetParent()==a,"squared edge cost prefers two short edges");
        Check(goal->GetCostSoFar()==7200 && a->GetParent()==nullptr,"exact squared path cost and root parent");
        Check(goal->GetParentHow()==GO_EAST,"real SDK stores traversal direction");
        Check(CSOL_FindScenarioRoute(a,a,*a->GetCenter(),false,{},closest)==R::Reached && closest==a,"same area search");
        Check(CSOL_FindScenarioRoute(nullptr,goal,*goal->GetCenter(),false,{},closest)==R::Failed && !closest,"null start fails");
        const float nan=std::numeric_limits<float>::quiet_NaN();
        Check(CSOL_FindScenarioRoute(a,goal,Vector(nan,0,0),false,{},closest)==R::Failed && !closest,"invalid destination fails");
    }
    {
        Graph graph; auto* a=graph.Flat(0,0); auto* north=graph.Flat(60,-10); auto* east=graph.Flat(60,10); auto* goal=graph.Flat(120,0);
        Connect(a,east,EAST); Connect(a,north,NORTH); Connect(north,goal,EAST); Connect(east,goal,EAST);
        CNavArea* closest{};
        Check(CSOL_FindScenarioRoute(a,goal,*goal->GetCenter(),false,{},closest)==R::Reached,"equal routes reached");
        Check(goal->GetParent()==north && goal->GetCostSoFar()==7400,"N before E and equal cost preserves first parent");
    }
    {
        Graph graph; auto* a=graph.Flat(0,0); auto* expensive=graph.Flat(100,0); auto* via=graph.Flat(40,0); auto* goal=graph.Flat(140,0);
        Connect(a,expensive,NORTH); Connect(a,via,EAST); Connect(via,expensive,EAST); Connect(expensive,goal,EAST);
        CNavArea* closest{};
        Check(CSOL_FindScenarioRoute(a,goal,*goal->GetCenter(),false,{},closest)==R::Reached,"open-list reduction reaches goal");
        Check(expensive->GetParent()==via && goal->GetCostSoFar()==6800,"real SDK updates open entry to cheaper predecessor");
    }
    {
        Graph graph; auto* a=graph.Flat(0,0); auto* b=graph.Flat(50,0); auto* close=graph.Flat(100,0); auto* goal=graph.Flat(300,0);
        Connect(a,b,EAST); Connect(b,close,EAST); CNavArea* closest{};
        Check(CSOL_FindScenarioRoute(a,goal,*goal->GetCenter(),false,{},closest)==R::Partial && closest==close,"disconnected goal returns reachable closest");
        Check(close->GetParent()==b && b->GetParent()==a && !goal->GetParent(),"partial route contains no fabricated edge");
        Check(CSOL_FindScenarioRoute(a,nullptr,Vector(300,0,0),false,{},closest)==R::Partial && closest==close,"absent goal retains closest search");
    }
    {
        Graph graph; auto* bottom=graph.Flat(0,0); auto* forward=graph.Flat(0,0,100); auto* left=graph.Flat(-40,0,100);
        auto* right=graph.Flat(40,0,100); auto* behind=graph.Flat(0,-40,100); auto* second=graph.Flat(0,0,200);
        auto dangling=Ladder(bottom,second,true), first=Ladder(bottom,forward), later=Ladder(bottom,second);
        first.m_topLeftArea=left; first.m_topRightArea=right; first.m_topBehindArea=behind;
        bottom->AddLadderUp(&dangling); bottom->AddLadderUp(&first); bottom->AddLadderUp(&later);
        std::array<const CNavLadder*,1> restricted{&first}; CNavArea* closest{};
        for(auto* exit:{forward,left,right})
        {
            Check(CSOL_FindScenarioRoute(bottom,exit,*exit->GetCenter(),true,restricted,closest)==R::Reached && closest==exit,"first non-dangling ladder F/L/R reachable");
            Check(exit->GetParent()==bottom && exit->GetParentHow()==GO_LADDER_UP,"up traversal stored by actual SDK");
        }
        Check(CSOL_FindScenarioRoute(bottom,forward,*forward->GetCenter(),false,restricted,closest)==R::Partial && closest==bottom,"climber-only first consumes cursor for nonclimber");
        Check(CSOL_FindScenarioRoute(bottom,second,*second->GetCenter(),true,{},closest)==R::Partial && closest==forward,"later up ladder not consumed");
        Check(CSOL_FindScenarioRoute(bottom,behind,*behind->GetCenter(),true,{},closest)==R::Partial && closest!=behind,"behind is not an ascending exit");
        forward->AddLadderDown(&dangling);
        Check(CSOL_FindScenarioRoute(forward,bottom,*bottom->GetCenter(),false,{},closest)==R::Reached,"down ignores dangling marker");
        std::array<const CNavLadder*,1> downRestricted{&dangling};
        Check(CSOL_FindScenarioRoute(forward,bottom,*bottom->GetCenter(),false,downRestricted,closest)==R::Partial,"down honors climber-only restriction");
    }
    {
        Graph graph; auto* a=graph.Flat(0,0); auto* b=graph.Flat(100,0);
        a->AddLadderUp(nullptr); CNavArea* closest{};
        Check(CSOL_FindScenarioRoute(a,b,*b->GetCenter(),false,{},closest)==R::Failed && !closest,"null ladder fails without stale closest");
        Check(CNavArea::IsOpenListEmpty(),"invalid ladder clears search list");
    }
    {
        Graph graph; auto* a=graph.Flat(0,0); auto* invalid=graph.Flat(std::numeric_limits<float>::infinity(),0); auto* goal=graph.Flat(100,0);
        Connect(a,invalid,EAST,false); CNavArea* closest{};
        Check(CSOL_FindScenarioRoute(a,goal,*goal->GetCenter(),false,{},closest)==R::Failed && !closest && CNavArea::IsOpenListEmpty(),"invalid adjacent center cancels search");
    }
}
}
