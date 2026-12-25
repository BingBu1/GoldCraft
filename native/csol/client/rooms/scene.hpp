// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace csol::client::roomsui {
// Original illustration, generated only when the selection changes. The
// high-DPI surface scales the texture, not the text or the input rectangles.
class Skyline {
    static constexpr int w=768,h=360;
    using RGB=std::array<int,3>;
    std::vector<unsigned char> pixels_;
    int texture_{},variant_{-1};
    static RGB Mix(RGB a,RGB b,float t) {
        for (int i=0;i<3;++i) a[i]+=int((b[i]-a[i])*std::clamp(t,0.f,1.f));
        return a;
    }
    void Pixel(int x,int y,const RGB& c) {
        if (x<0 || x>=w || y<0 || y>=h) return;
        const auto p=(y*w+x)*4;
        for (int i=0;i<3;++i) pixels_[p+i]=static_cast<unsigned char>(std::clamp(c[i],0,255));
        pixels_[p+3]=255;
    }
    void Box(int x,int y,int wide,int tall,const RGB& c) {
        for(int j=(std::max)(0,y);j<(std::min)(h,y+tall);++j)
            for (int i=(std::max)(0,x);i<(std::min)(w,x+wide);++i) Pixel(i,j,c);
    }
    void Line(int x,int y,int a,int b,int thickness,RGB c) {
        int n=(std::max)({1,std::abs(a-x),std::abs(b-y)});
        for (int k=0;k<=n;++k) Box(x+(a-x)*k/n,y+(b-y)*k/n,thickness,thickness,c);
    }
public:
    void Prepare(int selection) {
        if (variant_==selection && texture_) return;
        variant_=selection;
        if (!texture_) texture_=vgui::surface()->CreateNewTextureID(true);
        pixels_.resize(w*h*4);
        unsigned seed=14113+selection*371;
        auto random=[&](int n){seed=seed*1664525u+1013904223u;return int((seed>>12)%unsigned(n));};
        const bool warm=selection==0 || selection==13 || selection==3 || selection==12 || selection==10;
        const bool dark=selection==6 || selection>=18;
        const RGB sky=warm?RGB{39,55,74}:dark?RGB{40,40,80}:RGB{16,54,76};
        const RGB fog=warm?RGB{231,139,86}:dark?RGB{178,116,147}:RGB{104,185,197};
        const RGB light=warm?RGB{255,206,116}:RGB{186,231,233};
        const RGB shade{13,24,37};
        const int sun=515+random(110),high=89+random(40);
        for (int y=0;y<h;++y) for (int x=0;x<w;++x) {
            const float distance=float((x-sun)*(x-sun)+(y-high)*(y-high));
            auto c=Mix(sky,fog,y/220.f);
            c=Mix(c,light,distance<35*35?.94f:8000.f/(distance+12000.f));
            Pixel(x,y,c);
        }
        for (int i=0;i<48;++i) {
            int x=random(w),y=20+random(118);
            Line(x,y,x+random(146),y-3,1+random(4),Mix(sky,fog,y/240.f+.05f));
        }
        for (int z=0;z<3;++z) {
            const auto hue=Mix(fog,shade,.48f+z*.20f);
            for (int x=-18;x<w;) {
                int wide=20+random(83),y=103+random(84)+z*38;
                Box(x,y,wide,h-y,hue);
                Box(x+wide/3,y-10,wide/3,15,hue);
                if (!random(3)) Box(x+10,y-32,3,36,hue);
                for (int row=y+11;row<295;row+=14) for (int col=x+6;col<x+wide-6;col+=11)
                    if (!random(7)) Box(col,row,4,5,Mix(hue,light,random(3)?.17f:.58f));
                x+=wide+random(10);
            }
        }
        const RGB tower{26,41,55};
        int p=135+random(110);
        for(int i=0;i<6;++i) {
            int y=47+32*i;
            Line(p-6-i*5,y,p+11+(i+1)*5,y+32,3,tower);
            Line(p+11+i*5,y,p-6-(i+1)*5,y+32,3,tower);
            Box(p-13-i*5,y,30+10*i,3,tower);
        }
        Line(p-6,46,p-42,265,5,tower);Line(p+10,46,p+47,265,5,tower);
        Line(p,47,p,8,3,tower);
        Box(p-2,7,6,5,{255,111,67});
        for(int y:{65,101}) {
            Box(p-66,y,132,5,tower);
            Line(p-65,y,p,y-24,3,tower);Line(p+65,y,p,y-24,3,tower);
            for(int dir:{-1,1}) for(int i=0;i<620;++i) {
                int height=y+(i*(730-i))/2500;
                Pixel(p+dir*(i+62),height,tower);Pixel(p+dir*(i+62),height+1,tower);
            }
        }
        for (int i=0;i<6;++i) {
            int x=365+random(220),y=46+random(53);
            Line(x,y,x-9,y-4,2,tower);Line(x,y,x+11,y-7,2,tower);
        }
        for (int x=-25;x<w;x+=97) {
            int y=187+(x+25)%71;
            Box(x,y,9,h-y,shade);Line(x,y,x+20,y-27,5,shade);
        }
        for (int i=-1;i<=4;++i) Line(0,211+i*14,w,182+i*14,2,shade);
        for (int x=-120;x<w+70;x+=20) {
            Line(x,201,x+75,298,1,shade);Line(x,201,x-75,298,1,shade);
        }
        Box(0,272,w,h-272,shade);
        for(int y=0;y<h;++y) for(int x=0;x<w;++x) {
            int offset=(y*w+x)*4;
            int noise=random(12)-6;
            float k=(std::min)(1.f,(1-y/420.f)*1.24f)*(0.72f+0.28f*x/w);
            for (int i=0;i<3;++i) pixels_[offset+i]=static_cast<unsigned char>(
                std::clamp(int(pixels_[offset+i]*k+noise+shade[i]*(1-k)),0,255));
        }
        vgui::surface()->DrawSetTextureRGBA(texture_,pixels_.data(),w,h,1,true);
    }
    void Draw(int x,int y,int right,int bottom) const {
        if (!texture_) return;
        auto* s=vgui::surface();
        s->DrawSetColor(255,255,255,255);
        s->DrawSetTexture(texture_);
        s->DrawTexturedRect(x,y,right,bottom);
    }
    void Release() {
        if (texture_) vgui::surface()->DeleteTextureByID(texture_);
        texture_=0;variant_=-1;
        pixels_.clear();
    }
};
}
