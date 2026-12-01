// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace csol::balrog
{
enum class Family : std::uint8_t { Balrog1, Balrog3, Balrog5, Balrog7, Balrog9 };
enum class Variant : std::uint8_t { Base, B, Zhc, WorldChampion, Season24, Season26 };
enum class DamageMode : std::uint8_t { Normal, Zombie, Scenario };

// Catalog identity and the exact original class/property identity. This table
// intentionally contains no guessed ammunition, damage, or attack behavior.
// IDs and names come from item-identity.json; attack slots and constructors
// are recorded in docs/2026-11-30_接入-炎魔系列武器-report.md.
struct Identity
{
    Family family;
    Variant variant;
    std::uint16_t itemId;
    // Balrog-1/3/5/7 are firearm weapon IDs. Balrog-9 is a knife-helper item
    // selected through native knife ID 29, so its item ID must never be sent
    // as an active weapon ID.
    std::uint16_t originalWeaponId;
    std::string_view weaponName;
    // For firearms this is the registry classname. For Balrog-9 it is the
    // original helper RTTI name; empty means the variant wrapper is unproven.
    std::string_view runtimeClass;
    std::string_view propertyRtti;
    // Base rows point to constructors; derived rows point to lazy property
    // factories. They are evidence addresses, never callable host pointers.
    std::uint32_t propertyEntryVa;
};

// Default values from the SHA-pinned MP constructors. The B/ZHC factories call
// the corresponding base constructor without numeric overrides. Y24S3 applies
// four setters after that construction; see variant-property-factories evidence.
struct BaseProperties
{
    std::array<float, 3> damage{}; // normal, zombie, scenario
    float rangeModifier{};
    float cycleTime{};
    float reloadTime{};
    // Some weapons obtain these from a virtual method / WeaponMgr rather
    // than their property object. Uncaptured fields must not become zero.
    std::optional<float> penetration;
    std::optional<float> distance;
    std::array<float, 4> spread{}; // jump, move, duck, stand
    std::array<float, 4> kickBack{};

    // Balrog-1 BCS / poison properties.
    float bcsRadius{};
    float bcsTick{};
    std::array<float, 3> bcsDot{};
    float effectLife{};
    float effectSize{};
    float effectScaleSpeed{};
    float accuracyMax{};
    float accuracyMin{};
    std::array<float, 2> accuracyMods{};

    // Balrog-3 BCS and zoom properties.
    float bcsLimit{};
    std::array<float, 3> bcsDamage{};
    float accuracy{};
    float accuracyDiv{};
    float accuracyAdd{};
    float accuracyLimit{};
    float bcsAccuracyAdd{};
    float bcsAccuracyLimit{};
    float bcsCycleTime{};
    std::array<float, 4> bcsSpread{};
    float zoomFov{};
    std::array<std::array<float, 7>, 4> kickBackByPosture{};

    // Balrog-5 stack and zoom properties.
    float normalFov{};
    float maxSpeedZoom{};
    float maxStackLevel{};
    float stackInterval{};
    float cycleTimeZoom{};
    std::array<std::array<float, 7>, 3> extraDamage{};
    std::array<float, 4> stackAccuracy{};
    std::array<float, 10> stackSpread{};
    std::array<std::array<float, 7>, 5> stackKickBackByPosture{};

    // Balrog-7 charge explosion and enhancement properties.
    std::array<float, 3> explosionDamage{};
    std::array<float, 3> explosionRadius{};
    std::array<float, 2> explosionChargeRange{};
    float zoomRangeModifier{};
    std::array<float, 4> balrog7Accuracy{};
    std::array<float, 10> balrog7Spread{};
    std::array<float, 5> zoomKickBack{};
    std::array<std::array<float, 7>, 5> kickBackByPosture7{};
    std::array<std::array<float, 9>, 3> enhancedDamage{};
};

inline constexpr BaseProperties Balrog1Base{
    .damage={46.f,74.f,175.f}, .rangeModifier=.81f, .cycleTime=.22f, .reloadTime=2.2f,
    .penetration=2.f, .distance=4096.f, .spread={1.5f,.25f,.115f,.13f}, .kickBack={2.f},
    .bcsRadius=135.f, .bcsTick=10.f, .bcsDot={1.f,30.f,85.f}, .effectLife=1.2f,
    .effectSize=300.f, .effectScaleSpeed=0.f, .accuracyMax=.95f, .accuracyMin=.57f,
    .accuracyMods={.315f,.375f}
};

inline constexpr BaseProperties Balrog3Base{
    .damage={27.f,40.f,105.f}, .rangeModifier=.84f, .cycleTime=.075f, .reloadTime=2.63f,
    .spread={.2f,0.f,0.f,.04f}, .bcsLimit=15.f, .bcsDamage={23.f,25.f,57.f},
    .accuracy=0.f, .accuracyDiv=220.1f, .accuracyAdd=.4f, .accuracyLimit=.75f, .bcsAccuracyAdd=.47f,
    .bcsAccuracyLimit=.7f, .bcsCycleTime=.055f, .bcsSpread={.23f,0.f,0.f,.05f}, .zoomFov=65.f,
    .kickBackByPosture={{{.9f,.475f,.35f,.0425f,5.f,3.f,6.f},
        {.5f,.275f,.2f,.03f,3.f,2.f,10.f},
        {.225f,.15f,.1f,.015f,2.f,1.f,10.f},
        {.27f,.177f,.127f,.023f,2.28f,1.27f,10.f}}}
};

// MP10FF7EFB..10FF7FDD -> TempEmit11493800, consumed by client02AA54A0.
// This is the message payload, not the complete BCS trace or particle runtime.
struct Balrog3BcsEmission
{
    std::string_view sprite{"sprites/balrog5stack.spr"};
    std::array<float, 3> origin{}, velocity{0.f, 0.f, 30.f};
    std::int32_t flags{0x30};
    std::int16_t owner{}, count{1};
    float interval{.01f}, life{.4f};
    std::array<std::uint8_t, 3> bytes{0, 10, 5};
    std::array<std::uint8_t, 4> alphaRgb{230, 255, 210, 210};
    // The seven trailing floats retain their original wire order. Their
    // complete particle-consumer semantics remain outside this data model.
    std::array<float, 7> tail{0.f, 10.f, 0.f, 5.5f, 3.f, 0.f, 0.f};
};

inline constexpr BaseProperties Balrog5Base{
    .damage={34.f,42.f,105.f}, .rangeModifier=.97f, .cycleTime=.125f, .reloadTime=2.7f,
    .zoomFov=65.f, .normalFov=90.f, .maxSpeedZoom=210.f, .maxStackLevel=5.f,
    .stackInterval=3.f,
    .cycleTimeZoom=.125f,
    .extraDamage={{{0.f,1.f,2.f,3.f,4.f,5.f,5.f},
        {0.f,1.f,3.f,5.f,7.f,9.f,9.f},
        {0.f,1.f,5.f,9.f,15.f,30.f,30.f}}},
    .stackAccuracy={0.f,230.f,.39f,1.5f},
    .stackSpread={0.f,.02f,.035f,.4f,.035f,.05f,0.f,.018f,0.f,.008f},
    .stackKickBackByPosture={{{1.2f,.5f,.23f,.15f,5.5f,3.5f,6.f},
        {1.f,.45f,.28f,.045f,3.75f,3.f,7.f},
        {.6f,.3f,.2f,.0125f,3.25f,2.f,7.f},
        {.65f,.35f,.25f,.015f,3.5f,2.25f,7.f},
        {.4f,.35f,.15f,.01f,3.5f,1.5f,8.f}}}
};

inline constexpr BaseProperties Balrog7Base{
    .damage={36.f,36.f,51.f}, .rangeModifier=.97f, .cycleTime=.115f, .reloadTime=3.8f,
    .penetration=3.f, .zoomFov=65.f, .normalFov=90.f, .maxSpeedZoom=200.f,
    .explosionDamage={105.f,400.f,500.f}, .explosionRadius={85.f,125.f,140.f},
    .explosionChargeRange={7.f,11.f}, .zoomRangeModifier=.98f,
    .balrog7Accuracy={.24f,190.f,.3f,.9f},
    .balrog7Spread={.021f,0.f,.05f,.2f,.035f,.03f,.01f,.02f,.02f,.01f},
    .zoomKickBack={.6f,.2f,.08f,0.f,2.f},
    .kickBackByPosture7={{{1.5f,.55f,.3f,.3f,6.f,5.f,5.f},
        {1.1f,.3f,.2f,.06f,4.f,2.5f,8.f},
        {.75f,.1f,.1f,.018f,3.5f,1.2f,9.f},
        {.8f,.2f,.18f,.02f,3.2f,2.25f,7.f},
        {.6f,.2f,.08f,0.f,2.f,.2f,10.f}}},
    .enhancedDamage={{{0.f,.5f,1.f,1.5f,2.f,3.f,3.f,3.f,3.f},
        {0.f,5.f,10.f,15.f,20.f,25.f,25.f,25.f,25.f},
        {0.f,10.f,20.f,30.f,40.f,50.f,50.f,50.f,50.f}}}
};

inline constexpr BaseProperties Balrog7Season24 = [] {
    auto properties = Balrog7Base;
    // 112FDDEE/112FDE04/112FDE1A/112FDE30, offsets 70/A8/118/150.
    properties.damage[2] = 855.f;
    properties.damage[1] = 230.f;
    properties.explosionDamage[2] = 680.f;
    properties.explosionDamage[1] = 500.f;
    return properties;
}();

constexpr const BaseProperties* BaseStats(Family family)
{
    switch (family)
    {
    case Family::Balrog1: return &Balrog1Base;
    case Family::Balrog3: return &Balrog3Base;
    case Family::Balrog5: return &Balrog5Base;
    case Family::Balrog7: return &Balrog7Base;
    case Family::Balrog9: return nullptr;
    }
    return nullptr;
}

constexpr const BaseProperties* PropertiesFor(const Identity& identity)
{
    if (identity.variant == Variant::Season24)
        return identity.family == Family::Balrog7 ? &Balrog7Season24 : nullptr;
    if (identity.variant == Variant::Base || identity.variant == Variant::B || identity.variant == Variant::Zhc)
        return BaseStats(identity.family);
    return nullptr;
}

// Damage selection from the replayed constructors is safe only for entries
// whose own property constructor has been verified. The caller still applies
// the engine hitgroup/range/penetration rules in its authoritative attack path.
constexpr std::optional<float> BaseDamage(const Identity& identity, DamageMode mode)
{
    const auto* properties = PropertiesFor(identity);
    if (!properties || static_cast<std::uint8_t>(mode) > static_cast<std::uint8_t>(DamageMode::Scenario))
        return std::nullopt;
    return properties->damage[static_cast<std::size_t>(mode)];
}

inline constexpr std::array<Identity, 18> Identities{{
    {Family::Balrog1, Variant::Base, 517, 191, "balrog1", "weapon_balrog1", "Balrog1_prop", 0x10FED660},
    {Family::Balrog1, Variant::B, 685, 244, "balrog1b", "weapon_balrog1b", "Balrog1B_prop", 0x10FF3BE0},
    {Family::Balrog1, Variant::Zhc, 9474, 673, "balrog1zhc", "weapon_balrog1zhc", "Balrog1_ZHC_prop", 0x10FEFDC0},
    {Family::Balrog3, Variant::Base, 532, 195, "balrog3", "weapon_balrog3", "Balrog3_prop", 0x10FF45D0},
    {Family::Balrog3, Variant::B, 686, 245, "balrog3b", "weapon_balrog3b", "Balrog3B_prop", 0x10FF8460},
    {Family::Balrog3, Variant::Zhc, 9475, 674, "balrog3zhc", "weapon_balrog3zhc", "Balrog3_ZHC_prop", 0x10FF76E0},
    {Family::Balrog5, Variant::Base, 482, 177, "balrog5", "weapon_balrog5", "Balrog5_prop", 0x10FF9630},
    {Family::Balrog5, Variant::B, 687, 243, "balrog5b", "weapon_balrog5b", "Balrog5B_prop", 0x10FFDC90},
    {Family::Balrog5, Variant::Zhc, 9476, 675, "balrog5zhc", "weapon_balrog5zhc", "Balrog5_ZHC_prop", 0x10FFCB70},
    {Family::Balrog7, Variant::Base, 466, 172, "balrog7", "weapon_balrog7", "BALROG7_prop", 0x10FFEE00},
    {Family::Balrog7, Variant::B, 688, 242, "balrog7b", "weapon_balrog7b", "Balrog7B_prop", 0x11003C10},
    {Family::Balrog7, Variant::Zhc, 9477, 676, "balrog7zhc", "weapon_balrog7zhc", "BALROG7_ZHC_prop", 0x11002CE0},
    {Family::Balrog7, Variant::Season24, 9108, 589, "y24s3balrog7", "weapon_y24s3balrog7", "Y24S3BALROG7_prop", 0x112FDCC0},
    {Family::Balrog9, Variant::Base, 504, 29, "balrog9", "CKnifeHelperBalrog9", "BALROG9_prop", 0x10D280A0},
    {Family::Balrog9, Variant::B, 689, 29, "balrog9b", "", "", 0},
    {Family::Balrog9, Variant::WorldChampion, 930, 29, "balrog9wc", "", "", 0},
    {Family::Balrog9, Variant::Zhc, 9484, 29, "balrog9zhc", "CKnifeHelperBalrog9Zhc", "BALROG9_ZHC_prop", 0x10D2BD50},
    {Family::Balrog9, Variant::Season26, 9649, 29, "y26s1balrog9", "CKnifeHelperY26S1Balrog9", "Y26S1BALROG9_prop", 0x110B2AE0},
}};

constexpr const Identity* FindCatalogItem(int itemId)
{
    for (const auto& entry : Identities)
        if (entry.itemId == itemId) return &entry;
    return nullptr;
}

constexpr const Identity* FindRuntimeClass(std::string_view name)
{
    for (const auto& entry : Identities)
        if (!entry.runtimeClass.empty() && entry.runtimeClass == name) return &entry;
    return nullptr;
}

// IDA vtable evidence proves both attack slots are shared within each of
// the four captured base/B/ZHC families. It does not merge separate property,
// spawn, animation, or cleanup identities.
constexpr bool SharesRifleAttackSlots(Family family)
{
    return family == Family::Balrog1 || family == Family::Balrog3 ||
        family == Family::Balrog5 || family == Family::Balrog7;
}
}
