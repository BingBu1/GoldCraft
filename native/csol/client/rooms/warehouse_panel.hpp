// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../warehouse_editor.hpp"
#include "../warehouse_store.hpp"
#include "warehouse_layout.hpp"
#include "paint.hpp"

namespace csol::client::roomsui {

// The inventory is a page of the existing modal lobby, with the same input
// owner, projection, fonts and lifetime. No map downloads or game HUD state.
template<class Preview>
class InventoryPanel:protected Painter {
    friend Preview;
    using Editor=warehouse::Editor;
    using Card=warehouse::Card;
    using Layout=layout::Inventory;
    using StoreState=warehouse::Status;
    enum class InventoryPopup {None,Category,Subcategory};
    Editor editor_;
    std::array<buy::Favorites,2> favorites_{};
    std::array<Rect,2> teams_{};
    std::array<Rect,6> tabs_{};
    warehouse::Title search_{};
    std::array<warehouse::Title,8> lines_{};
    int lineCount_{};
    InventoryPopup dropdown_{};
    const Card* drag_{};
    int grip_{-1},modelButton_{-1};
    int effectSlot_{-1};
    ULONGLONG effectStart_{};
    bool saving_{},closing_{},refresh_{};
    StoreState seenState_{StoreState::Unbound};
    const wchar_t* warning_{};
    static constexpr auto White=Ink{255,255,255};
    static constexpr auto Base=Ink{220,220,220,220};
    static constexpr auto Inactive=Ink{119,119,119};
    static constexpr auto Input=Ink{0,0,0};
    static constexpr unsigned Font=SmallBallotFace;
    static constexpr std::array TabName{L"武器",L"角色",L"道具",L"模式专属",L"基因增强",L"礼物箱"};
    static constexpr std::array TeamName{L"T阵营",L"CT阵营"};
    static constexpr std::array FavoriteName{"csol_buy_favorites_t","csol_buy_favorites_ct"};
    static constexpr std::array Number{L"1",L"2",L"3",L"4",L"5",L"6",L"7",L"8",L"9"};
    Preview preview_;
    Layout BoundsOfInventory() const {return Layout(canvas_);}
    static auto& Store() {return warehouse::Profiles();}
    static auto Player() {
        return warehouse::LocalPlayer(engine.pfnGetCvarString?engine.pfnGetCvarString("name"):nullptr);
    }
    static const warehouse::Profile& Data() {return Store().Current();}
    static unsigned BorderFor(int grade) {
        // GameUI 1455C0 selects the +72 suffix in each D4A300 row.
        switch (grade) {
        case 2:return 91;case 3:return 92;case 4:return 95;case 5:return 94;
        case 6:return 93;case 8:return 96;default:return 90;
        }
    }
    static Ink SlotText(int grade,bool selected) {
        auto value=grade>=9?Ink{255,114,114}:grade>=6?Ink{151,206,255}:
            grade>=3?Ink{220,255,142}:White;
        if (!selected) {
            value.r=std::max(value.r-63,0);
            value.g=std::max(value.g-63,0);
            value.b=std::max(value.b-63,0);
        }
        return value;
    }

    // DrawTexturedSubRect is empty on the pinned Surface2 bridge. Explicit
    // UVs keep all 213 images, including single-pixel strips, in one upload.
    void Sprite(unsigned key,Rect r,int alpha=255,int crop=0) {
        const auto& art=art_.inventory;
        if (!art.Ready() || key>=art.parts.size() || r.w<=0 || r.h<=0) return;
        const auto& ref=art.parts[key];
        if (!ref.w || !ref.h) return;
        const auto x0=float(X(r.x)),y0=float(Y(r.y)),x1=float(X(r.Right())),y1=float(Y(r.Bottom()));
        if (x1<=x0 || y1<=y0) return;
        const auto u0=float(ref.x)/art.texture.w,u1=float(ref.x+ref.w)/art.texture.w;
        const auto v0=float(ref.y)/art.texture.h,v1=float(ref.y+(crop?crop:ref.h))/art.texture.h;
        auto* surface=vgui::surface();
        surface->DrawSetColor(255,255,255,alpha);
        surface->DrawSetTexture(art.texture.id);
        vgui::Vertex_t quad[4];
        quad[0].Init({x0,y0},{u0,v0});
        quad[1].Init({x1,y0},{u1,v0});
        quad[2].Init({x1,y1},{u1,v1});
        quad[3].Init({x0,y1},{u0,v1});
        surface->DrawTexturedPolygon(4,quad);
    }
    void Plate(unsigned key,Rect r) {
        const int size=art_.inventory.parts[key].w;
        const int x[]{0,size,r.w-size,r.w},y[]{0,size,r.h-size,r.h};
        for (int row=0;row<3;++row) for (int col=0;col<3;++col)
            Sprite(key+row*3+col,r.At(x[col],y[row],x[col+1]-x[col],y[row+1]-y[row]));
    }
    void StripAt(unsigned key,Rect r,int alpha=255) {
        const int pad=art_.inventory.parts[key].w;
        Sprite(key,r.At(0,0,pad,r.h),alpha);
        Sprite(key+1,r.At(pad,0,r.w-2*pad,r.h),alpha);
        Sprite(key+2,r.At(r.w-pad,0,pad,r.h),alpha);
    }
    unsigned StateAt(Rect r,int x,int y) const {
        if (dropdown_!=InventoryPopup::None || !r.Contains(x,y) || saving_ || drag_) return 0;
        return vgui::input()->IsMouseDown(vgui::MOUSE_LEFT)?2:1;
    }
    void NativeButton(Rect r,const wchar_t* text,int x,int y,bool active=true,unsigned base=40) {
        const unsigned state=active?StateAt(r,x,y):0;
        StripAt(base+3*state,r,active?255:155);
        if (text) Caption(r,Font,active?(state?White:Base):Inactive,text);
    }
    void Weapon(const Card& card,Rect r,bool fixed=false,int alpha=255) {
        const auto key=InventoryArt::FirstWeapon+card.item->id;
        const auto& ref=art_.inventory.parts[key];
        if (!ref.w || !ref.h) return;
        if (!fixed) {
            const auto w=std::min(int(ref.w),r.w),h=std::min(int(ref.h),r.h);
            r=r.At((r.w-w)/2,(r.h-h)/2,w,h);
        }
        Sprite(key,r,alpha);
    }
    void Header(const Layout& ui,int x,int y) {
        Plate(20,ui.root);
        Caption(ui.root.At(30,21,246,18),BallotFace,{214,214,214},L"仓库",Left);
        for (int i=0;i<int(tabs_.size());++i) {
            StripAt(i?130:76,tabs_[i]);
            Caption(tabs_[i],Font,i?Inactive:White,TabName[i]);
        }
        const auto state=StateAt(ui.close,x,y);
        Sprite(10+state,ui.close.At(7,7,15,15));
        if (const auto* status=StatusText())
            Caption(ui.root.At(276,21,688,18),Font,Store().Busy()?Base:red,status,Right);
    }
    const wchar_t* StatusText() const {
        switch (Store().State()) {
        case StoreState::Unbound:return L"未识别当前玩家，无法保存购买菜单";
        case StoreState::Loading:return L"正在读取仓库…";
        case StoreState::Saving:return L"正在保存购买菜单…";
        case StoreState::Damaged:return L"仓库档案损坏，已保留原文件";
        case StoreState::Newer:return L"档案来自更新版本，已保留原文件";
        case StoreState::Conflict:return L"档案已在其他窗口更改，请重新打开仓库";
        case StoreState::ReadFailed:return L"无法读取仓库档案，请检查本地目录";
        case StoreState::WriteFailed:return L"无法写入仓库档案，请重试或退出";
        default:return warning_;
        }
    }
    void Field(Rect r,const wchar_t* text,bool enabled) {
        Plate(30,r);
        Label(r.x+7,r.y+r.h/2,r.w-23,Font,enabled?Input:Inactive,text);
        Sprite(9,r.At(r.w-15,(r.h-4)/2,7,4),enabled?255:130);
    }
    void Filters(const Layout& ui) {
        Field(ui.category,editor_.editing?warehouse::Editing[editor_.category]:
            warehouse::Browse[editor_.category],true);
        Field(ui.sub,editor_.sub<0?L"全部":warehouse::Types[editor_.sub],editor_.SubTypes().size()>1);
        Field(ui.restriction,L"无武器限制",false);
        Field(ui.sort,L"获得顺序",false);
        Plate(30,ui.search);
    }
    int OptionCount() const {
        if (dropdown_==InventoryPopup::Category)
            return int(editor_.editing?warehouse::Editing.size():warehouse::Browse.size());
        return dropdown_==InventoryPopup::Subcategory?int(editor_.SubTypes().size()):0;
    }
    const wchar_t* OptionText(int index) const {
        if (dropdown_==InventoryPopup::Category)
            return editor_.editing?warehouse::Editing[index]:warehouse::Browse[index];
        const auto type=editor_.SubTypes()[index];
        return type<0?L"全部":warehouse::Types[type];
    }
    Rect Option(const Layout& ui,int index) const {
        const auto r=dropdown_==InventoryPopup::Category?ui.category:ui.sub;
        return r.At(0,(index+1)*r.h,r.w,r.h);
    }
    void Options(const Layout& ui,int x,int y) {
        const auto count=OptionCount();
        if (!count) return;
        auto r=Option(ui,0);
        Plate(30,r.At(0,0,r.w,r.h*count));
        for (int i=0;i<count;++i) {
            const auto row=Option(ui,i);
            if (row.Contains(x,y)) Fill(row.At(2,0,row.w-4,row.h),{155,155,155});
            Label(row.x+7,row.y+row.h/2,row.w-14,Font,Input,OptionText(i));
        }
    }
    void Grid(const Layout& ui,int x,int y) {
        for (int cell=0;cell<8;++cell) {
            const auto* card=editor_.At(cell);
            if (!card) break;
            const auto& item=*card->item;
            const auto r=ui.Card(cell);
            Weapon(*card,r.At(0,0,235,81));
            Sprite(BorderFor(item.itemGrade),r.At(0,0,235,134));
            Caption(r.At(5,82,180,16),Font,White,card->name.data(),Left);
            Caption(r.At(183,84,47,12),Font,Base,L"无期限",Right);
            if (buy::IsWeapon(item)) {
                const auto& row=favorites_[FavoriteSide(item)];
                const auto saved=std::find(row.begin(),row.end(),item.id);
                NativeButton(ui.Favorite(cell),nullptr,x,y,engine.Cvar_Set!=nullptr);
                Sprite(saved==row.end()?7:8,r.At(19,112,14,14));
                if (saved!=row.end())
                    Caption(r.At(32,114,20,11),Font,Base,Number[saved-row.begin()]);
            }
            if (editor_.editing) NativeButton(ui.Add(cell),L"添加",x,y,Store().Editable());
            if (card==editor_.selected || (!drag_ && dropdown_==InventoryPopup::None && r.Contains(x,y)))
                Sprite(6,r.At(0,0,235,134));
        }
        const auto range=editor_.Range();
        if (range) {
            const auto up=ui.scroll.At(0,0,14,11),down=ui.scroll.At(0,ui.scroll.h-11,14,11);
            Sprite(80+StateAt(up,x,y),up);
            Sprite(83+StateAt(down,x,y),down);
            const auto slider=ui.Thumb(editor_.offset,range);
            Sprite(86,slider.At(0,0,11,12));
            Sprite(87,slider.At(0,12,11,slider.h-24));
            Sprite(88,slider.At(0,slider.h-12,11,12));
        }
    }
    void EditPage(const Layout& ui,int x,int y) {
        for (int i=0;i<2;++i) {
            const bool selected=editor_.team==i+1;
            StripAt(selected?76:130+3*StateAt(teams_[i],x,y),teams_[i]);
            Caption(teams_[i],Font,selected?White:Base,TeamName[i]);
        }
        const int target=drag_?ui.Slot(x,y,true):-1;
        for (int i=0;i<warehouse::PageSize;++i) {
            const auto row=ui.Row(i),content=ui.Content(i);
            const bool current=editor_.position==i;
            Sprite(current || target==i || (!drag_ && row.Contains(x,y))?4:3,row);
            const auto* card=editor_.Lookup(editor_.slots[i]);
            if (card) Weapon(*card,content.At(80,0,128,44),true);
            Caption(content.At(5,7,10,13),Font,SlotText(0,current),Number[i],Left);
            if (card) Caption(content.At(5,26,180,13),Font,SlotText(card->item->itemGrade,current),
                               card->name.data(),Left);
            if (effectSlot_==i) {
                const auto frame=(GetTickCount64()-effectStart_)/40;
                if (frame<15) Sprite(100+unsigned(frame),content.At(-6,0,336,48));
            }
        }
        Sprite(5,ui.arrow);
        for (int i=0;i<lineCount_;++i)
            Label(ui.explanation.x,ui.explanation.y+ui.explanation.h/2+
                (2*i+1-lineCount_)*7,ui.explanation.w,Font,White,lines_[i].data(),Center);
        NativeButton(ui.reset,L"默认",x,y,Store().Editable());
        NativeButton(ui.erase,L"删除",x,y,Store().Editable());
    }

    int FavoriteSide(const buy::Item& item) const {
        return buy::InTeamList(item,editor_.team)?editor_.team-1:2-editor_.team;
    }
    void ReadFavorites() {
        for (unsigned i=0;i<favorites_.size();++i) {
            const auto text=engine.pfnGetCvarString?engine.pfnGetCvarString(FavoriteName[i]):nullptr;
            favorites_[i]=buy::ParseFavorites(text?text:"");
        }
    }
    void Favorite(const buy::Item& item) {
        if (!buy::IsWeapon(item) || !engine.Cvar_Set || !engine.pfnGetCvarString) return;
        ReadFavorites();
        const int side=FavoriteSide(item);
        auto& row=favorites_[side];
        const auto current=std::find(row.begin(),row.end(),item.id);
        if (current!=row.end()) *current=0;
        else if (const auto empty=std::find(row.begin(),row.end(),0); empty!=row.end()) *empty=item.id;
        else {warning_=L"收藏已满，最多可收藏8件武器";return;}
        const auto text=buy::SerializeFavorites(row);
        engine.Cvar_Set(FavoriteName[side],text.c_str());
        ReadFavorites();
    }
    void Put(const Card* card,int target,bool advance) {
        if (!Store().Editable() || !editor_.Put(Data(),card,target,advance)) return;
        effectSlot_=target;
        effectStart_=GetTickCount64();
        art_.inventory.Play(false);
    }
    void ResetView() {
        dropdown_=InventoryPopup::None;
        effectSlot_=-1;
        warning_=nullptr;
        preview_.Reset();
    }
    void BindProfile() {
        preview_.Clear();
        ResetView();
        editor_.Open(Data(),Store().Revision());
        editor_.Search(Data(),search_.data());
        seenState_=Store().State();
        saving_=closing_=false;
    }
    bool Finish(bool leave) {
        if (saving_) {closing_|=leave;return false;}
        if (!editor_.editing) return leave;
        if (editor_.draft==Data().order) {
            ResetView();
            editor_.Mode(Data(),false);
            return leave;
        }
        Store().Select(Player());
        if (Store().Revision()!=editor_.revision) {
            BindProfile();
            warning_=L"玩家已切换，原购买菜单未提交";
            return false;
        }
        if (!Store().Editable()) return leave;
        saving_=Store().Save(editor_.draft,editor_.revision);
        closing_=saving_ && leave;
        if (!saving_) warning_=L"保存失败，请重新打开仓库";
        return false;
    }
    void SelectOption(const Layout& ui,int x,int y) {
        for (int i=0;i<OptionCount();++i) if (Option(ui,i).Contains(x,y)) {
            if (dropdown_==InventoryPopup::Category) editor_.Category(Data(),i);
            else editor_.SubCategory(Data(),i);
            ResetView();
            break;
        }
        dropdown_=InventoryPopup::None;
    }
protected:
    void PrepareWarehouse() {
        if (!art_.inventory.Ready()) return;
        editor_.Prepare();
        preview_.Bind(art_.inventory);
        preview_.Prepare();
    }
    void ReleaseWarehouse() {
        preview_.Release();
    }
    void PositionWarehouse() {
        if (!art_.inventory.Ready() || !fonts_[Font]) return;
        const auto ui=BoundsOfInventory();
        auto width=[&](const wchar_t* text) {
            int w{},h{};
            vgui::surface()->GetTextSize(fonts_[Font],text,w,h);
            return w;
        };
        // 6C38F0 and 858070 lay out the type-1 group after applying .res.
        // The last three controls share an initial position in that file.
        auto tabWidth=[&](const wchar_t* label) {
            return (width(label)*canvas_.units+canvas_.pixels-1)/canvas_.pixels+14;
        };
        int x=26;
        for (int i=0;i<int(tabs_.size());++i) {
            const int w=i?std::max(95,tabWidth(TabName[i])):95;
            tabs_[i]=ui.root.At(x,53,w,28);
            x+=w+1;
        }
        x=0;
        for (int i=0;i<2;++i) {
            teams_[i]=ui.editor.At(x,0,tabWidth(TeamName[i]),25);
            x+=teams_[i].w+1;
        }
        lines_={};
        lineCount_=1;
        const int available=X(ui.explanation.Right())-X(ui.explanation.x);
        constexpr std::wstring_view help=L"将武器/角色拖放至左侧道具槽或点击[添加]按钮，可将武器/角色添加至购买菜单。";
        unsigned n=0;
        for (const auto ch:help) {
            auto& line=lines_[lineCount_-1];
            line[n++]=ch;
            if (n>1 && width(line.data())>available && lineCount_<int(lines_.size())) {
                line[n-1]=0;
                lines_[lineCount_++][0]=ch;
                n=1;
            }
        }
    }
    Rect WarehouseSearchBounds() const {return BoundsOfInventory().search;}
    static void SelectWarehouseProfile() {Store().Select(Player());}
    void OpenWarehouse() {
        Store().Select(Player(),true);
        Store().Poll();
        search_={};
        BindProfile();
        ReadFavorites();
    }
    bool WarehouseCaptured() const {return drag_ || grip_>=0 || modelButton_>=0;}
    void WarehouseCancel() {
        if (modelButton_>=0) preview_.Up(modelButton_);
        grip_=modelButton_=-1;
        drag_=nullptr;
        dropdown_=InventoryPopup::None;
    }
    void HideWarehouse() {
        WarehouseCancel();
        ResetView();
        saving_=closing_=false;
    }
    bool EscapeWarehouse() {
        if (WarehouseCaptured() || dropdown_!=InventoryPopup::None) {
            WarehouseCancel();
            return false;
        }
        if (saving_) {closing_=true;return false;}
        if (!editor_.editing) return true;
        ResetView();
        editor_.draft=Data().order;
        editor_.Mode(Data(),false);
        return false;
    }
    bool TickWarehouse() {
        refresh_=false;
        Store().Poll();
        if (seenState_==Store().State() && editor_.revision==Store().Revision()) return false;
        refresh_=true;
        seenState_=Store().State();
        if (editor_.revision!=Store().Revision()) {
            const bool applied=saving_ && seenState_==StoreState::Ready &&
                editor_.revision+1==Store().Revision() && Data().order==editor_.draft;
            WarehouseCancel();
            if (!applied) {BindProfile();return false;}
            // A local save advances the revision without switching players.
            // Preserve the active side, search and preview loadout.
            const bool leave=closing_;
            saving_=closing_=false;
            ResetView();
            editor_.revision=Store().Revision();
            editor_.Mode(Data(),false);
            return leave;
        }
        if (!Store().Busy()) saving_=closing_=false;
        return false;
    }
    bool AnimatingWarehouse() const {
        return refresh_ || !editor_.editing || (effectSlot_>=0 && GetTickCount64()-effectStart_<640);
    }
    void WarehouseSearch(std::wstring_view text) {
        const auto n=std::min(text.size(),search_.size()-1);
        std::copy_n(text.begin(),n,search_.begin());
        search_[n]=0;
        editor_.Search(Data(),search_.data());
        ResetView();
    }

    bool WarehouseMouse(int x,int y,int button) {
        if (WarehouseCaptured()) return false;
        const auto ui=BoundsOfInventory();
        if (!button && (ui.close.Contains(x,y) || layout::Desktop(canvas_,true).InventoryExit(x,y)))
            return Finish(true);
        if (saving_) return false;
        if (dropdown_!=InventoryPopup::None) {
            if (!button) SelectOption(ui,x,y);
            else dropdown_=InventoryPopup::None;
            return false;
        }
        warning_=nullptr;
        if (!button) {
            if (ui.category.Contains(x,y)) {dropdown_=InventoryPopup::Category;return false;}
            if (ui.sub.Contains(x,y) && editor_.SubTypes().size()>1) {
                dropdown_=InventoryPopup::Subcategory;
                return false;
            }
            if (ui.toggle.Contains(x,y)) {
                if (editor_.editing) return Finish(false);
                if (Store().Editable()) {
                    ResetView();
                    editor_.Mode(Data(),true);
                }
                return false;
            }
            if (ui.recommend.Contains(x,y)) return false;
            if (editor_.editing) {
                for (int i=0;i<2;++i) if (teams_[i].Contains(x,y)) {
                    if (editor_.team!=i+1) {
                        ResetView();
                        editor_.Team(Data(),i+1);
                        art_.inventory.Play(true);
                    }
                    return false;
                }
                if (ui.reset.Contains(x,y) || ui.erase.Contains(x,y)) {
                    if (Store().Editable()) {
                        effectSlot_=-1;
                        if (ui.reset.Contains(x,y)) editor_.Reset(Data());
                        else editor_.Erase(Data());
                    }
                    return false;
                }
                const int slot=ui.Slot(x,y,false);
                if (slot>=0) {editor_.position=slot;return false;}
            }
            const int range=editor_.Range();
            if (range && ui.scroll.Contains(x,y)) {
                const auto thumb=ui.Thumb(editor_.offset,range);
                if (thumb.Contains(x,y)) grip_=y-thumb.y;
                else {
                    const int step=ui.Track().Contains(x,y)?4:1;
                    editor_.Scroll(editor_.offset+(y<thumb.y?-step:step));
                }
                return false;
            }
            const int cell=ui.Cell(x,y);
            if (const auto* card=editor_.At(cell)) {
                if (ui.Favorite(cell).Contains(x,y) && buy::IsWeapon(*card->item)) Favorite(*card->item);
                else if (editor_.editing && ui.Add(cell).Contains(x,y)) Put(card,editor_.position,true);
                else {
                    if (editor_.selected!=card) ResetView();
                    editor_.selected=card;
                    if (editor_.editing && Store().Editable()) drag_=card;
                }
                return false;
            }
        }
        if (!editor_.editing && ui.preview.Contains(x,y)) {
            modelButton_=button;
            preview_.Press(x-ui.preview.x,y-ui.preview.y,button);
        }
        return false;
    }
    void WarehouseMove(int x,int y) {
        const auto ui=BoundsOfInventory();
        if (grip_>=0) editor_.Scroll(ui.Drag(y,grip_,editor_.Range()));
        else if (modelButton_>=0 || (!editor_.editing && ui.preview.Contains(x,y)))
            preview_.Move(x-ui.preview.x,y-ui.preview.y);
    }
    void WarehouseUp(int x,int y,int button) {
        if (button==modelButton_) WarehouseCancel();
        else if (!button && (drag_ || grip_>=0)) {
            if (drag_) {
                const int slot=BoundsOfInventory().Slot(x,y,true);
                if (slot>=0) Put(drag_,slot,false);
            }
            WarehouseCancel();
        }
    }
    void WarehouseWheel(int x,int y,int delta) {
        if (WarehouseCaptured() || dropdown_!=InventoryPopup::None || saving_) return;
        const auto ui=BoundsOfInventory();
        if (ui.grid.Contains(x,y)) editor_.Scroll(editor_.offset-std::clamp(delta,-editor_.Range(),editor_.Range()));
        else if (!editor_.editing && ui.preview.Contains(x,y)) preview_.Wheel(delta);
    }
    void PaintWarehouse(int x,int y,bool showPrompt) {
        const auto ui=BoundsOfInventory();
        Header(ui,x,y);
        Filters(ui);
        if (showPrompt) Label(ui.search.x+7,ui.search.y+ui.search.h/2,ui.search.w-14,Font,Inactive,L"搜索");
        if (editor_.editing) EditPage(ui,x,y);
        else {
            vgui::surface()->DrawFlushText();
            preview_.Paint(ui.preview,canvas_,editor_.selected?editor_.selected->item:nullptr,
                *this,x-ui.preview.x,y-ui.preview.y);
        }
        NativeButton(ui.toggle,editor_.editing?L"完成编辑":L"编辑武器购买菜单",x,y,Store().Editable(),50);
        Sprite(editor_.editing?13:16,ui.recommend);
        Grid(ui,x,y);
        vgui::surface()->DrawFlushText();
        Options(ui,x,y);
        if (drag_) Weapon(*drag_,{x-64,y-22,128,44},true);
        vgui::surface()->DrawFlushText();
    }
};
} // namespace csol::client::roomsui
