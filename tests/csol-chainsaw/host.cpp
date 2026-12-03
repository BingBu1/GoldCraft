// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/weapons/chainsaw.hpp"
#include <bit>
#include <fstream>
#include <iostream>
#include <string>

int main(int argc,char** argv)
{
    if(argc!=2)return 2;
    std::ifstream in(argv[1]);if(!in)return 3;
    unsigned checks{},failures{},selectors{},recoils{};
    const auto check=[&](bool value,const char* label){++checks;if(!value){++failures;std::cerr<<label<<'\n';}};
    std::string kind;
    while(in>>kind) {
        if(kind=="S") {
            unsigned seed;int expected;in>>seed>>expected;
            check(csol::chainsaw::SwingBit(seed)==expected,"original right-click seed");
            check(csol::chainsaw::SwingBit(seed|0xa5c30000u)==expected,"original low-byte seed truncation");
            ++selectors;
        } else if(kind=="K") {
            int module,posture;std::int32_t shots;std::uint32_t pitch,yaw;
            std::array<int,6> random;std::array<std::uint32_t,4> expected;
            in>>module>>posture>>shots>>pitch>>yaw;
            for(auto& value:random)in>>value;
            for(auto& value:expected)in>>value;
            if(posture<0||posture>3)return 4;
            unsigned used{};
            const auto punch=csol::chainsaw::Recoil(
                {std::bit_cast<float>(pitch),std::bit_cast<float>(yaw)},shots,
                csol::chainsaw::Kicks[posture],[&]{return random.at(used++);});
            check(std::bit_cast<std::uint32_t>(shots)==expected[0],"original post-recoil count");
            check(std::bit_cast<std::uint32_t>(punch[0])==expected[1],"original recoil pitch bits");
            check(std::bit_cast<std::uint32_t>(punch[1])==expected[2],"original recoil yaw bits");
            check(used==expected[3],"original CRT stream consumption");
            ++recoils;
        } else return 5;
        if(!in)return 6;
    }
    check(selectors==256&&recoils==480,"complete original instruction vectors consumed");
    check(csol::chainsaw::Id==193&&csol::chainsaw::ItemId==518,"distinct original weapon/item identity");
    check(csol::chainsaw::Clip==200&&csol::chainsaw::Reserve==200&&
        csol::chainsaw::AmmoCost==300&&csol::chainsaw::AmmoBuyAmount==50,"actual ammunition consumers");
    for(int classification:{0,1,2,15,16,17,43,99})for(int skill:{0,999,1000,1001})for(bool same:{false,true}) {
        const bool original=(classification==2||classification==15||classification==17)&&
            !same&&(classification!=17||skill<1000);
        check(csol::chainsaw::ScenarioControl(classification,skill,same)==original,
            "damage-independent scenario control gate");
    }
    std::cout<<"{\"checks\":"<<checks<<",\"failures\":"<<failures
        <<",\"selectors\":"<<selectors<<",\"recoils\":"<<recoils<<"}\n";
    return failures?1:0;
}
