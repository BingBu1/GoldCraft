// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/scenario/core/classic_damage.hpp"
#include "../../native/csol/client/scenario/core/scenario_upgrades.hpp"
#include <array>
#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>

using namespace csol::scenario::classic;
namespace
{
int checks{};
void Check(bool result, int line)
{
    ++checks;
    if (!result)
    {
        std::cerr << "failure at line " << line << '\n';
        std::exit(1);
    }
}
#define CHECK(c) Check((c), __LINE__)

void Cases()
{
    using csol::client::ClassicPanelOrigin;
    using csol::client::ClassicRecoveryAlpha;
    CHECK(ClassicRecoveryAlpha(9.f,9.5f)==0 && ClassicRecoveryAlpha(9.25f,9.5f)==255);
    CHECK(ClassicRecoveryAlpha(9.0625f,9.5f)==159 && ClassicRecoveryAlpha(9.4375f,9.5f)==159);
    CHECK(!ClassicRecoveryAlpha(9.5f,9.5f) && !ClassicRecoveryAlpha(2.f,9.5f));
    const std::array<std::uint8_t,9> replay{27,4,1,0,0,112,66,1,0};
    CHECK(!RecoveryEvent(replay) && RecoveryEvent(std::span(replay).first(3)));
    CHECK(RecoveryEvent(std::array<std::uint8_t,3>{27,4,0}));
    CHECK(!RecoveryEvent(std::array<std::uint8_t,3>{27,4,2}));
    CHECK(!RecoveryEvent(std::span(replay).first(2)));
    CHECK(Recovery30(47.25f,100)==77.25f && Recovery30(65.5f,900)==335.5f);
    CHECK(Recovery30(99.25f,100)==100);
    for (int height : {360,480,600,720,768,900,1080,1440,2160})
    for (int ratio : {4,5,6,7})
    for (int step = 2; step<=8; ++step)
    {
        const int width = height * ratio / 3;
        const float scale = std::min({step*.25f,width/640.f,height/360.f});
        const auto [x0,y0] = ClassicPanelOrigin(width,height,{});
        CHECK(x0==width-210 && y0==height-205);
        const float left=width-174*scale, top=height-149*scale;
        const auto [x,y] = ClassicPanelOrigin(width,height,{left,top,170*scale,61*scale});
        CHECK(x>=0 && y>=0 && x==x0 && y<=y0 && y+85+6<=top);
        const auto [listX,listY] = ClassicPanelOrigin(width,height,{left,0,170*scale,height-88*scale});
        CHECK(listX>=0 && listX+204+6<=left && listY==y0);
    }
    static_assert(MaxHealth(1)==100 && MaxHealth(41)==900);
    static_assert(AttackPercent(1)==100 && AttackPercent(41)==500);
    static_assert(Price==3000 && Limit==41);
    for (int hp=1; hp<=Limit; ++hp)
    for (int attack=1; attack<=Limit; ++attack)
    {
        const Levels initial{hp,attack};
        const int maximum=MaxHealth(hp), percent=AttackPercent(attack);
        const std::array<std::uint8_t,8> packet{27,1,std::uint8_t(maximum),std::uint8_t(maximum>>8),
            std::uint8_t(percent),std::uint8_t(percent>>8),std::uint8_t(hp),std::uint8_t(attack)};
        const auto decoded=Decode(packet);
        CHECK(decoded && decoded->health==hp && decoded->attack==attack);
        for (std::size_t i=0;i<packet.size();++i)
        {
            CHECK(!Decode(std::span(packet).first(i)));
            auto bad=packet;
            bad[i]^=1;
            CHECK(!Decode(bad));
        }
        for (const auto field : {Stat::Health,Stat::Attack})
        {
            CHECK(!initial.Available(field,2999));
            const bool open=initial.Get(field)<Limit;
            CHECK(initial.Available(field,3000)==open);
            CHECK(initial.Available(field,32000)==open);
            auto levels=initial;
            float health=52.25f,cap=float(maximum);
            CHECK(levels.Upgrade(field,health,cap)==open);
            CHECK(levels.health==hp+(open && field==Stat::Health));
            CHECK(levels.attack==attack+(open && field==Stat::Attack));
            CHECK(health==(open && field==Stat::Health ? 72.25f : 52.25f));
            CHECK(cap==MaxHealth(levels.health));
        }
    }
    Levels invalid{0,42};
    CHECK(!invalid.Valid() && !invalid.Available(Stat::Health,32000));
    Levels levels;
    CHECK(!levels.Available(Stat(2),32000));
    float health=110,maximum=100;
    CHECK(levels.Upgrade(Stat::Health,health,maximum) && health==120 && maximum==120);
    CHECK(Damage(20,2)==22 && Damage(42,41)==210);
}

// Optional, independent observations from a locally supplied original.
// No executable, extracted data or disassembly is distributed with this test.
void Compare(const char* path)
{
    std::ifstream input(path);
    CHECK(input.good());
    int count{},sub{},hp{},atk{},cash{},action{},accepted{},after{},hpLevel{},atkLevel{};
    float current{},maximum{},damage{};
    std::uint32_t currentBits{},maxBits{},damageBits{};
    while (input >> sub >> hp >> atk >> cash >> current >> maximum >> damage >> action
                 >> accepted >> after >> hpLevel >> atkLevel >> currentBits >> maxBits >> damageBits)
    {
        ++count;
        Levels levels{hp,atk};
        CHECK((sub==0||sub==1||sub==4) && (action==0||action==1));
        const auto stat=action ? Stat::Attack : Stat::Health;
        const bool paid=levels.Available(stat,cash) && levels.Upgrade(stat,current,maximum);
        CHECK(paid==accepted && cash-(paid?Price:0)==after);
        CHECK(levels.health==hpLevel && levels.attack==atkLevel);
        CHECK(std::bit_cast<std::uint32_t>(current)==currentBits);
        CHECK(std::bit_cast<std::uint32_t>(maximum)==maxBits);
        CHECK(std::bit_cast<std::uint32_t>(Damage(damage,levels.attack))==damageBits);
    }
    CHECK(input.eof() && count>0);
    std::cout << "reference comparisons " << count << '\n';
}

#if defined(_M_IX86)
// Fixture only. Change the test thread's precision around one calculation,
// restoring it before calling the stream library or reporting a failure.
struct Precision
{
    unsigned short saved{};
    explicit Precision(unsigned short control)
    {
        unsigned short current;
        __asm fnstcw current
        saved = current;
        __asm fldcw control
    }
    ~Precision()
    {
        unsigned short restore = saved;
        __asm fldcw restore
    }
};
void CompareMedicine(const char* path)
{
    std::ifstream input(path);
    CHECK(input.good());
    int count{};
    unsigned short precision{};
    float health{},maximum{};
    std::uint32_t expected{};
    while (input >> precision >> maximum >> health >> expected)
    {
        CHECK(precision==0x27f || precision==0x37f || precision==0x7f);
        CHECK(maximum>=100 && maximum<=900 && health>0 && health<maximum);
        Precision mode(precision);
        CHECK(std::bit_cast<std::uint32_t>(Recovery30(health,maximum))==expected);
        ++count;
    }
    CHECK(input.eof() && count>0);
    std::cout << "medicine comparisons " << count << '\n';
}
void CompareWalls(const char* path)
{
    std::ifstream input(path);
    CHECK(input.good());
    int count{},attack{},manager{};
    unsigned short precision{};
    float base{},ratio{};
    std::uint32_t player{},monster{};
    while (input >> precision >> attack >> base >> ratio >> manager >> player >> monster)
    {
        CHECK(precision==0x27f || precision==0x37f || precision==0x7f);
        CHECK(attack>=1 && attack<=Limit && manager>=1 && manager<=Limit);
        float byPlayer{},byMonster{};
        {
            Precision mode(precision);
            byPlayer=Damage(base,attack,ratio);
            byMonster=MonsterWallDamage(base,ratio,manager);
        }
        CHECK(std::bit_cast<std::uint32_t>(byPlayer)==player);
        CHECK(std::bit_cast<std::uint32_t>(byMonster)==monster);
        ++count;
    }
    CHECK(input.eof() && count>0);
    std::cout << "wall comparisons " << count << '\n';
}
#endif
}
int main(int argc,char** argv)
{
    Cases();
    CHECK(Damage(20,11,0.5f)==20 && MonsterWallDamage(20,1.0f,6)==10);
    if (argc>=2) Compare(argv[1]);
#if defined(_M_IX86)
    if (argc>=3)
    {
        Precision extended(0x37f);
        Compare(argv[2]);
    }
    if (argc>=4) CompareWalls(argv[3]);
    if (argc>=5) CompareMedicine(argv[4]);
#endif
    std::cout << "level checks " << checks << '\n';
}
