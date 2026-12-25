// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "scene.hpp"
#include <vgui_controls/Controls.h>
#include <array>
#include <cstdarg>
#include <cwchar>

namespace csol::client::roomsui {
using Rect=layout::Rect;
struct Ink {int r,g,b,a{255};};
inline constexpr Ink ballotWhite{255,255,255},white{246,247,247},muted{178,194,205},gold{255,198,111},mint{143,220,190},
    dim{136,152,164},edge{76,92,104},red{255,146,119},black{7,12,16},silver{218,226,232};
inline constexpr unsigned BallotFace=6,CompactFace=7,SmallBallotFace=8,FaceCount=9;

class Painter {
    int originX_{},originY_{};
    // VGUI owns the font handles and accepts a single glyph set per handle.
    // Reusing the same height after a resolution switch must not add it twice.
    std::array<std::array<vgui::HFont,3>,129> byHeight_{};
    std::array<int,FaceCount> heights_{};
protected:
    layout::Canvas canvas_;
    Artwork art_;
    std::array<layout::Description,layout::TicketCount> details_{};
    std::array<vgui::HFont,FaceCount> fonts_{};
    std::array<unsigned,layout::TicketCount> cardFaces_{};
    int X(int x) const {return canvas_.X(x)-originX_;}
    int Y(int y) const {return canvas_.Y(y)-originY_;}
    int Px(int n) const {return std::max(1,canvas_.Pixels(n));}
    void InkColor(Ink c) {vgui::surface()->DrawSetColor(c.r,c.g,c.b,c.a);}
    void Fill(Rect r,Ink c) {
        if (r.w<=0 || r.h<=0) return;
        InkColor(c);
        vgui::surface()->DrawFilledRect(X(r.x),Y(r.y),X(r.Right()),Y(r.Bottom()));
    }
    void Border(Rect r,Ink c) {
        InkColor(c);
        vgui::surface()->DrawOutlinedRect(X(r.x),Y(r.y),X(r.Right()),Y(r.Bottom()));
    }
    void Stroke(Rect r,int width,Ink c) {
        Fill(r.At(0,0,r.w,width),c);
        Fill(r.At(0,r.h-width,r.w,width),c);
        Fill(r.At(0,width,width,r.h-2*width),c);
        Fill(r.At(r.w-width,width,width,r.h-2*width),c);
    }
    void Line(int x,int y,int endX,int endY,Ink c) {
        InkColor(c);
        vgui::surface()->DrawLine(X(x),Y(y),X(endX),Y(endY));
    }
    void Gradient(int x,int y,int x1,int y1,Ink c,int start,int end) {
        auto* s=vgui::surface();
        const int base=art_.Ready()?std::min(start,end):(start+end)/2;
        if (base) {
            s->DrawSetColor(c.r,c.g,c.b,base);
            s->DrawFilledRect(x,y,x1,y1);
        }
        if (!art_.Ready() || start==end) return;
        s->DrawSetColor(c.r,c.g,c.b,std::abs(start-end)*255/(255-base));
        s->DrawSetTexture((start>end?art_.shadeTop:art_.shadeBottom).id);
        s->DrawTexturedRect(x,y,x1,y1);
    }
    void Fade(Rect r,Ink c,int start,int end) {
        Gradient(X(r.x),Y(r.y),X(r.Right()),Y(r.Bottom()),c,start,end);
    }
    void Backdrop() {
        auto* s=vgui::surface();
        int w=canvas_.width,h=canvas_.height;
        if (art_.Ready()) {
            auto& p=art_.background;
            int wide=std::max(w,(h*p.w+p.h-1)/p.h);
            int tall=std::max(h,(w*p.h+p.w-1)/p.w);
            int left=(w-wide)/2,top=(h-tall)/2;
            s->DrawSetColor(255,255,255,255);
            s->DrawSetTexture(p.id);
            s->DrawTexturedRect(left,top,left+wide,top+tall);
        } else {
            s->DrawSetColor(27,33,39,255);s->DrawFilledRect(0,0,w,h);
        }
        Gradient(0,h*3/4,w,h,{4,7,12},0,78);
    }
    void SurfaceShade(int opacity) {
        InkColor({1,3,6,opacity});
        vgui::surface()->DrawFilledRect(0,0,canvas_.width,canvas_.height);
    }
    void ImageAt(Picture img,Rect r,int alpha=255) {
        if (!art_.Ready() || !img.id || r.w<=0 || r.h<=0) return;
        auto* s=vgui::surface();
        s->DrawSetColor(255,255,255,alpha);
        s->DrawSetTexture(img.id);
        s->DrawTexturedRect(X(r.x),Y(r.y),X(r.Right()),Y(r.Bottom()));
    }
    void Icon(Glyph glyph,Rect r,Ink tint) {
        if (!art_.Ready()) return;
        InkColor(tint);
        auto* s=vgui::surface();
        s->DrawSetTexture(art_.glyphs[unsigned(glyph)].id);
        s->DrawTexturedRect(X(r.x),Y(r.y),X(r.Right()),Y(r.Bottom()));
    }
    void PanelBase(Rect r,bool modal=false) {
        if (modal) {
            Fill(r.At(-6,-3,r.w+12,r.h+11),{0,0,0,76});
            Fill(r.At(-2,-1,r.w+4,r.h+5),{0,0,0,104});
        }
        Fill(r,modal?Ink{17,26,34,253}:Ink{9,16,23,216});
        Fade(r.At(0,0,r.w,modal?77:48),{90,115,134},modal?79:53,0);
        Border(r,modal?Ink{93,111,124}:Ink{99,123,141,88});
        Fill(r.At(1,1,r.w-2,1),{194,220,231,35});
    }
    void Nine(const FrameSkin& skin,Rect r) {
        if (!art_.Ready()) {Fill(r,{25,26,28,248});Border(r,edge);return;}
        int x=std::min(skin[0].w,r.w/2),y=std::min(skin[0].h,r.h/2);
        int xs[]{r.x,r.x+x,r.Right()-x,r.Right()};
        int ys[]{r.y,r.y+y,r.Bottom()-y,r.Bottom()};
        for (int i=0;i<9;++i) {
            int u=i%3,v=i/3;
            ImageAt(skin[i],{xs[u],ys[v],xs[u+1]-xs[u],ys[v+1]-ys[v]});
        }
    }
    void Bar(const Strip& parts,Rect r,int alpha=255) {
        if (!art_.Ready()) {Fill(r,{50,54,59,alpha});Border(r,edge);return;}
        auto left=parts[0].w,right=parts[2].w;
        ImageAt(parts[0],{r.x,r.y,left,r.h},alpha);
        ImageAt(parts[1],{r.x+left,r.y,r.w-left-right,r.h},alpha);
        ImageAt(parts[2],{r.Right()-right,r.y,right,r.h},alpha);
    }
    void Thumb(Rect r) {
        const auto& parts=art_.scroll;
        if (!art_.Ready()) {Fill(r,edge);return;}
        int top=parts[0].h,bottom=parts[2].h;
        ImageAt(parts[0],{r.x,r.y,r.w,top});
        ImageAt(parts[1],{r.x,r.y+top,r.w,r.h-top-bottom});
        ImageAt(parts[2],{r.x,r.Bottom()-bottom,r.w,bottom});
    }
    void Inset(Rect r) {
        Fill(r,{8,15,21,241});
        Border(r,{65,81,93});
        Fill({r.x+1,r.y+1,r.w-2,1},{0,0,0,215});
    }
    void Rule(int x,int y,int w) {
        Fill({x,y,w,1},{0,0,0,215});
        Fill({x,y+1,w,1},{172,181,190,48});
    }
    void BeginClip(vgui::VPANEL panel,Rect r) {
        vgui::surface()->DrawFlushText();
        vgui::surface()->PushMakeCurrent(panel,false);
        originX_=canvas_.X(r.x);originY_=canvas_.Y(r.y);
    }
    void EndClip(vgui::VPANEL panel) {
        vgui::surface()->DrawFlushText();
        vgui::surface()->PopMakeCurrent(panel);
        originX_=originY_=0;
    }
    void Fonts(vgui::HScheme scheme) {
        constexpr int sizes[]{19,20,22,24,28,32,16,17,14};
        static_assert(std::size(sizes)==FaceCount);
        auto* s=vgui::surface();
        for(unsigned i=0;i<fonts_.size();++i) {
            const bool isSmall=i==SmallBallotFace;
            const bool vote=i==BallotFace || isSmall;
            const bool ballot=vote && art_.HasFont();
            const int size=vote && !ballot?(isSmall?17:20):sizes[i];
            int height=std::clamp(Px(size),isSmall?11:(ballot || i==CompactFace?12:15),127);
            const int style=ballot?2:(i>=2 && i<BallotFace?1:0);
            auto& face=byHeight_[height][style];
            if (!face) face=s->CreateFont();
            // CommitRemoval leaves the original handle empty when its private
            // family is gone. Refill that handle once, after re-registration.
            if (face && s->GetFontTall(face)<=0)
                s->AddGlyphSetToFont(face,ballot?"DFYuanW9-GB":"Microsoft YaHei",
                        height,ballot?0:style?700:400,0,0,vgui::ISurface2::FONTFLAG_ANTIALIAS);
            fonts_[i]=face && s->GetFontTall(face)>0?face:
                vgui::scheme()->GetIScheme(scheme)->GetFont("Default",false);
            heights_[i]=s->GetFontTall(fonts_[i]);
        }
        // Fit once per font change. Fractional scaling gives each column
        // a slightly different pixel budget, even for the same logical width.
        for (int i=0;i<layout::TicketCount;++i) {
            const auto map=layout::BallotOrder[i];
            const auto x=layout::Scroll{}.Card(i).x+10;
            int w{},h{};
            if (fonts_[BallotFace]) s->GetTextSize(fonts_[BallotFace],art_.Title(map),w,h);
            cardFaces_[map]=w>X(x+170)-X(x)?SmallBallotFace:BallotFace;
        }
        constexpr auto area=layout::Details;
        const int limit=X(area.Right()-7)-X(area.x+7);
        auto fits=[&](const wchar_t* text) {
            int w{},h{};
            s->GetTextSize(fonts_[BallotFace],text,w,h);
            return w<=limit;
        };
        if (art_.Ready() && fonts_[BallotFace])
            for (unsigned i=0;i<details_.size();++i)
                details_[i]=layout::WrapDescription(art_.descriptions[i],fits);
    }
    enum Align {Left,Center,Right};
    void Label(int x,int y,int width,unsigned face,Ink c,const wchar_t* text,Align align=Left) {
        if (!text || !*text || !fonts_[face] || width<=0) return;
        auto* s=vgui::surface();
        const auto font=fonts_[face];
        const int limit=X(x+width)-X(x);
        int w{},h{};
        s->GetTextSize(font,text,w,h);
        std::array<wchar_t,96> cut;
        if (w>limit) {
            // Bounded fit for long UTF-8 titles. A cut may never split a pair.
            auto length=std::min(std::wcslen(text),cut.size()-2);
            auto shorten=[&](std::size_t count) {
                if (count && text[count-1]>=0xd800 && text[count-1]<=0xdbff) --count;
                std::copy_n(text,count,cut.data());
                cut[count]=L'…';cut[count+1]=0;
                s->GetTextSize(font,cut.data(),w,h);
            };
            std::size_t lo=0,hi=length;
            while (lo<hi) {
                auto n=(lo+hi+1)/2;
                shorten(n);
                if (w<=limit) lo=n;else hi=n-1;
            }
            shorten(lo);
            if (w>limit) return;
            text=cut.data();
        }
        s->DrawSetTextFont(font);
        s->DrawSetTextColor(c.r,c.g,c.b,c.a);
        s->DrawSetTextPos(X(x)+(align==Center?(limit-w)/2:align==Right?limit-w:0),Y(y)-heights_[face]/2);
        s->DrawPrintText(text,int(std::wcslen(text)));
    }
    void MapLabel(int x,int y,int width,Ink c,unsigned map) {
        int w{},h{};
        auto title=art_.Title(map);
        vgui::surface()->GetTextSize(fonts_[0],title,w,h);
        Label(x,y,width,w>X(x+width)-X(x)?CompactFace:0,c,title);
    }
    void Caption(Rect r,unsigned font,Ink color,const wchar_t* text,Align align=Center) {
        Label(r.x,r.y+r.h/2,r.w,font,color,text,align);
    }
    void Value(int x,int y,int width,unsigned face,Ink c,const wchar_t* format,...) {
        wchar_t text[96];
        va_list args;
        va_start(args,format);
        _vsnwprintf_s(text,std::size(text),_TRUNCATE,format,args);
        va_end(args);
        Label(x,y,width,face,c,text);
    }
    void MapImage(unsigned index,Rect r) {
        if (art_.Ready()) ImageAt(art_.maps[index],r);
        else {
            Inset(r);
            Caption(r,1,muted,L"未安装地图预览");
        }
    }
    void Chevron(int x,int y,bool down,Ink c) {
        for(int row=0;row<4;++row)
            Fill({x-4+row,y+(down?row:-row),9-2*row,1},c);
    }
    void Lock(int x,int y,Ink c) {
        Border({x+2,y,7,8},c);
        Fill({x,y+5,11,9},c);
        Fill({x+5,y+7,2,4},black);
    }
    void Check(Rect r,bool checked,bool hot) {
        Inset(r);
        if (hot) Border(r,gold);
        if (checked) {
            for(int d=0;d<2;++d) {
                Line(r.x+3,r.y+7+d,r.x+6,r.y+10+d,gold);
                Line(r.x+6,r.y+10+d,r.x+13,r.y+3+d,gold);
            }
        }
    }
};
} // namespace csol::client::roomsui
