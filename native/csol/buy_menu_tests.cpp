// SPDX-License-Identifier: GPL-3.0-or-later
#include "buy_menu.hpp"
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <stdexcept>
namespace {
int checks{};
void Check(bool ok){++checks;if(!ok)throw std::runtime_error("buy menu contract failed");}

void CheckDirectOffers()
{
    using namespace csol::buy;
    Check(NormalDifficulty == 2 && NightmareDifficulty == 4 && LegendaryGrade == 6);
    Check(MysteryBoxCoinCost == 200);
    const auto* rifle = Find(112);
    Check(rifle && rifle->source == WeaponSource::Csol);
    for (int grade : {-1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9}) {
        for (int price : {-1, 0, 1, 32000}) {
            auto sample = *rifle;
            sample.itemGrade = grade;
            sample.scenarioGrade = grade == 6 ? 0 : 6;
            sample.extendedPrice = price;
            const bool priced = grade >= 0 && grade <= 8 && grade != 7 && price > 0;
            Check(IsDirectPurchaseItem(sample) == priced);
            for (int level = 0; level <= 8; ++level) {
                const int minimum = grade == 6 || grade == 8 ? 4 : 2;
                Check(DirectPurchaseAllowed(sample, level, true) == (priced && grade != 6));
                Check(DirectPurchaseAllowed(sample, level) ==
                    (priced && level >= minimum && level <= 7));
            }
        }
    }
    for (int id : {1001, 1002, 1003, 1004, 1005, 2001, 2002}) {
        auto disguised = *rifle;
        disguised.id = static_cast<std::uint16_t>(id);
        Check(!IsDirectPurchaseItem(disguised));
        Check(!DirectPurchaseAllowed(disguised, 0, true));
    }
    for (const auto& item : Catalog()) {
        const bool legendary = item.id == 692 || item.id == 725 || item.id == 726;
        Check(DirectPurchaseAllowed(item, 0, true) == !legendary);
        if (item.source == WeaponSource::Csol) Check(!DirectPurchaseAllowed(item, 0));
        for (int level = 1; level <= 7; ++level) {
            if (item.source != WeaponSource::Csol) {
                Check(MinimumPurchaseDifficulty(item) == 0 && DirectPurchaseAllowed(item, level));
                continue;
            }
            Check(item.itemGrade >= 0 && item.itemGrade <= 6 && (item.itemGrade == 6) == legendary);
            Check(DirectPurchaseAllowed(item, level) ==
                (level >= (legendary ? 4 : 2)));
        }
    }
    for (int id : {692,725,726}) {
        const auto* item = Find(id);
        Check(item && item->itemGrade == 6 && item->extendedPrice == 6100);
        Check(!DirectPurchaseAllowed(*item,3) && DirectPurchaseAllowed(*item,4));
    }
    const auto* water = Find("watergun");
    Check(water && Find(68) == water && water->category == 3 && water->extendedPrice == 2000 &&
          water->source == WeaponSource::Csol && water->scenarioGrade == 0 && water->itemGrade == 4);
    Check(!DirectPurchaseAllowed(*water,1) && DirectPurchaseAllowed(*water,2) && DirectPurchaseAllowed(*water,0,true));
    const auto* cannon = Find(144);
    Check(cannon && cannon->scenarioGrade == 4 && cannon->itemGrade == 5 && DirectPurchaseAllowed(*cannon,2));
    for (int id : {1020, 1021, 1022, 1023}) {
        const auto* knife = Find(id);
        Check(knife && knife->slot == WeaponSlot::Melee && knife->extendedPrice == 0 && IsDirectPurchaseItem(*knife));
        Check(!DirectPurchaseAllowed(*knife, 1) && DirectPurchaseAllowed(*knife, 2));
        Item invalid = *knife;
        invalid.extendedPrice = 1; Check(!IsDirectPurchaseItem(invalid));
        invalid.extendedPrice = -1; Check(!IsDirectPurchaseItem(invalid));
        invalid = *knife; invalid.slot = WeaponSlot::Primary; Check(!IsDirectPurchaseItem(invalid));
        invalid = *knife; invalid.id = 1024; Check(!IsDirectPurchaseItem(invalid));
        invalid = *knife; invalid.itemGrade = PaintGrade; Check(!IsDirectPurchaseItem(invalid));
    }
    for (int id : {45, 77, 59, 76}) {
        const auto* item = Find(id);
        Check(item && item->category == 5 && item->scenarioGrade == 0 && item->itemGrade == 2);
        Check(item->extendedPrice == (id == 45 || id == 77 ? 5750 : 7000));
        Check(!DirectPurchaseAllowed(*item, 1) && DirectPurchaseAllowed(*item, 2));
    }
}
}
int main(int argc,char** argv)
{
    using namespace csol::buy;
    if(argc!=2)return 2;
    try{
        CheckDirectOffers();
        for(const auto& item:Catalog()){
            Packet original{Kind::Item,65535,item.id,6100,std::numeric_limits<std::int32_t>::max(),Result::Available,2},decoded;
            auto bytes=Encode(original);Check(Decode(bytes,decoded));Check(decoded.request==65535&&decoded.id==item.id&&decoded.balance==original.balance&&decoded.price==6100);
        }
        struct Reward { int id; const char* alias; int slot, price; };
        constexpr Reward balrogRewards[]{
            {191, "balrog1", 1, 1500}, {244, "balrog1b", 1, 1500}, {195, "balrog3", 2, 4350}, {245, "balrog3b", 2, 4350},
            {177, "balrog5", 2, 6450}, {243, "balrog5b", 2, 6450}, {172, "balrog7", 2, 9000}, {242, "balrog7b", 2, 9000},
            {1020, "balrog9", 3, 0}, {1021, "balrog9b", 3, 0}
        };
        for (const auto& reward : balrogRewards) {
            const auto* item = Find(reward.alias);
            Check(item && Find(reward.id) == item && IsWeapon(*item) && item->extendedPrice == reward.price &&
                IsDirectPurchaseItem(*item) &&
                item->source == WeaponSource::Csol && RebuySlot(*item) == reward.slot);
        }
        Packet out{Kind::Result,7,144,10,20,Result::Success,2};const auto valid=Encode(out);
        for(std::size_t n=0;n<MessageBytes;++n)Check(!Decode({valid.data(),n},out));
        auto bad=valid;bad[0]=2;Check(!Decode(bad,out));bad=valid;bad[1]=9;Check(!Decode(bad,out));bad=valid;bad[14]=9;Check(!Decode(bad,out));bad=valid;bad[15]=3;Check(!Decode(bad,out));
        bad=valid;bad[9]=0x80;Check(!Decode(bad,out));bad=valid;bad[13]=0x80;Check(!Decode(bad,out));Check(out.request==7&&out.price==10&&out.balance==20);
        Check(Find(144)&&Find(144)->extendedPrice==4100);Check(Find(220)&&Find(220)->extendedPrice==30);Check(!Find(65535));
        std::ifstream stream(argv[1],std::ios::binary);const std::string json((std::istreambuf_iterator<char>(stream)),{});
        const auto p=ParsePresentation(json);Check(p.width==606&&(p.height==444||p.height==460));Check(p.slots[0].x==16&&p.slots[0].y==56&&p.slots[0].w==200&&p.slots[0].h==25);Check(p.images.contains(144)&&p.images.contains(220)&&p.images.contains(725)&&p.images.contains(726));
        if (p.images.contains(68)) {
            const auto& card = p.weaponInfo.items.at(68);
            Check(card.name == "高压水冲" && card.values[9] == "40");
        }
        for (const auto& [id, detail] : p.weaponInfo.items) {
            const auto* item = Find(id);
            if (item && item->itemGrade >= 0 && detail.grade[2] >= 0)
                Check(item->scenarioGrade == detail.grade[2]);
        }
        const auto resources=Resources(p);Check(resources.size()>20&&resources.front().starts_with("gfx/csol/buy/"));
        const auto reject=[&](std::string value){try{ParsePresentation(value);}catch(const std::exception&){return true;}return false;};
        auto changed=json;auto path=changed.find("gfx/csol/buy/");Check(path!=std::string::npos);changed.replace(path,13,"gfx/csol/../");Check(reject(changed));
        changed=json;const auto heightField="\"height\":"+std::to_string(p.height);const auto height=changed.find(heightField);Check(height!=std::string::npos);changed.replace(height,heightField.size(),"\"height\":240");Check(reject(changed));
        Check(reject("{}"));Check(reject(std::string(128*1024+1,' ')));
        std::cout<<"buy menu: "<<checks<<" checks passed\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<" after "<<checks<<" checks\n";return 1;}
}
