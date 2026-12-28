// SPDX-License-Identifier: GPL-3.0-or-later
#include "client/crosshair.hpp"
#include "client/crosshair_options.hpp"
#include "scenario/bosses/damage_meter.hpp"
#include "scenario/custom/phase_snapshot.hpp"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <string_view>
#include <type_traits>

namespace
{
int checks;
void Require(bool value, int line)
{
    ++checks;
    if (value) return;
    std::fprintf(stderr, "check failed at line %d\n", line);
    std::exit(1);
}
#define CHECK(...) Require((__VA_ARGS__), __LINE__)

void TestPacket()
{
    using namespace csol::damage_meter;
    Entry result;
    std::array<unsigned char, 10> packet{76, 6, 0, 32, 0x78, 0x56, 0x34, 0x12, 8, 0};
    auto parse = [&](unsigned n=9) { return Decode(std::as_bytes(std::span(packet).first(n)), result); };
    CHECK(parse()==Result::Accepted && result==Entry{6,32,0x12345678,8});
    CHECK(parse(0)==Result::Unrelated);
    for (unsigned i=1; i<=10; ++i) if (i!=9) CHECK(parse(i)==Result::Malformed);
    for (unsigned op=0; op<=255; ++op)
    {
        packet[0]=static_cast<unsigned char>(op);
        CHECK(parse()==(op==76 ? Result::Accepted : Result::Unrelated));
    }
    packet[0]=76;
    for (int i : {1,2,3,7,8})
    {
        const auto old=packet[i];
        packet[i]=255;
        CHECK(parse()==Result::Malformed && result==Entry{6,32,0x12345678,8});
        packet[i]=old;
    }
    packet[3]=0;
    packet[7]=packet[8]=255;
    CHECK(parse()==Result::Accepted && result.player==0);
    wchar_t value[32]{};
    CHECK(Format(value,{2,7,0,0})>0 && std::wstring_view(value)==L"0.0K(0%)");
    CHECK(Format(value,{1,7,17203,37})>0 && std::wstring_view(value)==L"1720.3K(37%)");
    CHECK(Format(value,{0,7,10000,100})>0 && std::wstring_view(value)==L"1000.0K(100%)");
}

void TestBoard()
{
    using namespace csol::damage_meter;
    static_assert(std::is_trivially_copyable_v<Board>);
    for (int h : {480,600,720,768,900,1080,1200,1440,1600,2160,2880})
    for (int w : {640,800,1024,1280,1366,1600,1920,2560,3440,3840,5120})
    {
        if (w<h) continue;
        const auto p=csol::scenario::custom::PhaseLayout(w,h);
        const int left=PhaseLeft(w,p.x,p.y,p.width,p.height,p.padding);
        CHECK(left>=0 && left+p.width<=w);
        if (p.y+p.height>Top && p.y<Top+195)
            CHECK(left+p.width+p.padding<=w-Width);
        else CHECK(left==p.x);
    }
    Board table;
    table.Clock(3,6,0);
    table.Apply({5,4,600,4},7);
    CHECK(!table.received && !table.Visible(3,7));
    table.Apply({0,1,5555,47},7);
    table.Apply({1,2,2800,23},7);
    table.Apply({2,3,1134,9},7);
    table.Apply({6,7,500,4},7);
    CHECK(table.Visible(3,7) && !table.Visible(3,2) && !table.Visible(3,0));
    CHECK(table.Bar(0)==120 && table.Bar(1)==58 && table.Bar(2)==22 && table.Bar(3)==10);
    CHECK(!table.Visible(4,7) && table.Bar(4)==0);
    for (int i=0;i!=3;++i)
    {
        const auto row=table.rows[i];
        table.Apply({i,7,7200,55},7);
        CHECK(table.Visible(i,7) && !table.Visible(3,7));
        table.Apply(row,7);
        table.Apply({8,7,510,4},7);
        table.Apply({9,10,400,3},7);
        CHECK(table.Visible(3,7) && table.rows[3]==Entry{8,7,510,4});
        table.Apply({i,0,-1,255},7);
        CHECK(!table.Visible(i,7) && table.Bar(i)==0);
        table.Apply(row,7);
    }
    table.Clock(3,6,82.5f);
    table.Clock(0,0,0);
    table.Clock(10,9,0);
    table.Clock(4,6,std::numeric_limits<float>::quiet_NaN());
    CHECK(table.received && table.Visible(3,7));
    table.Clock(4,6,5);
    CHECK(!table.received && table.Bar(0)==0 && !table.Visible(3,7));
    table.Apply({1,7,44,2},7);
    CHECK(table.Bar(1)==0);
    table.Clock(4,6,0);
    CHECK(!table.received);
    for (int lead=1;lead<=100;++lead)
    {
        table.Apply({0,1,1000,lead},7);
        for (int p=0;p<=100;++p)
        {
            table.Apply({2,3,1,p},7);
            const auto px = static_cast<int>((float(p)/lead)*120.f);
            CHECK(table.Bar(2)==(px>120 ? 120 : px));
        }
    }
}

using Rect = std::array<int,8>;
std::array<Rect,1024> marks;
int used;
void Draw(int x,int y,int w,int h,int r,int g,int b,int a)
{
    CHECK(used<int(marks.size()));
    marks[used++]={x,y,w,h,r,g,b,a};
}

void TestShapes()
{
    using namespace csol::crosshair;
    using namespace csol::client::aim_options;
    CHECK(SizeCommand("small\nanything")==nullptr && SizeCommand("0;")==nullptr);
    CHECK(SizeCommand("")==nullptr && SizeCommand("4")==nullptr && SizeCommand("3.5")==nullptr);
    CHECK(std::string_view(SizeCommand("medium"))=="cl_crosshair_size medium\n");
    CHECK(std::string_view(SizeCommand("3"))=="cl_crosshair_size 3\n");
    CHECK(Size("3")==3 && Size("small")==1 && Size("auto")==0 && Size("")==0);
    CHECK(Type(5)==0 && Type(-1)==0 && Type(std::numeric_limits<float>::quiet_NaN())==0);
    CHECK(Type(3.9f)==3 && Palette(18,80,56)==0);
    CHECK(VirtualWidth("auto",640)==1024 && VirtualWidth("auto",641)==800);
    CHECK(VirtualWidth("auto",1023)==800 && VirtualWidth("auto",1024)==640);
    for (const auto width : {640,800,1024,1280,1366,1920,2560,3840})
    for (int size=0;size<4;++size)
    for (int color=0;color<5;++color)
    for (int type=0;type<5;++type)
    for (const bool alpha : {false,true})
    {
        const auto& c=Colors[color];
        CHECK(Size(Settings[size])==size && Palette(c.r,c.g,c.b)==color);
        const int virt=VirtualWidth(Settings[size],width);
        const Style style{64,64,virt,type,c.r,c.g,c.b,alpha};
        used=0;
        Preview(style,width,Draw);
        const int len=9*width/virt, gap=5*width/virt;
        for (int i=0;i<used;++i)
            CHECK(marks[i][4]==c.r && marks[i][5]==c.g && marks[i][6]==c.b && marks[i][7]==255);
        int pos=0;
        if (type==2 || type==3)
        {
            const double radius=gap+len/2+.5;
            const int limit=int(std::sqrt(.5)*radius+.5);
            for (int i=0;i<=limit;++i)
            {
                const int j=int(std::sqrt(radius*radius-i*i));
                for (const bool swap : {false,true})
                for (const auto sx : {1,-1})
                for (const auto sy : {1,-1})
                    CHECK(marks[pos++]==Rect{32+sx*(swap?j:i),32+sy*(swap?i:j),1,1,c.r,c.g,c.b,255});
            }
        }
        const Rect dot{31,31,3,3,c.r,c.g,c.b,255};
        if (type==3) CHECK(marks[pos++]==dot);
        if (type==0 || type==1 || type==3)
        {
            CHECK(marks[pos++]==Rect{33-gap-len,32,len,1,c.r,c.g,c.b,255});
            CHECK(marks[pos++]==Rect{32+gap,32,len,1,c.r,c.g,c.b,255});
            CHECK(marks[pos++]==Rect{32,32-gap-len,1,len,c.r,c.g,c.b,255});
            CHECK(marks[pos++]==Rect{32,32+gap,1,len,c.r,c.g,c.b,255});
        }
        if (type!=0 && type!=3) CHECK(marks[pos++]==dot);
        CHECK(used==pos);
        used=0;
        DrawAt({width,720,virt,type,c.r,c.g,c.b,alpha},18.75f,7,170,Draw);
        CHECK(used>0 && marks[0][7]==170);
        if (type==4) CHECK(used==1 && marks[0]==Rect{width/2-1,359,3,3,c.r,c.g,c.b,170});
    }
    used=0;
    const Style style{640,480,1024,3};
    DrawAt(style,-1,0,255,Draw);
    DrawAt(style,std::numeric_limits<float>::infinity(),5,255,Draw);
    DrawAt(style,8,-1,255,Draw);
    Preview(style,0,Draw);
    Preview(style,641,nullptr);
    CHECK(used==0);
}
}

int main()
{
    TestPacket();
    TestBoard();
    TestShapes();
    std::printf("aim and boss meter: 1600 previews, 1600 game samples, %d checks passed\n", checks);
}
