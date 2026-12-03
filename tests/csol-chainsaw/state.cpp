// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/weapons/chainsaw_state.hpp"
#include <bit>
#include <fstream>
#include <iostream>
#include <string>

namespace saw=csol::chainsaw;
static float Float(std::uint32_t bits){return std::bit_cast<float>(bits);}
static std::uint32_t Bits(float value){return std::bit_cast<std::uint32_t>(value);}

int main(int argc,char** argv)
{
    if(argc!=2)return 2;
    std::ifstream in(argv[1]);if(!in)return 3;
    std::string kind;unsigned checks{},cases{},failures{};
    while(in>>kind) {
        if(kind=="V") {
            unsigned offset,bits;in>>offset>>bits;bool found{};
            for(const auto& p:saw::Properties)if(p.offset==offset) {
                found=true;++checks;
                if(Bits(p.value)!=bits){++failures;std::cerr<<"property "<<offset<<"\n";}
            }
            if(!found){++failures;std::cerr<<"missing property "<<offset<<"\n";}
            continue;
        }
        int module,clip,phase,delay,mode,random,reserve,accepted;
        std::int32_t shots;std::uint32_t p,q,i,now;
        in>>module>>clip>>phase>>shots>>delay>>p>>q>>i>>now>>mode>>random>>reserve>>accepted;
        saw::State s{clip,phase,shots,delay!=0,Float(p),Float(q),Float(i)};
        saw::Effects e;
        if(kind=="P")e=saw::Primary(s,Float(now),mode,module==0);
        else if(kind=="S")e=saw::Secondary(s,Float(now),random);
        else if(kind=="I")e=saw::Idle(s,Float(now));
        else if(kind=="R")e=saw::Reload(s,Float(now),reserve,accepted!=0);
        else if(kind=="D")e=saw::Deploy(s);
        else if(kind=="H")e=saw::Holster();
        else return 4;
        const std::array<long long,12> actual{
            s.clip,s.phase,s.shots,s.delayFire,Bits(s.primary),Bits(s.secondary),Bits(s.idle),
            e.animation,e.playerAnimation,e.event1,e.event2,e.flags};
        for(std::size_t field=0;field<actual.size();++field) {
            long long expected;in>>expected;++checks;
            if(actual[field]!=expected) {
                ++failures;
                if(failures<=12)std::cerr<<"case "<<cases<<" "<<kind<<" module "<<module
                    <<" field "<<field<<" expected "<<expected<<" actual "<<actual[field]<<"\n";
            }
        }
        if(!in)return 5;
        ++cases;
    }
    std::cout<<"cases="<<cases<<" checks="<<checks<<" failures="<<failures<<"\n";
    return failures?1:0;
}
