// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/weapons/sfsniper.hpp"
#include <array>
#include <bit>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <string>
using namespace csol::sfsniper;
int main(int argc,char** argv)
{
    if(argc!=2)return 2;
    std::ifstream in(argv[1]);if(!in)return 3;
    unsigned checks{},failures{},primary{},zoom{},shots{},defaults{};
    auto check=[&](bool ok,const char* label){++checks;if(!ok){++failures;std::cerr<<label<<'\n';}};
    const auto f=[](std::uint32_t v){return std::bit_cast<float>(v);};
    const auto b=[](float v){return std::bit_cast<std::uint32_t>(v);};
    const std::array<float,16> values{Defaults.damage,Defaults.damageZombie,Defaults.damageScenario,
        Defaults.penetration,Defaults.rangeMod,Defaults.aniShootTime,Defaults.cycleTime,
        Defaults.zoomFov1,Defaults.zoomFov2,Defaults.spreadNoZoom,Defaults.spreadJump,
        Defaults.spreadMove,Defaults.spreadBreak,Defaults.spreadDuck,Defaults.spreadStand,Defaults.kickBack};
    std::string kind;
    while(in>>kind) {
        if(kind=="D") {
            unsigned offset;std::uint32_t expected;in>>offset>>expected;
            if(offset<0x38||offset>0x380||offset%0x38)return 4;
            check(b(values.at(offset/0x38-1))==expected,"original default property bits");++defaults;
        } else if(kind=="P") {
            unsigned config,flags,expectedFire;std::uint32_t x,y,next,now,spread,cycle;
            in>>config>>flags>>x>>y>>next>>now>>expectedFire>>spread>>cycle;
            auto p=Defaults;
            if(config){p.cycleTime=1.625f;p.spreadJump=.75f;p.spreadMove=.125f;p.spreadBreak=.0625f;p.spreadDuck=.03125f;p.spreadStand=.015625f;}
            const bool fire=AttackDue(f(next),f(now));
            check(fire==bool(expectedFire),"original primary clock gate");
            if(fire) {
                check(b(Spread((flags&0x200)!=0,HorizontalSpeed(f(x),f(y)),(flags&0x4000)!=0,p))==spread,
                    "original movement spread bits and branch precedence");
                check(b(p.cycleTime)==cycle,"original primary cycle argument");
            }
            ++primary;
        } else if(kind=="Z") {
            int oldFov,expected;std::uint32_t view;in>>oldFov>>expected>>view;
            check(NextFov(oldFov)==expected,"original integer zoom cycle");
            check(b(float(NextFov(oldFov)))==view,"original view FOV bits");++zoom;
        } else if(kind=="S") {
            unsigned scoped;std::uint32_t spread,expected;in>>spread>>scoped>>expected;
            check(b(ShotSpread(f(spread),bool(scoped)))==expected,"original no-scope spread addition");++shots;
        } else return 5;
        if(!in)return 6;
    }
    check(defaults==16&&primary==576&&zoom==10&&shots==12,"complete original replay vectors consumed");
    std::cout<<"{\"checks\":"<<checks<<",\"failures\":"<<failures<<",\"primary\":"<<primary
        <<",\"zoom\":"<<zoom<<",\"shotSpread\":"<<shots<<"}\n";
    return failures?1:0;
}
