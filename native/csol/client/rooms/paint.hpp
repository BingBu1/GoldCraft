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
inline constexpr unsigned BallotFace=6,CompactFace=7,SmallBallotFace=8,
    Normal24=9,DefaultMiddle2=10,DefaultTitle=11,FaceCount=12;
inline constexpr Ink labelText{220,220,220},helpText{168,168,168},fieldText{0,0,0},inactiveText{119,119,119};

class Painter {
    int originX_{},originY_{};
    // VGUI owns the font handles and accepts a single glyph set per handle.
    // Reusing the same height after a resolution switch must not add it twice.
    std::array<std::array<vgui::HFont,4>,129> byHeight_{};
    std::array<int,FaceCount> heights_{};
protected:
    layout::Canvas canvas_;
    Artwork art_;
    std::array<layout::Description,layout::TicketCount> details_{};
    std::array<layout::Description,challenge_text::Count> classicDetails_{};
    const layout::Description& DetailsFor(unsigned map,bool classic) const {
        const auto index=challenge_text::Index(bing::rooms::Maps[map].ticket);
        return classic && index<classicDetails_.size()?classicDetails_[index]:details_[map];
    }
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
    void ArtQuad(unsigned key,int x0,int y0,int x1,int y1,int alpha=255,int crop=0) {
        if (!art_.HasLobby() || x1<=x0 || y1<=y0 || key>=art_.media->parts.size()) return;
        const auto& part=art_.media->parts[key];
        if (!part.w || !part.h) return;
        const float u0=float(part.x)/lobby::ArtWidth,u1=float(part.x+part.w)/lobby::ArtWidth;
        const float v0=float(part.y)/lobby::ArtHeight;
        const float v1=float(part.y+(crop>0?std::min(crop,int(part.h)):part.h))/lobby::ArtHeight;
        auto* s=vgui::surface();
        s->DrawSetColor(255,255,255,alpha);
        s->DrawSetTexture(art_.artwork.id);
        vgui::Vertex_t vertices[4];
        vertices[0].Init({float(x0),float(y0)},{u0,v0});
        vertices[1].Init({float(x1),float(y0)},{u1,v0});
        vertices[2].Init({float(x1),float(y1)},{u1,v1});
        vertices[3].Init({float(x0),float(y1)},{u0,v1});
        s->DrawTexturedPolygon(4,vertices);
    }
    void Art(unsigned key,Rect r,int alpha=255,int crop=0) {
        ArtQuad(key,X(r.x),Y(r.y),X(r.Right()),Y(r.Bottom()),alpha,crop);
    }
    void Window(unsigned key,Rect r) {
        if (!art_.HasLobby()) {
            Fill(r,key==100?Ink{235,236,237}:Ink{20,20,20,237});
            Border(r,edge);
            return;
        }
        const auto p=art_.media->parts[key];
        const int dx=std::min<int>(p.w,r.w/2),dy=std::min<int>(p.h,r.h/2);
        const int xs[]{0,dx,r.w-dx,r.w},ys[]{0,dy,r.h-dy,r.h};
        for (int row=0;row<3;++row) for (int col=0;col<3;++col)
            Art(key+3*row+col,r.At(xs[col],ys[row],xs[col+1]-xs[col],ys[row+1]-ys[row]));
    }
    void Ribbon(unsigned key,Rect r,int alpha=255) {
        if (!art_.HasLobby()) {Fill(r,{43,45,47,alpha});Border(r,edge);return;}
        int left=std::min(int(art_.media->parts[key].w),r.w/2);
        int right=std::min(int(art_.media->parts[key+2].w),r.w/2);
        Art(key,r.At(0,0,left,r.h),alpha);
        Art(key+1,r.At(left,0,r.w-left-right,r.h),alpha);
        Art(key+2,r.At(r.w-right,0,right,r.h),alpha);
    }
    void Backdrop() {
        auto* s=vgui::surface();
        const int w=canvas_.width,h=canvas_.height;
        if (art_.Ready()) {
            s->DrawSetColor(255,255,255,255);
            s->DrawSetTexture(art_.background.id);
            s->DrawTexturedRect(0,0,w,h);
            ArtQuad(4,0,0,w,Px(512));
        } else {
            s->DrawSetColor(27,33,39,255);s->DrawFilledRect(0,0,w,h);
        }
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
    void PanelBase(Rect r,bool modal=false) {Window(modal?60:70,r);}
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
        constexpr int sizes[]{19,20,22,24,28,32,16,17,14,24,13,16};
        static_assert(std::size(sizes)==FaceCount);
        auto* s=vgui::surface();
        for(unsigned i=0;i<fonts_.size();++i) {
            const bool isSmall=i==SmallBallotFace;
            const bool vote=i==BallotFace || isSmall || i>=Normal24;
            const bool ballot=vote && art_.HasFont();
            const int size=vote && !ballot?(isSmall?17:20):sizes[i];
            int height=std::clamp(Px(size),isSmall?11:(ballot || i==CompactFace?12:15),127);
            const int style=ballot?(i==DefaultTitle?3:2):(i>=2 && i<BallotFace?1:0);
            auto& face=byHeight_[height][style];
            if (!face) face=s->CreateFont();
            // CommitRemoval leaves the original handle empty when its private
            // family is gone. Refill that handle once, after re-registration.
            if (face && s->GetFontTall(face)<=0)
                s->AddGlyphSetToFont(face,ballot?"DFYuanW9-GB":"Microsoft YaHei",
                        height,ballot?(i==DefaultTitle?500:0):style?700:400,0,0,vgui::ISurface2::FONTFLAG_ANTIALIAS);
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
            for (unsigned i=0;i<details_.size();++i) {
                const auto& description=art_.descriptions[i];
                details_[i]=layout::WrapDescription(description,fits);
                const auto index=challenge_text::Index(bing::rooms::Maps[i].ticket);
                if (index<classicDetails_.size())
                    classicDetails_[index]=layout::WrapDescription(layout::ClassicDescription(description),fits);
            }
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
        if (art_.HasLobby()) Art(checked?9:8,r,hot?255:232);
        else {
            Border(r,hot?white:muted);
            if (checked) Fill(r.At(4,4,r.w-8,r.h-8),white);
        }
    }
};
} // namespace csol::client::roomsui
