// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "layout.hpp"

namespace csol::client::roomsui::layout {

// GameUI 50D410, 50E8F0, 5176D0, 5B52C0 and 5B5AC0. Bounds and
// hit tests use the same coordinate space, including the tab parent.
struct Inventory {
    Rect root,page,preview,editor,grid,scroll,search,category,sub,restriction,sort;
    Rect toggle,recommend,reset,erase,close,arrow,explanation;
    explicit Inventory(const Canvas& c):
        root{128,c.LocalY(0)+53,1021,709},page(root.At(0,91,1024,700)),
        preview(page.At(6,34,493,555)),editor(page.At(32,34,451,589)),
        grid(page.At(505,32,502,551)),scroll(grid.At(488,0,14,551)),
        search(root.At(851,91,136,23)),category(page.At(26,0,151,23)),
        sub(page.At(181,0,151,23)),restriction(page.At(336,0,151,23)),
        sort(page.At(717,0,130,23)),toggle(page.At(15,557,182,32)),
        recommend(page.At(194,557,36,36)),reset(editor.At(219,523,110,32)),
        erase(editor.At(329,523,90,32)),close(root.At(root.w-38,6,30,30)),
        arrow(page.At(258,57,189,93)),explanation(page.At(298,71,146,65)) {}
    Rect Card(int cell) const {return grid.At(4+240*(cell%2),4+138*(cell/2),236,134);}
    Rect Add(int cell) const {return Card(cell).At(174,108,59,23);}
    Rect Favorite(int cell) const {return Card(cell).At(4,108,59,23);}
    int Cell(int x,int y) const {
        if (!grid.Contains(x,y) || scroll.Contains(x,y)) return -1;
        for (int i=0;i<8;++i) if (Card(i).Contains(x,y)) return i;
        return -1;
    }
    Rect Row(int i) const {return editor.At(0,25+55*i,242,48);}
    Rect Content(int i) const {return editor.At(6,27+55*i,242,48);}
    int Slot(int x,int y,bool dragged) const {
        if (!editor.Contains(x,y)) return -1;
        for (int i=0;i<9;++i) {
            const auto r=Row(i);
            if (dragged?y<r.Bottom():r.Contains(x,y)) return i;
        }
        return -1;
    }
    Rect Track() const {return scroll.At(0,11,scroll.w,scroll.h-22);}
    Rect Thumb(int offset,int range) const {
        const auto rail=Track();
        const int size=std::max(24,rail.h*4/(4+range));
        return rail.At(1,range?(rail.h-size)*offset/range:0,11,size);
    }
    int Drag(int y,int grip,int range) const {
        const auto rail=Track();
        const int span=rail.h-Thumb(0,range).h;
        if (!range || !span) return 0;
        return (std::clamp(y-grip-rail.y,0,span)*range+span/2)/span;
    }
};

} // namespace csol::client::roomsui::layout
