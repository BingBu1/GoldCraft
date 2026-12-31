// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../../rooms/protocol.hpp"
#include "../scenario/core/challenge_text.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>

namespace csol::client::roomsui::layout {
struct Rect {
    int x,y,w,h;
    constexpr int Right() const { return x+w; }
    constexpr int Bottom() const { return y+h; }
    constexpr bool Contains(int px,int py) const {
        return px>=x && py>=y && px<Right() && py<Bottom();
    }
    constexpr Rect At(int dx,int dy,int width,int height) const {return {x+dx,y+dy,width,height};}
};

// Host adaptation. Keep the original dialog coordinates even on a 4:3 display.
// Project shared edges once, so adjacent nine-slices cannot leave a pixel seam.
struct Canvas {
    int width{},height{},left{},top{};
    int pixels{1},units{1};
    int Pixels(int n) const {
        return n<0?-((-n*pixels+units/2)/units):(n*pixels+units/2)/units;
    }
    int X(int x) const {return left+Pixels(x);}
    int Y(int y) const {return top+Pixels(y);}
    int Local(int value) const {
        // Greatest unit whose rounded left edge is at or before this pixel.
        return value<0?-((-value*units-units/2+pixels-1)/pixels):
            ((value+1)*units-units/2-1)/pixels;
    }
    int LocalX(int x) const {return Local(x-left);}
    int LocalY(int y) const {return Local(y-top);}
    void ResizeDesktop(int w,int h) {
        width=w;height=h;
        units=std::clamp(h,768,1080);
        pixels=h;
        if (w*units<1024*h) {units=1024;pixels=w;}
        pixels=std::max(1,pixels);
        left=(w-Pixels(1280))/2;
        top=(h-Pixels(720))/2;
    }
};

inline constexpr Rect Hub{138,90,1004,413};
inline constexpr Rect Directory=Hub;
inline constexpr Rect Activity{138,513,1004,166};
inline constexpr Rect Entrance(unsigned index) {return Hub.At(64+222*int(index),38,210,355);}
inline constexpr int EntranceCount=4;
struct EntranceFocus {
    int index{};
    void Point(int x,int y) {
        for (int i=0;i<EntranceCount;++i)
            if (Entrance(i).Contains(x,y)) {index=i;return;}
    }
    void Step(bool forward) {
        index=(index+(forward?1:EntranceCount-1))%EntranceCount;
    }
};
// The taskbar, match container and its child have different origins. Share
// the same projection for input and painting, including the narrow gesture
// regions at either end of the eleven 62-pixel slots.
struct Desktop {
    int top{},barLeft{},first{},shift{},extension{};
    Rect lobby{},directory{},users{},chat{},season{};
    explicit Desktop(const Canvas& c,bool list) {
        top=c.LocalY(0);
        const int wide=c.LocalX(c.width)-c.LocalX(0);
        const int tall=c.LocalY(c.height)-top;
        barLeft=(1280-std::clamp(wide,1024,1160))/2;
        first=1280-barLeft-682;
        extension=list && tall>=1079?278:0;
        // No advertising webview. Collapse the absent strip on the home
        // screen and keep the two sections together on a tall desktop.
        const int inset=list?0:std::max(0,(tall-768)/2);
        const int y=top+60+inset;
        shift=y-Hub.y;
        lobby={134,y,1021,424};
        directory={134,y,1021,424+extension};
        const int bottom=y+427+(extension?277:0);
        const int height=std::min(264,top+tall-bottom-3);
        users={134,bottom,292,height};
        chat={428,bottom,508,height};
        season={937,bottom+1,218,height-2};
    }
    Rect Task(int i) const {return {first+62*i,top,62,64};}
    bool InventoryExit(int x,int y) const {
        return y<top+53 && (Task(0).Contains(x,y) || Task(4).Contains(x,y));
    }
    Rect Card(unsigned i) const {return Entrance(i).At(0,shift,210,355);}
    Rect Table() const {return directory.At(39,47,945,300+extension);}
    Rect Command(unsigned index) const {
        constexpr int left[]{37,487,607,727,847};
        return directory.At(left[index],366+extension,124,32);
    }
};
inline constexpr Rect Table=Directory.At(39,47,945,300);
inline constexpr Rect Sheet{461,97,359,526};
inline constexpr Rect RoomName=Sheet.At(108,92,197,23);
inline constexpr Rect GameMode=Sheet.At(147,121,158,23);
inline constexpr Rect Family(unsigned classic) {return GameMode.At(int(classic)*80,0,78,GameMode.h);}
inline constexpr Rect MapName=Sheet.At(147,151,158,23);
inline constexpr Rect Preview=Sheet.At(38,191,270,131);
inline constexpr Rect Capacity=Sheet.At(147,325,158,23);
inline constexpr Rect Difficulty=Sheet.At(147,355,158,23);
inline constexpr Rect Protect=Sheet.At(44,390,98,23);
inline constexpr Rect Secret=Sheet.At(147,390,158,23);
inline constexpr Rect Confirm=Sheet.At(41,447,122,32);
inline constexpr Rect Cancel=Sheet.At(187,447,122,32);
inline constexpr Rect Gallery{174,105,932,510};
inline constexpr Rect Grid=Gallery.At(53,19,638,432);
inline constexpr Rect Details=Gallery.At(698,19,206,432);
inline constexpr Rect DetailImage=Gallery.At(701,65,200,97);
inline constexpr Rect AcceptMap=Gallery.At(715,352,172,41);
inline constexpr Rect CancelMap=Gallery.At(715,394,172,41);
inline constexpr Rect Track=Grid.At(623,0,14,431);
inline constexpr Rect Dialog{449,234,382,252};
inline constexpr Rect PromptField=Dialog.At(36,108,310,29);
inline constexpr Rect Options{138,108,282,495};
inline constexpr Rect Team{428,108,714,495};
inline constexpr unsigned ListRows=10,TeamRows=16;
inline constexpr int Columns=3,StepX=210,StepY=147,CardWidth=200,CardHeight=134;
inline constexpr int TicketCount=int(std::size(bing::rooms::Maps));

// The ballot includes intentional blank lines. Reflow only overlong lines
// into free rows, keeping the mission objective above the confirmation row.
using DescriptionLine=std::array<wchar_t,48>;
using Description=std::array<DescriptionLine,8>;
inline Description ClassicDescription(Description source) {
    constexpr auto heading=challenge_text::ClassicIntro;
    static_assert(heading.size()<DescriptionLine{}.size());
    source.front().fill(0);
    std::copy(heading.begin(),heading.end(),source.front().begin());
    return source;
}
inline constexpr int DetailsTextY=DetailImage.Bottom()+46;
inline constexpr int DetailsStep=18;
static_assert(DetailsTextY+7*DetailsStep+9<AcceptMap.y);

template<class Fits> Description WrapDescription(const Description& source,Fits fits) {
    Description result{};
    auto count=source.size();
    while (count && !source[count-1][0]) --count;
    std::size_t row=0;
    for (std::size_t i=0;i<count;++i) {
        const auto& original=source[i];
        std::wstring_view line(original.data());
        auto& left=result[row++];
        left=original;
        if (line.empty() || row+count-i>result.size() || fits(left.data())) continue;
        // These short, pinned descriptions need at most one more line. A
        // comma between the stage count and objective is a natural break.
        auto split=[&](std::size_t at) {
            if (!at || at>=line.size() || (line[at]>=0xdc00 && line[at]<=0xdfff) ||
                std::wstring_view(L"。，：、！?？）]】").find(line[at])!=line.npos) return false;
            auto rest=line.substr(at);
            while (!rest.empty() && rest.front()==L' ') rest.remove_prefix(1);
            if (rest.empty() || !fits(rest.data())) return false;
            left[at]=0;
            if (!fits(left.data())) {left[at]=line[at];return false;}
            std::copy(rest.begin(),rest.end(),result[row++].begin());
            return true;
        };
        const auto comma=line.find(L'，');
        if (comma!=line.npos && split(comma+1)) continue;
        for (auto at=line.size()-1;at>0;--at) if (split(at)) break;
    }
    return result;
}

// The network catalog has its own stable order. The ballot uses ticket IDs.
inline constexpr auto BallotOrder=[] {
    std::array<unsigned,TicketCount> order{};
    for(unsigned i=0;i<order.size();++i) order[i]=i;
    // The first season uses ascending original IDs. Subsequent releases append
    // survival, difficulty and event variants in publication order.
    std::sort(order.begin(),order.begin()+11,[](unsigned a,unsigned b) {
        return bing::rooms::Maps[a].ticket<bing::rooms::Maps[b].ticket;
    });
    return order;
}();

// Choose the corresponding full-length ticket when entering classic. Never
// substitute a short or event map just because it shares the same BSP.
constexpr unsigned ClassicTicket(unsigned map,bing::rooms::MapMask installed) {
    using namespace bing::rooms;
    if (Available(installed,map)) return map;
    if (map<std::size(Maps)) {
        for (unsigned i:BallotOrder)
            if (Available(installed,i) && std::string_view(Maps[i].bsp)==Maps[map].bsp) return i;
    }
    for (unsigned i:BallotOrder) if (Available(installed,i)) return i;
    return TicketCount;
}

struct Scroll {
    int offset{},count{TicketCount};
    std::array<unsigned,TicketCount> order{BallotOrder};
    void Catalog(bing::rooms::MapMask mask) {
        count=0;
        for (auto i:BallotOrder) if (!mask || bing::rooms::Available(mask,i)) order[count++]=i;
        offset=0;
    }
    int Range() const {return std::max(0,((count-1)/Columns)*StepY+CardHeight-Grid.h);}
    static constexpr int Max=((TicketCount-1)/Columns)*StepY+CardHeight-Grid.h;
    static_assert(Max>0);
    void Set(int value) {offset=std::clamp(value,0,Range());}
    void MoveRows(int rows) { Set(offset+std::clamp(rows,-TicketCount,TicketCount)*StepY); }
    Rect Thumb() const {
        const int limit=Range();
        if (!limit) return Track;
        const int h=std::max(24,Track.h*Grid.h/(Grid.h+limit));
        return Track.At(0,offset*(Track.h-h)/limit,Track.w,h);
    }
    void Drag(int pointerY,int grip) {
        const int range=Track.h-Thumb().h;
        if (!range) return;
        const int y=std::clamp(pointerY-Track.y-grip,0,range);
        Set((y*Range()+range/2)/range);
    }
    Rect Card(int pos) const {
        return Grid.At(pos%Columns*StepX,pos/Columns*StepY-offset,CardWidth,CardHeight);
    }
    void Reveal(unsigned map) {
        auto it=std::find(order.begin(),order.begin()+count,map);
        if (it==order.begin()+count) return;
        auto box=Card(int(it-order.begin()));
        if (box.y<Grid.y) Set(offset+box.y-Grid.y);
        if (box.Bottom()>Grid.Bottom()) Set(offset+box.Bottom()-Grid.Bottom());
    }
    int Hit(int x,int y) const {
        if (!Grid.Contains(x,y) || Track.Contains(x,y)) return -1;
        int col=(x-Grid.x)/StepX;
        int row=(y-Grid.y+offset)/StepY;
        int index=row*Columns+col;
        if (col>=Columns || index>=count || !Card(index).Contains(x,y)) return -1;
        return int(order[index]);
    }
};

// Keep tentative choices out of the form until the player confirms. The map
// protocol index is not the visible column, especially for event variants.
struct MapPicker {
    Scroll scroll;
    bool active{};
    unsigned candidate{};
    bing::rooms::MapMask classicMaps{};
    bool Enabled(const bing::rooms::Grades& grades,unsigned index) const {
        return index<grades.size() && (classicMaps ? bing::rooms::Available(classicMaps,index) : grades[index]!=0);
    }
    void Open(unsigned initial,bing::rooms::MapMask mask=0) {
        active=true;
        classicMaps=mask;
        scroll.Catalog(mask);
        Select(initial);
    }
    void Select(unsigned index) {
        candidate=index;
        scroll.Reveal(index);
    }
    void Move(int step,const bing::rooms::Grades& grades) {
        const auto& order=scroll.order;
        auto i=std::find(order.begin(),order.begin()+scroll.count,candidate);
        if (i==order.begin()+scroll.count || !step) return;
        int delta=std::clamp(step,-TicketCount,TicketCount);
        int pos=std::clamp(int(i-order.begin())+delta,0,scroll.count-1);
        for (;pos>=0 && pos<scroll.count;pos+=step>0?1:-1) {
            if (Enabled(grades,order[pos])) {Select(order[pos]);break;}
        }
    }
    bool Apply(const bing::rooms::Grades& grades,unsigned& map,unsigned& grade) {
        if (!active || !Enabled(grades,candidate) ||
            std::find(scroll.order.begin(),scroll.order.begin()+scroll.count,candidate)==scroll.order.begin()+scroll.count)
            return false;
        const auto next=classicMaps ? 1u : bing::rooms::SelectGrade(grades,candidate,grade);
        if (!bing::rooms::ValidSelection(grades,classicMaps,candidate,next,classicMaps!=0)) return false;
        map=candidate;
        grade=next;
        active=false;
        return true;
    }
    void Cancel() {active=false;}
};

// Same one-based values as the scenario difficulty ballot. The server
// supplies the available range independently for every map.
inline constexpr const wchar_t* GradeName(unsigned grade) {
    constexpr const wchar_t* names[]{L"—",L"入门",L"普通",L"困难",L"噩梦",L"地狱",L"炼狱",L"炼狱Ⅰ"};
    return grade<std::size(names)?names[grade]:names[0];
}

enum class Popup { Closed, Limit, Grade };
struct Choices {
    Popup type{Popup::Closed};
    unsigned lo{},hi{},first{},cursor{};
    static constexpr unsigned Visible=8;
    static constexpr int Row=23;
    void Close() {type=Popup::Closed;}
    bool Open() const {return type!=Popup::Closed;}
    unsigned Count() const {return std::min(hi-lo+1,Visible);}
    void Show(Popup which,unsigned start,unsigned end,unsigned value) {
        if (end<start || type==which) {Close();return;}
        type=which;lo=start;hi=end;
        cursor=std::clamp(value,lo,hi);
        first=std::clamp(std::max(cursor,Visible/2)-Visible/2,lo,hi-Count()+1);
    }
    Rect Bounds() const {
        auto box=type==Popup::Grade?Difficulty:Capacity;
        int h=int(Count())*Row;
        return {box.x,box.y-h,box.w,h};
    }
    void Move(int change) {
        cursor=unsigned(std::clamp(int(cursor)+change,int(lo),int(hi)));
        if (cursor<first) first=cursor;
        if (cursor>=first+Count()) first=cursor-Count()+1;
    }
    void Point(int x,int y) {
        if (const auto n=Hit(x,y)) cursor=n;
    }
    unsigned Hit(int x,int y) const {
        auto box=Bounds();
        return Open() && box.Contains(x,y)?first+unsigned((y-box.y)/Row):0;
    }
};

constexpr bool CanJoin(const bing::rooms::Listing& room) {
    return room.id && room.count<room.limit &&
        (room.phase==bing::rooms::Phase::Waiting || room.phase==bing::rooms::Phase::Playing);
}
constexpr bool HasFreeSeat(const bing::rooms::Listing& room) {
    return CanJoin(room) && !room.locked;
}
constexpr const bing::rooms::Listing* QuickRoom(const bing::rooms::View& view) {
    if (view.current.id) return nullptr;
    const bing::rooms::Listing* playing=nullptr;
    for (unsigned i=0;i<view.count;++i) {
        const auto& room=view.list[i];
        if (!HasFreeSeat(room)) continue;
        if (room.phase==bing::rooms::Phase::Waiting) return &room;
        if (!playing) playing=&room;
    }
    return playing;
}
constexpr bool CanCreate(const bing::rooms::View& view) {
    return !view.current.id && view.count<view.capacity &&
        std::any_of(view.grades.begin(),view.grades.end(),[](auto x){return x!=0;});
}
} // namespace csol::client::roomsui::layout
