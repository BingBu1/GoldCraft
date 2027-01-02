// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/client/rooms/layout.hpp"
#include <cstdio>
#include <utility>

using namespace csol::client::roomsui::layout;
using namespace bing::rooms;

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr,"%d: %s\n",__LINE__,#expr); return 1; } } while (false)

int main() {
    // Brush seams and mouse hit tests must agree after fractional scaling.
    constexpr std::pair<int,int> sizes[]{
        {800,600},{1024,768},{1280,720},{1366,768},{1600,900},{1920,1080},
        {1920,1200},{2560,1080},{2560,1440},{3440,1440},{3840,2160}
    };
    for (auto [w,h]:sizes) {
        Canvas c;
        c.ResizeDesktop(w,h);
        for (int x=0;x<w;++x) {
            auto local=c.LocalX(x);
            CHECK(c.X(local)<=x && c.X(local+1)>x);
        }
        for (int y=0;y<h;++y) {
            auto local=c.LocalY(y);
            CHECK(c.Y(local)<=y && c.Y(local+1)>y);
        }
        for (Rect r:{Hub,Directory,Activity,Sheet,Gallery,Team,Options,Grid,PromptField,Dialog}) {
            CHECK(c.X(r.x)>=0 && c.X(r.Right())<=w && c.Y(r.y)>=0 && c.Y(r.Bottom())<=h);
            CHECK(r.Contains(c.LocalX(c.X(r.x)),c.LocalY(c.Y(r.y))));
            CHECK(r.Contains(c.LocalX(c.X(r.Right())-1),c.LocalY(c.Y(r.Bottom())-1)));
            CHECK(!r.Contains(c.LocalX(c.X(r.Right())),c.LocalY(c.Y(r.Bottom()))));
        }
        CHECK(std::abs(c.X(Sheet.x)+c.X(Sheet.Right())-w)<=2+c.Pixels(1));
    }
    // The original desktop uses a capped taskbar span and its own height
    // break. All child windows use that same desktop projection.
    for (auto [w,h]:sizes) {
        Canvas c;
        c.ResizeDesktop(w,h);
        auto projected=[&](Rect r) {
            const int x0=c.X(r.x),x1=c.X(r.Right()),y0=c.Y(r.y),y1=c.Y(r.Bottom());
            if (x0<0 || y0<0 || x1>w || y1>h || x0>=x1 || y0>=y1) return false;
            for (int x:{x0,x1-1}) for (int y:{y0,y1-1})
                if (!r.Contains(c.LocalX(x),c.LocalY(y))) return false;
            return !r.Contains(c.LocalX(x1),c.LocalY(y0)) && !r.Contains(c.LocalX(x0),c.LocalY(y1));
        };
        const Desktop home(c,false),list(c,true);
        CHECK(home.top==c.LocalY(0) && home.extension==0);
        CHECK(home.first+682==1280-home.barLeft && home.barLeft>=60 && home.barLeft<=128);
        for (int i=0;i<11;++i) {
            const auto button=home.Task(i);
            CHECK(button.w==62 && button.h==64 && projected(button));
            CHECK(button.x==list.Task(i).x && (!i || home.Task(i-1).Right()==button.x));
            CHECK(home.InventoryExit(button.x+30,home.top+52)==(i==0 || i==4));
            CHECK(!home.InventoryExit(button.x+30,home.top+53));
        }
        for (int i=0;i<4;++i) {
            const auto card=home.Card(i);
            CHECK(projected(card) && card.x==202+i*222 && card.y==home.lobby.y+38);
            CHECK(card.Bottom()<=home.lobby.Bottom() && card.y>=home.Task(0).Bottom());
            CHECK(!i || home.Card(i-1).Right()+12==card.x);
        }
        for (const Desktop& desk:{home,list}) {
            CHECK(desk.users.y>=desk.directory.Bottom() && desk.chat.y==desk.users.y);
            CHECK(desk.chat.x>=desk.users.Right() && desk.season.x>=desk.chat.Right());
            CHECK(desk.season.y==desk.chat.y+1 && desk.users.h>=230);
            CHECK(projected(desk.users) && projected(desk.chat));
            // The original right edge includes ten transparent pixels.
            CHECK(projected(desk.season.At(0,0,desk.season.w-10,desk.season.h)));
        }
        for (const Rect r:{Sheet,RoomName,Confirm,Cancel,Grid,Team,Options,Dialog,Gallery,AcceptMap,
                           Protect,Difficulty,Family(0),Family(1),Preview}) CHECK(projected(r));
        auto table=list.Table();
        const int rows=int(ListRows)+list.extension/27;
        CHECK(rows==(c.LocalY(h)-c.LocalY(0)>=1079?20:10));
        CHECK(projected(table) && table.h==300+list.extension);
        CHECK(table.Bottom()<=list.Command(0).y && 23+27*rows<=table.h);
        for (int i=0;i<rows;++i) CHECK(projected(table.At(0,23+i*27,table.w,27)));
        for (int i=0;i<5;++i) {
            auto r=list.Command(i);
            CHECK(projected(r) && r.Bottom()<=list.directory.Bottom());
            // Each three-slice has a 3px noninteractive edge on both sides.
            if (i) CHECK(r.x+3>=list.Command(i-1).Right()-3);
        }
        if (w==1280 && h==720) {
            CHECK(home.Task(4).x==786 && home.Task(4).y==home.top && home.Card(0).y==home.top+98);
            CHECK(list.Table().y==home.top+107 && list.Command(2).y==home.top+426 && home.users.y==home.top+487);
        }
    }
    for (int h:{1078,1079,1080}) {
        Canvas c;
        c.ResizeDesktop(1920,h);
        const Desktop list(c,true);
        CHECK(list.extension==(h>=1079?278:0));
        CHECK(c.Y(list.directory.y)==60 && c.Y(list.users.y)==(h>=1079?764:487));
        CHECK(c.Y(list.season.y)==c.Y(list.users.y)+1);
    }
    static_assert(Hub.w==1004 && Hub.h==413 && Table.w==945 && Table.h==300);
    static_assert(Sheet.w==359 && Sheet.h==526 && Preview.w==270 && Preview.h==131);
    static_assert(Gallery.w==932 && Gallery.h==510 && Grid.w==638 && Grid.h==432);
    EntranceFocus focus;
    CHECK(focus.index==0);
    for (int i=0;i<EntranceCount;++i) {
        auto r=Entrance(i);
        CHECK(r.w==210 && r.h==355 && r.x-Hub.x==64+222*i && r.y-Hub.y==38);
        focus.Point(r.x,r.Bottom()-1);
        CHECK(focus.index==i);
        focus.Step(true);
        CHECK(focus.index==(i+1)%EntranceCount);
        focus.Point(r.Right(),r.y);
        CHECK(focus.index==(i+1)%EntranceCount);
        focus.Step(false);
        CHECK(focus.index==i);
    }
    focus.Point(801,333);
    CHECK(focus.index==2);
    focus.Point(1155,455);
    CHECK(focus.index==2);
    constexpr int tickets[]{74,75,76,77,85,98,101,106,113,146,255,16074,16075,16076,16086,16079,16087,16080,60101,60102,
        60201,60202,60203,60204,60205,60206,60207,60208,117,60209};
    static_assert(std::size(tickets)==TicketCount);
    Scroll scroll;
    for (int i=0;i<TicketCount;++i) {
        auto index=BallotOrder[i];
        CHECK(Maps[index].ticket==tickets[i]);
        scroll.Reveal(index);
        Rect r=scroll.Card(i);
        CHECK(r.y>=Grid.y && r.Bottom()<=Grid.Bottom());
        CHECK(scroll.Hit(r.x,r.y)==int(index));
        CHECK(scroll.Hit(r.Right()-1,r.Bottom()-1)==int(index));
        CHECK(scroll.Hit(r.Right(),r.Bottom()-1)==-1);
    }
    CHECK(scroll.offset==Scroll::Max);
    CHECK(scroll.Thumb().Bottom()==Track.Bottom());
    auto gap=scroll.Card(TicketCount);
    CHECK(scroll.Hit(gap.x,gap.y)==-1);
    for (int value=0;value<=Scroll::Max;++value) {
        scroll.Set(value);
        auto box=scroll.Thumb();
        CHECK(box.y>=Track.y && box.Bottom()<=Track.Bottom());
        CHECK(scroll.Hit(box.x,box.y)==-1);
        CHECK(scroll.Hit(Grid.x,Grid.y-1)==-1);
        CHECK(scroll.Hit(Grid.x,Grid.Bottom())==-1);
        for (int i=0;i<TicketCount;++i) {
            auto r=scroll.Card(i);
            int y=std::max(Grid.y,r.y);
            if (y<r.Bottom() && y<Grid.Bottom()) CHECK(scroll.Hit(r.x,y)==int(BallotOrder[i]));
        }
    }
    scroll.Drag(Track.y-5,16);
    CHECK(scroll.offset==0);
    scroll.Drag(Track.Bottom()+20,16);
    CHECK(scroll.offset==Scroll::Max);
    scroll.MoveRows(-10000);
    CHECK(scroll.offset==0);
    scroll.MoveRows(10000);
    CHECK(scroll.offset==Scroll::Max);

    MapPicker picker;
    Grades grades{};
    grades.fill(6);
    for (const auto& c:csol::scenario::ChallengeMaps) {
        const auto i=BallotOrder[20+c.voteId-60201];
        CHECK(Maps[i].ticket==c.voteId && std::string_view(Maps[i].bsp)==c.bsp);
        CHECK(FixedGrade(i)==c.grade && SelectGrade(grades,i,1)==c.grade);
        for (unsigned n=0;n<=7;++n) {
            CHECK(ValidSelection(grades,0,i,n,0)==(n==c.grade));
            CHECK(ValidSelection(grades,~0u,i,n,1)==(n==1));
            CHECK(!ValidSelection(grades,0,i,n,1));
        }
        unsigned before=0,requested=1;
        picker.Open(before);
        picker.Select(i);
        grades[i]=c.grade-1;
        CHECK(!picker.Apply(grades,before,requested) && before==0 && requested==1);
        grades[i]=6;
        CHECK(picker.Apply(grades,before,requested) && before==i && requested==c.grade);
        const auto mask=ChallengeMask|(1u<<11);
        CHECK(ClassicTicket(i,mask)==i);
        picker.Open(11,mask);
        picker.Select(i);
        grades[i]=0; // modern table absent, the installed classic table remains playable
        CHECK(picker.Enabled(grades,i) && picker.Apply(grades,before,requested) && before==i && requested==1);
        CHECK(ValidSelection(grades,mask,i,requested,1) && !ValidSelection(grades,mask,i,c.grade,0));
        grades[i]=6;
        picker.Open(before);
        CHECK(picker.Apply(grades,before,requested) && before==i && requested==c.grade);
    }
    for (unsigned n=1;n<=6;++n) CHECK(ValidSelection(grades,0,BallotOrder.back(),n,0));
    CHECK(!ValidSelection(grades,~0u,28,1,1)); // Angra
    CHECK(ValidSelection(grades,~0u,BallotOrder.back(),1,1));
    CHECK(!ValidSelection(grades,~0u,BallotOrder.back(),7,0));
    unsigned classicCount=0;
    for (unsigned i=0;i<grades.size();++i)
        if (ValidSelection(grades,~0u,i,1,1)) ++classicCount;
    CHECK(classicCount==20);
    MapMask full{};
    for (unsigned i=0;i<grades.size();++i)
        if (ValidSelection(grades,~0u,i,1,1)) full|=1u<<i;
    picker.Open(11,full);
    CHECK(picker.scroll.count==20 && picker.scroll.Range()>0);
    for (int pos=0;pos<20;++pos) {
        const auto i=picker.scroll.order[pos];
        picker.Select(i);
        const auto r=picker.scroll.Card(pos);
        CHECK(picker.scroll.Hit(r.x+r.w/2,r.y+r.h/2)==int(i));
        CHECK(picker.Enabled(grades,i) && Available(full,i));
    }
    CHECK(Maps[picker.candidate].ticket==60209);
    picker.Cancel();
    grades.fill(5);
    unsigned map=BallotOrder.front(),grade=4;
    picker.Open(map);
    picker.Select(BallotOrder.back());
    picker.Cancel();
    CHECK(!picker.Apply(grades,map,grade) && map==BallotOrder.front() && grade==4);
    picker.Open(map);
    grades[BallotOrder[1]]=0;
    picker.Move(1,grades);
    CHECK(picker.candidate==BallotOrder[2]);
    picker.Move(3,grades);
    CHECK(picker.candidate==BallotOrder[5]);
    grades[picker.candidate]=0;
    CHECK(!picker.Apply(grades,map,grade) && picker.active && grade==4);
    grades[picker.candidate]=2;
    CHECK(picker.Apply(grades,map,grade) && !picker.active && map==BallotOrder[5] && grade==2);
    CHECK(!picker.Apply(grades,map,grade));

    const MapMask installed=(1u<<11)|(1u<<12)|(1u<<13)|(1u<<1);
    CHECK(ClassicTicket(0,installed)==13 && ClassicTicket(2,installed)==11);
    CHECK(ClassicTicket(3,installed)==12 && ClassicTicket(1,installed)==1);
    CHECK(ClassicTicket(1,0)==TicketCount);
    CHECK(Family(0).Right()<=Family(1).x && Family(1).Right()==GameMode.Right());
    picker.Open(11,installed);
    CHECK(picker.scroll.count==4 && picker.scroll.Range()==0);
    picker.scroll.Drag(Track.Bottom(),1);
    for (int pos=0;pos<4;++pos) {
        auto r=picker.scroll.Card(pos);
        const auto id=picker.scroll.Hit(r.x,r.y);
        CHECK(id==int(picker.scroll.order[pos]) && Available(installed,id));
    }
    picker.Move(1,grades);
    CHECK(picker.candidate==12 && picker.scroll.offset==0);
    picker.Select(0);
    CHECK(!picker.Apply(grades,map,grade));
    picker.Open(11);
    CHECK(picker.scroll.count==TicketCount && picker.scroll.Range()==Scroll::Max);
    picker.Cancel();

    constexpr std::wstring_view names[]{L"入门",L"普通",L"困难",L"噩梦",L"地狱",L"炼狱",L"炼狱Ⅰ"};
    for (unsigned n=1;n<=std::size(names);++n) CHECK(GradeName(n)==names[n-1]);
    for (unsigned n:{0u,8u,255u}) CHECK(std::wstring_view(GradeName(n))==L"—");

    Description challenge{};
    challenge[0]={L"本服自定义，固定第 6 档（炼狱）。"};
    challenge[1]={L"沿用生化魔方的 7 关随机路线。"};
    const auto legacy=ClassicDescription(challenge);
    CHECK(std::wstring_view(legacy[0].data())==L"本服自定义，经典难度。");
    CHECK(legacy[1]==challenge[1] && std::wstring_view(challenge[0].data()).find(L"第 6 档")!=std::wstring_view::npos);
    for (unsigned i=0;i<std::size(Maps);++i)
        CHECK((csol::client::challenge_text::Index(Maps[i].ticket)<csol::client::challenge_text::Count)==(FixedGrade(i)!=0));

    Description event{};
    event[0]={L"共 6 关，第 6 关挑战僵尸少女。"};
    event[2]={L"噩梦之末[歼灭]"};
    event[6]={L"难度:★★☆"};
    auto fits=[](const wchar_t* text){return std::wstring_view(text).size()<=12;};
    auto wrapped=WrapDescription(event,fits);
    CHECK(std::wstring_view(wrapped[0].data())==L"共 6 关，");
    CHECK(std::wstring_view(wrapped[1].data())==L"第 6 关挑战僵尸少女。");
    CHECK(!wrapped[2][0] && wrapped[3]==event[2] && wrapped[7]==event[6]);
    CHECK(WrapDescription(event,[](auto){return true;})==event);
    event[7]={L"末行"};
    CHECK(WrapDescription(event,fits)==event);

    Choices choices;
    for (unsigned lo=1;lo<=MaxMembers;++lo) {
        for (unsigned value=lo;value<=MaxMembers;++value) {
            choices.Show(Popup::Limit,lo,MaxMembers,value);
            auto box=choices.Bounds();
            CHECK(choices.first>=lo && choices.first+choices.Count()-1<=MaxMembers);
            CHECK(choices.Hit(box.x,box.y)==choices.first);
            CHECK(choices.Hit(box.x,box.Bottom()-1)==choices.first+choices.Count()-1);
            CHECK(!choices.Hit(box.Right(),box.y) && !choices.Hit(box.x,box.Bottom()));
            choices.Move(-50);
            CHECK(choices.cursor==lo && choices.first==lo);
            choices.Move(50);
            CHECK(choices.cursor==MaxMembers && choices.first+choices.Count()-1==MaxMembers);
            choices.Close();
        }
    }
    choices.Show(Popup::Grade,1,0,1);
    CHECK(!choices.Open());
    choices.Show(Popup::Grade,1,7,5);
    CHECK(choices.Open() && choices.cursor==5 && choices.Hit(Difficulty.x,Difficulty.y-1)==7);
    auto list=choices.Bounds();
    choices.Point(list.x,list.y+2*Choices::Row);
    CHECK(choices.cursor==3);
    choices.Move(1);
    choices.Point(list.Right(),list.y);
    CHECK(choices.cursor==4);
    choices.Show(Popup::Grade,1,7,6);
    CHECK(!choices.Open());

    View v;
    v.capacity=4;
    CHECK(!QuickRoom(v) && !CanCreate(v));
    v.grades=grades;
    CHECK(CanCreate(v));
    v.count=v.capacity;
    for (unsigned i=0;i<v.count;++i) {
        auto& room=v.list[i];
        room.id=i+1;room.count=1;room.limit=3;room.phase=Phase::Waiting;
    }
    v.list[0].locked=1;
    v.list[1].limit=1;
    v.list[2].phase=Phase::Starting;
    v.list[3].phase=Phase::Playing;
    CHECK(!CanCreate(v) && QuickRoom(v)==&v.list[3]);
    CHECK(CanJoin(v.list[0]) && !HasFreeSeat(v.list[0]));
    CHECK(!CanJoin(v.list[1]) && !CanJoin(v.list[2]));
    v.list[2].phase=Phase::Waiting;
    CHECK(QuickRoom(v)==&v.list[2]);
    v.list[2].locked=v.list[3].locked=1;
    CHECK(!QuickRoom(v));
    v.current.id=5;v.count=MaxMembers;
    CHECK(!QuickRoom(v) && !CanCreate(v));
    std::printf("Lobby passed: %zu resolutions, %d tickets, %d scroll positions, room and map selection.\n",
                std::size(sizes),TicketCount,Scroll::Max+1);
}
