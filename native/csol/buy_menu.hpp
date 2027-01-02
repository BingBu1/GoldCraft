// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "character_menu.hpp"
#include "weapons/melee_identity.hpp"
#include "../guest/cof/light_equipment.hpp"
#include "../guest/cof/arsenal.hpp"
#include <cstdint>
#include <span>
#include <vector>

namespace csol::buy {
inline constexpr char Message[]="CSOBuy";
inline constexpr std::size_t MessageBytes=16;
// GoldSrc retains downloads by path. Change this resource revision when the
// generated layout or required catalogue images change; the JSON schema is separate.
inline constexpr char R14PresentationResource[]="models/csol/buymenu_v25.json";
inline constexpr char R14EquipmentPresentationResource[]="models/csol/buymenu_v26.json";
inline constexpr char R14ArsenalPresentationResource[]="models/csol/buymenu_v27.json";
inline constexpr char R15PresentationResource[]="models/csol/buymenu_v28.json";
inline constexpr char PresentationResource[]="models/csol/buymenu_v31.json";
inline constexpr std::uint16_t PresentationRevision=31;
inline constexpr char R15EquipmentPresentationResource[]="models/csol/buymenu_v29.json";
inline constexpr char EquipmentPresentationResource[]="models/csol/buymenu_v32.json";
inline constexpr std::uint16_t EquipmentPresentationRevision=32;
inline constexpr char R15ArsenalPresentationResource[]="models/csol/buymenu_v30.json";
inline constexpr char ArsenalPresentationResource[]="models/csol/buymenu_v33.json";
inline constexpr std::uint16_t ArsenalPresentationRevision=33;
inline constexpr char R13PresentationResource[]="models/csol/buymenu_v22.json";
inline constexpr char R13EquipmentPresentationResource[]="models/csol/buymenu_v23.json";
inline constexpr char R13ArsenalPresentationResource[]="models/csol/buymenu_v24.json";
inline constexpr char PreviousPresentationResource[]="models/csol/buymenu_v19.json";
inline constexpr char PreviousEquipmentPresentationResource[]="models/csol/buymenu_v20.json";
inline constexpr char PreviousArsenalPresentationResource[]="models/csol/buymenu_v21.json";
inline constexpr char LegacyPresentationResource[]="models/csol/buymenu_v16.json";
inline constexpr char LegacyEquipmentPresentationResource[]="models/csol/buymenu_v17.json";
inline constexpr char LegacyArsenalPresentationResource[]="models/csol/buymenu_v18.json";
inline constexpr std::uint16_t LegacyEquipmentPresentationRevision=17, LegacyArsenalPresentationRevision=18;
enum class Kind:std::uint8_t {Capability,Begin,Item,End,Result};
enum class Result:std::uint8_t {Available,Unavailable,Insufficient,Success,Failed};
struct Packet {Kind kind{};std::uint16_t request{},id{};std::int32_t price{},balance{};Result result{};std::uint8_t team{};};
std::array<std::uint8_t,MessageBytes> Encode(const Packet& packet);
bool Decode(std::span<const std::uint8_t> bytes,Packet& packet);

// Capability.request was zero on older servers. Clients opt in by passing
// a nonzero request to csol_weapon_shop. Keep legacy CSOBuy at 16 bytes.
inline constexpr std::uint16_t ShopQuoteVersion = 1;
using OfferGroup = std::array<Packet,3>;
using BuyBytes = std::array<std::uint8_t,MessageBytes>;
bool EncodeOfferGroup(const OfferGroup& items,BuyBytes& bytes);
bool DecodeOfferGroup(std::span<const std::uint8_t> bytes,OfferGroup& items);
enum class WeaponSlot : std::uint8_t { ByCategory, Primary, Secondary, Melee };
// Authored provenance for custom reward pools; category/team tabs are UI data.
enum class WeaponSource : std::uint8_t { CounterStrike, Cof, Csol };
struct Item {
    std::uint16_t id;int category;const char* alias;const char* name;const char* image;int extendedPrice;
    WeaponSlot slot{WeaponSlot::ByCategory};
    WeaponSource source{WeaponSource::CounterStrike};
    // ItemGradeForMode[2] is a detail badge. ItemGrade is the independent
    // overall grade for the name foreground and the server purchase rule.
    std::int16_t scenarioGrade{-1};
    std::int16_t itemGrade{-1};
};
// Purchase IDs share a namespace with extended weapons. A high weapon ID is
// not an equipment-array index (the two CSOL knife bridges use 1022/1023).
constexpr bool IsStockEquipment(int id) { return id >= 1001 && id <= 1005; }
constexpr bool IsEquipment(int id) { return IsStockEquipment(id) || guest::cof::light::Find(id); }
constexpr bool IsAmmunition(int id) { return id == 2001 || id == 2002; }
constexpr bool IsWeapon(const Item& item) { return !IsEquipment(item.id) && !IsAmmunition(item.id); }
inline constexpr int NormalDifficulty = 2, NightmareDifficulty = 4;
inline constexpr int LegendaryGrade = 6, PaintGrade = 7, EpicGrade = 8;
inline constexpr int MysteryBoxCoinCost = 200;
constexpr bool IsDirectPurchaseItem(const Item& item)
{
    return item.source != WeaponSource::Csol ||
        (IsWeapon(item) &&
            (item.slot == WeaponSlot::Melee ? item.extendedPrice == 0 && melee::IsInventoryWeapon(item.id)
                                            : item.extendedPrice > 0 && !melee::IsInventoryWeapon(item.id)) &&
            item.itemGrade >= 0 && item.itemGrade <= EpicGrade && item.itemGrade != PaintGrade);
}
constexpr int MinimumPurchaseDifficulty(const Item& item)
{
    return item.source != WeaponSource::Csol ? 0 :
        (item.itemGrade == LegendaryGrade || item.itemGrade == EpicGrade) ? NightmareDifficulty : NormalDifficulty;
}
constexpr bool DirectPurchaseAllowed(const Item& item, int appliedDifficulty, bool classic = false)
{
    if (!IsDirectPurchaseItem(item)) return false;
    if (item.source != WeaponSource::Csol) return true;
    if (classic) return item.itemGrade != LegendaryGrade;
    return appliedDifficulty >= MinimumPurchaseDifficulty(item) && appliedDifficulty <= 7;
}
constexpr int RebuySlot(const Item& item)
{
    if (!IsWeapon(item)) return item.id == 1002 ? 1001 : int(item.id);
    if (item.slot == WeaponSlot::Melee) return 3;
    if (item.slot == WeaponSlot::Secondary) return 1;
    if (item.slot == WeaponSlot::Primary) return 2;
    return item.category == 1 ? 1 : 2;
}
constexpr int RebuyOrder(const Item& item)
{ return IsAmmunition(item.id) ? 2 : IsEquipment(item.id) ? 1 : 0; }
std::span<const Item> Catalog();
const Item* Find(int id);
const Item* Find(std::string_view alias);
struct WeaponInfoItem {
    unsigned itemId{};
    std::string name,description;
    std::optional<bool> table;
    std::array<std::string,10> values;
    std::array<int,3> grade{};
};
struct WeaponInfoPresentation {
    std::string priceLabel;
    std::array<std::string,10> attributeLabels;
    std::array<std::string,3> gradeLabels;
    MenuTexture background,divider;
    std::unordered_map<int,MenuTexture> grades;
    std::unordered_map<int,WeaponInfoItem> items;
    struct ScrollPresentation {
        MenuColors colors;
        std::array<MenuTexture,3> slider;
    } scroll;
};
struct Presentation {
    int width{},height{};
    bool normalizedLayout{};
    MenuRect root,listPanel,favoritePanel;
    std::string title,font;
    std::string listTitle,favoriteDescription;
    std::array<std::string,2> teamNames;
    float controlScale{0.625f};
    MenuRect info,previous,next,quit,account;
    MenuRect search{56,22,90,12},rebuy{219,281,150,25};
    std::array<MenuRect,2> teams{{{14,37,68,15},{82,37,70,15}}};
    std::array<MenuRect,8> favorites;
    std::array<MenuTexture,2> slotBackground;
    MenuTexture keyboard,favoriteBackground;
    std::array<MenuRect,10> slots;
    std::array<MenuTexture,9> frame;
    std::array<std::array<MenuTexture,3>,3> buttons;
    std::array<std::array<MenuTexture,3>,6> tabs;
    // Version 4 (current x64 client): ThreePicsButton btn_glow rebuy with the
    // #Cstrike_BuyMenuRebuy label, and an explicit TER/CT tab-group switch.
    std::string rebuyLabel;
    std::array<std::array<MenuTexture,3>,3> rebuyButtons;
    bool teamTabs{true};
    std::array<MenuTexture,3> close;
    MenuColors colors;
    std::unordered_map<int,MenuTexture> images;
    WeaponInfoPresentation weaponInfo;
};
using Favorites=std::array<std::uint16_t,8>;
Favorites ParseFavorites(std::string_view text);
std::string SerializeFavorites(const Favorites& favorites);
bool InTeamList(const Item& item,int team);
Presentation ParsePresentation(std::string_view json);
std::vector<std::string> Resources(const Presentation& presentation);
}
