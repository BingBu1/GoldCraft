// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "paint.hpp"
#include "warehouse_renderer.hpp"
#include "../../buy_menu.hpp"

namespace csol::client::roomsui {

// The player's local try-on state has no path into the purchase catalog,
// ownership bitmap or network protocol. K1A is the shop actor's default prop.
class InventoryPreview {
    static constexpr Rect Help{445,9,39,39};
    static constexpr Rect PlateArea{10,83,178,423};
    static constexpr std::array<const wchar_t*,4> Names{L"主武器",L"副武器",L"近身武器",L"手雷"};
    static constexpr std::array<const wchar_t*,6> Instructions{
        L"鼠标操作方法",L"",L"-拖曳：左/右旋转",L"-滚轮：扩大/缩小",L"-中键：移动",L"-右键：界面打开/关闭"};
    static constexpr Rect Arrow(int n) {return {n%2?148:19,n<2?121:153,33,32};}
    static constexpr Rect Slot(int n) {return {17,185+83*n,164,63};}
    static constexpr int WeaponSlot(const buy::Item& item) {
        switch (buy::RebuySlot(item)) {
        case 2:return 0;
        case 1:return 1;
        case 3:return 2;
        case 1003:case 1004:case 1005:return 3;
        default:return -1;
        }
    }
    struct Outfit {
        std::array<unsigned,4> id{shop::DefaultPrimary,16,29,1003};
    };
    shop::Renderer renderer_;
    shop::View camera_;
    std::array<std::array<Outfit,12>,3> outfits_{};
    InventoryArt* art_{};
    const buy::Item* selection_{};
    ULONGLONG start_{},last_{};
    int group_{},set_{},button_{-1},pressed_{-1},highlight_{-1};
    int px_{},py_{};
    bool visible_{true};
    wchar_t groupName_[12]{},setName_[24]{};
    void Titles() {
        swprintf_s(groupName_,L"分组%d",group_+1);
        swprintf_s(setName_,L"%d号套装(%d)",set_+1,set_+1);
    }
    void Select(const buy::Item* item) {
        if (selection_==item) return;
        selection_=item;
        highlight_=item?WeaponSlot(*item):-1;
        if (highlight_>=0) {
            outfits_[group_][set_].id[highlight_]=item->id;
            if (!highlight_) start_=0;
        }
    }
    template<class Panel>
    void Controls(Rect area,Panel& p,int x,int y) const {
        constexpr unsigned face=SmallBallotFace;
        constexpr Ink base{220,220,220};
        const auto local=[&](Rect r){return area.At(r.x,r.y,r.w,r.h);};
        if (visible_) {
            p.Plate(20,local(PlateArea));
            const auto title=area.At(10,93,178,23);
            p.Sprite(141,title);
            p.Caption(title,face,white,L"自定义武器套装");
            p.Caption(area.At(52,124,96,23),face,base,groupName_);
            p.Caption(area.At(52,156,96,23),face,base,setName_);
            for (int n=0;n<4;++n) {
                const auto arrow=Arrow(n);
                const auto state=arrow.Contains(x,y)?(pressed_==n?2:1):0;
                p.Sprite(144+3*(n%2)+state,local(arrow));
                const auto slot=local(Slot(n));
                p.Sprite(140,slot);
                const auto id=outfits_[group_][set_].id[n];
                const auto key=id==shop::DefaultPrimary?143:InventoryArt::FirstWeapon+id;
                if (key<art_->parts.size()) {
                    const auto& part=art_->parts[key];
                    if (part.w && part.h) {
                        const float scale=std::min(154.f/part.w,50.f/part.h);
                        const int w=int(part.w*scale+.5f),h=int(part.h*scale+.5f);
                        p.Sprite(key,slot.At((slot.w-w)/2,(52-h)/2,w,h));
                    }
                }
                p.Caption(slot.At(8,42,112,13),face,base,Names[n],Panel::Left);
                if (highlight_==n) p.Sprite(142,slot);
            }
        }
        p.Sprite(19,local(Help));
        if (Help.Contains(x,y) && button_<0) {
            const auto box=area.At(Help.Right()-194,Help.Bottom()+1,194,120);
            p.Fill(box,{0,0,0,228});
            for (int i=0;i<int(Instructions.size());++i)
                p.Caption(box.At(9,6+i*18,176,18),face,white,Instructions[i],Panel::Left);
        }
    }
public:
    void Bind(InventoryArt& art) {art_=&art;}
    void Prepare() {Clear();renderer_.Prepare();}
    void Release() {renderer_.Release();art_=nullptr;Clear();}
    void Clear() {
        outfits_={};
        group_=set_=0;
        Titles();
        Reset();
    }
    void Reset() {
        camera_={};
        button_=pressed_=highlight_=-1;
        selection_=nullptr;
        start_=last_=0;
        visible_=true;
    }
    void Press(int x,int y,int button) {
        if (button==1) {
            if (Help.Contains(x,y)) visible_=!visible_;
            return;
        }
        if (button_>=0 || (button!=0 && button!=2) || Help.Contains(x,y)) return;
        if (visible_ && PlateArea.Contains(x,y)) {
            if (button==0) for (int i=0;i<4;++i) if (Arrow(i).Contains(x,y)) {
                pressed_=i;
                const int step=i%2?1:-1;
                if (i<2) group_=(group_+3+step)%3;
                else set_=(set_+12+step)%12;
                Titles();
                highlight_=-1;
                start_=0;
                break;
            }
            return;
        }
        button_=button;
        px_=x-(button==2?int(camera_.x):0);
        py_=y-(button==2?int(camera_.y):0);
    }
    void Up(int button) {
        if (button==button_) button_=-1;
        if (!button) pressed_=-1;
    }
    void Move(int x,int y) {
        if (button_==0) {
            camera_.yaw=std::fmod(camera_.yaw+float(x-px_)*.78f,360.f);
            if (camera_.yaw<=0.f) camera_.yaw+=360.f;
            px_=x;
        } else if (button_==2) {
            camera_.x=std::clamp(float(x-px_),-282.6f,282.6f);
            camera_.y=std::clamp(float(y-py_),-329.4f,282.6f);
        }
    }
    void Wheel(int delta) {
        if (delta) camera_.target=std::clamp(camera_.target*(delta>0?1.05f:.95f),7.2f,18.f);
    }
    template<class Panel>
    void Paint(Rect area,const layout::Canvas& canvas,const buy::Item* item,Panel& owner,int x,int y) {
        if (!art_ || !art_->Ready()) return;
        Select(item);
        const auto now=GetTickCount64();
        if (!start_) start_=now;
        if (last_ && now!=last_) camera_.Advance(float(now-last_)*.001f);
        last_=now;
        const auto& outfit=outfits_[group_][set_];
        if (renderer_.Ready())
            renderer_.Draw(canvas,area.At(20,0,471,549),camera_,outfit.id[0],outfit.id[1],double(now-start_)*.001);
        else owner.Caption(area.At(188,227,280,24),SmallBallotFace,muted,L"模型预览暂不可用");
        Controls(area,owner,x,y);
    }
};

} // namespace csol::client::roomsui
