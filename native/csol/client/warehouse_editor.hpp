// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "warehouse_order.hpp"
#include <windows.h>
#include <cwchar>
#include <cwctype>

namespace csol::client::warehouse {

// GameUI 5166F0/519DD0. Subcategories 2/3 and 5/8 respectively
// share one physical shortcut page on the host, as in 5B9040.
inline constexpr std::array GroupFor{3,2,4,4,5,8,1,9,8};
inline constexpr std::array Types{L"冲锋枪",L"霰弹枪",L"突击步枪",L"狙击步枪",L"机关枪",
    L"装备类武器",L"副武器",L"近身武器",L"作战装备"};
inline constexpr std::array Browse{L"全部",L"主武器",L"副武器",L"近身武器",L"作战装备"};
inline constexpr std::array Editing{L"武器",L"作战装备"};
inline constexpr std::array Weapons{0,1,2,3,4,6,7};
inline constexpr std::array Equipment{5,8};
inline constexpr std::array Primaries{-1,0,1,2,3,4};
inline constexpr std::array Gear{-1,5,8};
inline constexpr std::array Whole{-1};

inline int TypeOf(const buy::Item& item) {
    switch (item.category) {
    case 1:return 6;
    case 2:return 1;
    case 3:return 0;
    case 4:
        // The host combines rifles. Keep one B4 order even when narrowing
        // the inventory results to a particular family.
        switch (item.id) {
        case 3:case 13:case 18:case 24:case 112:case 181:case 903:case 907:return 3;
        default:return 2;
        }
    case 5:return 4;
    case 8:return buy::IsEquipment(item.id)?8:5;
    case 9:return 7;
    default:return -1;
    }
}

using Title=std::array<wchar_t,96>;
struct Card {
    Row item{};
    int type{};
    Title name{},lower{};
    explicit Card(Row entry):item(entry),type(TypeOf(*entry)) {
        MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,entry->name,-1,name.data(),int(name.size()));
        std::transform(name.begin(),name.end(),lower.begin(),std::towlower);
    }
    bool Contains(std::wstring_view needle) const {
        if (needle.empty() || std::wstring_view(lower.data()).find(needle)!=needle.npos) return true;
        const std::string_view alias=item->alias;
        return std::search(alias.begin(),alias.end(),needle.begin(),needle.end(),
            [](unsigned char c,wchar_t ch){return std::towlower(c)==ch;})!=alias.end();
    }
};

class Editor {
    std::vector<Card> items_;
    std::vector<const Card*> filtered_;
    std::array<const Card*,1024> byId_{};
    Title search_{};
    bool Visible(const Profile& profile,const Card& card) const {
        const auto& item=*card.item;
        if (buy::IsWeapon(item) && !profile.Owns(item.id)) return false;
        if (editing) return card.type==sub && buy::InTeamList(item,team);
        switch (category) {
        case 1:return card.type>=0 && card.type<=4 && (sub<0 || card.type==sub);
        case 2:return card.type==6;
        case 3:return card.type==7;
        case 4:return (card.type==5 || card.type==8) && (sub<0 || card.type==sub);
        default:return true;
        }
    }
    void Refresh(const Profile& profile) {
        offset=0;
        selected=nullptr;
        filtered_.clear();
        for (const auto& card:items_)
            if (Visible(profile,card) && card.Contains(search_.data())) filtered_.push_back(&card);
        if (editing) slots=profile.Page(draft,team,GroupFor[sub]);
    }
public:
    bool editing{};
    unsigned revision{};
    int team{1},category{},sub{-1},position{},offset{};
    Slots slots{};
    Order draft;
    const Card* selected{};
    Editor()=default;
    Editor(const Editor&)=delete;
    Editor& operator=(const Editor&)=delete;
    void Prepare() {
        if (!items_.empty()) return;
        const auto catalog=buy::Catalog();
        items_.reserve(catalog.size());
        filtered_.reserve(catalog.size());
        for (const auto& item:catalog) if (Eligible(item) && item.id<byId_.size()) {
            items_.emplace_back(&item);
            byId_[item.id]=&items_.back();
        }
    }
    void Open(const Profile& profile,unsigned generation) {
        Prepare();
        revision=generation;
        team=1;
        search_={};
        draft=profile.order;
        Mode(profile,false);
    }
    void Mode(const Profile& profile,bool enabled) {
        editing=enabled;
        category=position=0;
        sub=editing?0:-1;
        Refresh(profile);
    }
    std::span<const int> SubTypes() const {
        if (editing) {
            if (category==1) return Equipment;
            return Weapons;
        }
        if (category==1) return Primaries;
        if (category==4) return Gear;
        return Whole;
    }
    void Category(const Profile& profile,int value) {
        if (value<0 || value>=int(editing?Editing.size():Browse.size())) return;
        category=value;
        sub=SubTypes().front();
        position=0;
        Refresh(profile);
    }
    void SubCategory(const Profile& profile,int index) {
        const auto choices=SubTypes();
        if (index<0 || index>=int(choices.size())) return;
        sub=choices[index];
        position=0;
        Refresh(profile);
    }
    void Team(const Profile& profile,int side) {
        if (side!=1 && side!=2) return;
        team=side;
        position=0;
        Refresh(profile);
    }
    void Search(const Profile& profile,std::wstring_view text) {
        const auto n=std::min(text.size(),search_.size()-1);
        for (std::size_t i=0;i<n;++i) search_[i]=std::towlower(text[i]);
        search_[n]=0;
        Refresh(profile);
    }
    int Size() const {return int(filtered_.size());}
    int Range() const {return std::max(0,(Size()+1)/2-4);}
    void Scroll(int rows) {offset=std::clamp(rows,0,Range());}
    const Card* Lookup(Id id) const {
        return id<byId_.size()?byId_[id]:nullptr;
    }
    const Card* At(int cell) const {
        const int index=2*offset+cell;
        return cell>=0 && cell<8 && index<Size()?filtered_[index]:nullptr;
    }
    bool Put(const Profile& profile,const Card* card,int target,bool advance) {
        if (!editing || !card || card->type!=sub || !profile.Assign(draft,team,GroupFor[sub],target,card->item->id))
            return false;
        slots=profile.Page(draft,team,GroupFor[sub]);
        if (advance) {
            const auto found=std::find(slots.begin(),slots.end(),0);
            position=found!=slots.end()?int(found-slots.begin()):std::min(position+1,PageSize-1);
        }
        return true;
    }
    void Erase(const Profile& profile) {
        if (!editing || !profile.Assign(draft,team,GroupFor[sub],position,0)) return;
        slots=profile.Page(draft,team,GroupFor[sub]);
        position=(position+1)%PageSize;
    }
    void Reset(const Profile& profile) {
        if (!editing) return;
        draft.Reset(team,GroupFor[sub]);
        slots=profile.Page(draft,team,GroupFor[sub]);
    }
};
} // namespace csol::client::warehouse
