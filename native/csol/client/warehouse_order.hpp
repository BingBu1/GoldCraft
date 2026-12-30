// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../buy_menu.hpp"
#include "../weapons/scenario_arms.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace csol::client::warehouse {
using Id=std::uint16_t;
using Row=const buy::Item*;
inline constexpr int PageSize=9;
using Slots=std::array<Id,PageSize>;
inline constexpr std::array Groups{1,2,3,4,5,8,9};
constexpr bool Category(int category) {
    return (category>=1 && category<=5) || category==8 || category==9;
}
constexpr bool Valid(int team,int category) {
    return (team==1 || team==2) && Category(category);
}
// The opening draw chooses these three primaries. The CoF secondary and
// melee draws, deterministic K3 fallback and Water Gun remain collectible.
constexpr bool Starter(int id) {
    return id==scenario_arms::AK || id==scenario_arms::DualMP7 || id==scenario_arms::Svd;
}
constexpr bool Eligible(const buy::Item& item) {
    return Category(item.category) && !Starter(item.id) &&
        !buy::IsAmmunition(item.id) && buy::IsDirectPurchaseItem(item);
}
constexpr bool Collectible(const buy::Item& item) {
    return Eligible(item) && buy::IsWeapon(item);
}
inline bool Matches(Row item,int team,int category) {
    return item && item->category==category && Eligible(*item) && buy::InTeamList(*item,team);
}

// GameUI 5B9040 indexes nine independent positions per team and group.
// The host retains its catalog order before editing and after Default.
// An explicitly empty position must survive reload and server filtering.
struct Group {
    Slots slots{};
    bool edited{};
    bool operator==(const Group&) const=default;
};
struct Order {
    std::array<std::array<Group,9>,2> teams{};
    const Slots* Edited(int team,int category) const {
        if (!Valid(team,category)) return nullptr;
        const auto& group=teams[team-1][category-1];
        return group.edited?&group.slots:nullptr;
    }
    void Reset(int team,int category) {
        if (Valid(team,category)) teams[team-1][category-1]={};
    }
    bool operator==(const Order&) const=default;
};

struct Profile {
    Order order;
    std::vector<Id> known,owned;
    Profile() {
        for (const auto& item:buy::Catalog()) if (Collectible(item)) known.push_back(item.id);
        owned=known;
    }
    bool Owns(Id id) const {return std::find(owned.begin(),owned.end(),id)!=owned.end();}
    bool Allows(Row item,int team,int category) const {
        return Matches(item,team,category) && (!buy::IsWeapon(*item) || Owns(item->id));
    }
    Slots Page(const Order& draft,int team,int category) const {
        if (const auto* slots=draft.Edited(team,category)) return *slots;
        Slots page{};
        unsigned n=0;
        for (const auto& item:buy::Catalog()) if (Allows(&item,team,category)) {
            page[n++]=item.id;
            if (n==page.size()) break;
        }
        return page;
    }
    bool Assign(Order& draft,int team,int category,int position,Id id) const {
        if (!Valid(team,category) || position<0 || position>=PageSize ||
            (id && !Allows(buy::Find(id),team,category))) return false;
        auto& group=draft.teams[team-1][category-1];
        if (!group.edited) group={Page(draft,team,category),true};
        // Host reorder policy. Moving a weapon already on the page swaps
        // the two positions so every configured shortcut stays reachable.
        if (id) {
            const auto found=std::find(group.slots.begin(),group.slots.end(),id);
            if (found!=group.slots.end()) *found=group.slots[position];
        }
        group.slots[position]=id;
        return true;
    }
    bool Accepts(const Order& draft) const {
        for (int side:{1,2}) for (int category=1;category<=9;++category) {
            const auto& group=draft.teams[side-1][category-1];
            if (!group.edited) continue;
            if (!Category(category)) return false;
            for (auto it=group.slots.begin();it!=group.slots.end();++it)
                if (*it && (!Allows(buy::Find(*it),side,category) ||
                    std::find(group.slots.begin(),it,*it)!=it)) return false;
        }
        return true;
    }
    bool operator==(const Profile&) const=default;
};

// Stable host purchase IDs only. Catalog membership is independent of
// temporary world pickups, the equipped weapon and the server's quote.
inline constexpr std::size_t MaxBytes=16384;
inline std::string Field(int team,int category) {
    return std::to_string(team)+"."+std::to_string(category);
}
inline std::string Encode(const Profile& data) {
    std::string out="Warehouse 3\nknown";
    auto append=[&](Id n) {out+=' ';out+=std::to_string(n);};
    for (auto id:data.known) append(id);
    out+="\nowned";
    for (auto id:data.owned) append(id);
    for (int side:{1,2}) for (int category:Groups) {
        out+='\n';
        out+=Field(side,category);
        if (const auto* slots=data.order.Edited(side,category))
            for (auto id:*slots) append(id);
    }
    out+="\nend\n";
    return out;
}
enum class DecodeResult { Valid, Update, Damaged, Newer };
inline DecodeResult Decode(std::string_view text,Profile& destination) {
    if (text.size()>MaxBytes) return DecodeResult::Damaged;
    const auto original=text;
    if (!text.starts_with("Warehouse ")) return DecodeResult::Damaged;
    text.remove_prefix(10);
    unsigned version{};
    const auto header=std::from_chars(text.data(),text.data()+text.size(),version);
    if (header.ec!=std::errc{} || header.ptr==text.data()+text.size() || *header.ptr!='\n' || !version)
        return DecodeResult::Damaged;
    if (version>3) return DecodeResult::Newer;
    text.remove_prefix(header.ptr-text.data()+1);
    auto read=[&](std::string_view key,auto accept) {
        const auto end=text.find('\n');
        if (end==text.npos || !text.starts_with(key) || end<key.size()) return false;
        auto line=text.substr(key.size(),end-key.size());
        text.remove_prefix(end+1);
        while (!line.empty()) {
            if (line.front()!=' ') return false;
            line.remove_prefix(1);
            Id n{};
            const auto parsed=std::from_chars(line.data(),line.data()+line.size(),n);
            if (parsed.ec!=std::errc{}) return false;
            line.remove_prefix(parsed.ptr-line.data());
            accept(n);
        }
        return true;
    };
    Profile next;
    if (version>=2) {
        // Persist explicit omissions. Only newly catalogued weapons are
        // automatically granted. Unknown and retired IDs are discarded.
        std::vector<Id> missing;
        if (!read("known",[&](Id id) {
            if (next.Owns(id) && std::find(missing.begin(),missing.end(),id)==missing.end())
                missing.push_back(id);
        }) || !read("owned",[&](Id id) {std::erase(missing,id);})) return DecodeResult::Damaged;
        for (auto id:missing) std::erase(next.owned,id);
    }
    if (version<3) {
        if (!read("menu",[](Id){})) return DecodeResult::Damaged;
        for (int category=1;category<=9;++category) {
            std::array<int,2> positions{};
            if (!read(std::to_string(category),[&](Id id) {
                const auto* item=buy::Find(id);
                for (int side:{1,2}) {
                    auto& n=positions[side-1];
                    if (n==PageSize || !next.Allows(item,side,category)) continue;
                    auto& group=next.order.teams[side-1][category-1];
                    if (std::find(group.slots.begin(),group.slots.end(),id)!=group.slots.end()) continue;
                    group.slots[n++]=id;
                    group.edited=true;
                }
            })) return DecodeResult::Damaged;
            for (int side:{1,2}) {
                auto& group=next.order.teams[side-1][category-1];
                if (group.slots==next.Page(Order{},side,category)) group={};
            }
        }
    } else {
        for (int side:{1,2}) for (int category:Groups) {
            int n=0;
            auto& group=next.order.teams[side-1][category-1];
            if (!read(Field(side,category),[&](Id id) {
                if (n<PageSize && id && next.Allows(buy::Find(id),side,category) &&
                    std::find(group.slots.begin(),group.slots.end(),id)==group.slots.end()) group.slots[n]=id;
                ++n;
            }) || (n!=0 && n!=PageSize)) return DecodeResult::Damaged;
            group.edited=n!=0;
        }
    }
    if (text!="end\n") return DecodeResult::Damaged;
    destination=std::move(next);
    return original==Encode(destination)?DecodeResult::Valid:DecodeResult::Update;
}
} // namespace csol::client::warehouse
