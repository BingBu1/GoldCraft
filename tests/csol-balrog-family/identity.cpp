// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/weapons/balrog_family.hpp"
#include <bit>
#include <cstdio>
#include <string_view>

int main()
{
    using namespace csol::balrog;
    unsigned failures{};
    const auto check=[&](bool ok,const char* label){if(!ok){++failures;std::printf("FAIL %s\n",label);}};
    check(Identities.size()==18,"all non-Balrog11 catalog identities are listed");
    for(std::size_t i=0;i<Identities.size();++i)
    {
        const auto& entry=Identities[i];
        for(std::size_t j=0;j<i;++j)
            check(entry.itemId!=Identities[j].itemId,"item IDs are unique");
        check(FindCatalogItem(entry.itemId)==&entry,"catalog item lookup returns exact row");
        if(entry.family==Family::Balrog9)
        {
            check(entry.originalWeaponId==29,"Balrog9 uses the native knife wire identity");
            check((entry.variant==Variant::Base||entry.variant==Variant::Zhc||entry.variant==Variant::Season26)?
                entry.propertyEntryVa!=0:entry.propertyEntryVa==0,
                "only IDA-mapped knife-helper property constructors are claimed");
            check(PropertiesFor(entry)==nullptr,"knife helper never receives rifle properties");
        }
        else
        {
            check(entry.originalWeaponId>0&&entry.originalWeaponId<1024,
                "firearm item uses a valid extended weapon wire ID");
            check(!entry.runtimeClass.empty(),"firearm identity has a registry classname");
            check(entry.propertyEntryVa>=0x10000000u,
                "each firearm property constructor or factory has IDA function evidence");
            check(FindRuntimeClass(entry.runtimeClass)==&entry,"firearm class lookup returns exact row");
            check(PropertiesFor(entry)!=nullptr,
                "verified firearm factories expose their default properties");
        }
    }
    check(FindCatalogItem(554)==nullptr,"Balrog11 remains owned by existing implementation");
    check(FindRuntimeClass("weapon_balrog11")==nullptr,"Balrog11 classname is not claimed here");
    check(SharesRifleAttackSlots(Family::Balrog1)&&SharesRifleAttackSlots(Family::Balrog3)&&
        SharesRifleAttackSlots(Family::Balrog5)&&SharesRifleAttackSlots(Family::Balrog7),
        "IDA-confirmed shared rifle attack tables");
    check(!SharesRifleAttackSlots(Family::Balrog9),"knife helper is not routed as a rifle");

    constexpr Balrog3BcsEmission emission;
    check(emission.sprite=="sprites/balrog5stack.spr"&&emission.owner==0&&
        emission.count==1&&emission.flags==0x30,
        "Balrog-3 original TempEmit identity and header match instruction replay");
    check(std::bit_cast<unsigned>(emission.interval)==0x3c23d70a&&
        std::bit_cast<unsigned>(emission.life)==0x3ecccccd&&
        std::bit_cast<unsigned>(emission.velocity[2])==0x41f00000&&
        emission.velocity[0]==0.f&&emission.velocity[1]==0.f&&
        emission.bytes==std::array<std::uint8_t,3>{0,10,5}&&
        emission.alphaRgb==std::array<std::uint8_t,4>{230,255,210,210},
        "Balrog-3 original emitter timing, velocity and byte fields retain their bits");
    constexpr std::array<unsigned,7> tailBits{0,0x41200000,0,0x40b00000,0x40400000,0,0};
    for(std::size_t i=0;i<tailBits.size();++i)
        check(std::bit_cast<unsigned>(emission.tail[i])==tailBits[i],
            "Balrog-3 seven TempEmit trailing floats retain original order and bits");

    const auto* b1=PropertiesFor(*FindCatalogItem(517));
    const auto* b3=PropertiesFor(*FindCatalogItem(532));
    const auto* b5=PropertiesFor(*FindCatalogItem(482));
    const auto* b7=PropertiesFor(*FindCatalogItem(466));
    check(b1&&b3&&b5&&b7,"four exact base constructors have replayed properties");
    if(b1&&b3&&b5&&b7)
    {
        const auto bits=[](float value){return std::bit_cast<std::uint32_t>(value);};
        check(bits(b1->damage[0])==0x42380000u&&bits(b1->damage[1])==0x42940000u&&
            bits(b1->damage[2])==0x432f0000u,"Balrog-1 base damage matches constructor float bits");
        check(bits(b1->bcsRadius)==0x43070000u&&bits(b1->bcsDot[2])==0x42aa0000u,
            "Balrog-1 BCS constructor values match the replay");
        check(bits(b3->cycleTime)==0x3d99999au&&bits(b3->bcsCycleTime)==0x3d6147aeu&&
            bits(b3->bcsDamage[2])==0x42640000u,"Balrog-3 base/BCS constructor values match the replay");
        check(bits(b3->spread[0])==0x3e4ccccdu&&bits(b3->spread[3])==0x3d23d70au&&
            bits(b3->bcsSpread[0])==0x3e6b851fu&&bits(b3->bcsSpread[3])==0x3d4ccccdu,
            "Balrog-3 Jump/Stand spread values match the four IDA getter/property slots");
        check(bits(b5->extraDamage[2][4])==0x41700000u&&
            bits(b5->extraDamage[2][5])==0x41f00000u,"Balrog-5 scenario stack damage matches the replay");
        check(bits(b7->explosionDamage[1])==0x43c80000u&&
            bits(b7->explosionRadius[2])==0x430c0000u&&bits(b7->enhancedDamage[2][4])==0x42200000u,
            "Balrog-7 explosion and enhancement values match the replay");
        check(BaseDamage(*FindCatalogItem(517),DamageMode::Normal)==46.f&&
            BaseDamage(*FindCatalogItem(517),DamageMode::Zombie)==74.f&&
            BaseDamage(*FindCatalogItem(517),DamageMode::Scenario)==175.f,
            "mode selection reads the exact Balrog-1 constructor profile");
        check(BaseDamage(*FindCatalogItem(685),DamageMode::Normal)==46.f&&
            BaseDamage(*FindCatalogItem(9475),DamageMode::Scenario)==105.f,
            "B and ZHC factories retain the base constructor defaults");
        const auto* season=PropertiesFor(*FindCatalogItem(9108));
        check(season&&bits(season->damage[2])==0x4455c000u&&bits(season->damage[1])==0x43660000u&&
            bits(season->explosionDamage[2])==0x442a0000u&&bits(season->explosionDamage[1])==0x43fa0000u,
            "season factory applies all four original setters to their exact mode fields");
    }
    std::printf("Balrog identity catalog: %zu rows, %u failures\n",Identities.size(),failures);
    return failures?1:0;
}
