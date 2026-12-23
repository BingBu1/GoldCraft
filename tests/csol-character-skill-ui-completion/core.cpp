// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/client/character_skill_input.hpp"
#include <iostream>
#include <limits>
#include <set>
#include <source_location>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
int checks{};
void Check(bool value, std::source_location at=std::source_location::current())
{ ++checks; if(!value)throw std::runtime_error("skill UI core line "+std::to_string(at.line())); }
}
int SkillCoreTests()
{
    using namespace csol;
    using namespace skillgate;
    std::array<std::uint8_t,MessageBytes> bytes{};
    Snapshot read;
    for(unsigned subtype=0;subtype<=56;++subtype)for(unsigned flags=0;flags<256;++flags)
    {
        const Snapshot value{std::uint16_t(subtype),std::uint8_t(flags),0,0};
        const bool expected=subtype<=55 && (subtype||!flags) && !(flags&~31u) &&
            (!(flags&Ready)||!(flags&(Preparing|Blocked)));
        const auto before=bytes;
        Check(Encode(value,bytes)==expected);
        if(expected)
        { Check(Decode(bytes,read));Check(read.subtype==subtype&&read.flags==flags); }
        else Check(bytes==before);
    }
    const Snapshot base{19,Manual|Preparing,.5f,12};
    Check(Encode(base,bytes));
    const auto good=bytes;
    for(unsigned size=0;size<24;++size)
    {
        std::vector<std::uint8_t> body(good.begin(),good.end());body.resize(size);
        Check(Decode(body,read)==(size==12));
    }
    for(unsigned version=0;version<256;++version)
    { bytes=good;bytes[0]=std::uint8_t(version);Check(Decode(bytes,read)==(version==1)); }
    for(float invalid:{-1.0f,std::numeric_limits<float>::quiet_NaN(),
        std::numeric_limits<float>::infinity(),-std::numeric_limits<float>::infinity()})
        for(unsigned offset:{4u,8u})
        {
            bytes=good;const auto bits=std::bit_cast<std::uint32_t>(invalid);
            for(unsigned i=0;i<4;++i)bytes[offset+i]=std::uint8_t(bits>>(8*i));
            read=base;Check(!Decode(bytes,read));
            Check(read.subtype==19&&read.flags==(Manual|Preparing)&&read.prepareRemaining==.5f&&read.activeRemaining==12);
        }
    Check(!Valid({0,0,1,0}));Check(!Valid({0,0,0,1}));Check(!Valid({0,Manual,0,0}));
    Check(CanRequest({1,Manual|Ready|Active,0,5}));Check(!CanRequest({1,Ready,0,0}));
    Check(!CanRequest({1,Manual|Ready,0,std::numeric_limits<float>::quiet_NaN()}));
    Check(!CanRequest({1,Manual|Ready|128,0,0}));

    client::CharacterSkillInput input;
    Check(!input.OwnsKey()&&!input.Request(100,true));
    input.Observe({abilities::Operation::Cooldown,1,1,0},100);
    Check(!input.OwnsKey());
    input.Restore(abilities::Snapshot{1,10,9.99f,0},100);
    Check(input.OwnsKey()&&!input.Ready(100));Check(input.Ready(101));
    Check(!input.Request(101,false));Check(input.Request(101,true));
    Check(!input.Request(101.1,true));Check(input.Request(101.25,true));
    input.Observe({abilities::Operation::Cooldown,1,10,0},102);
    Check(!input.Request(103,true));Check(input.Request(112,true));
    input.Observe({abilities::Operation::Progress,1,.99f,0},113);
    Check(!input.Request(999,true));
    input.Observe({abilities::Operation::Progress,1,1,0},1000);
    Check(input.Request(1000,true));
    input.Observe({abilities::Operation::Cooldown,2,10,0},1001);Check(!input.OwnsKey());
    for(unsigned type:{10u,11u,13u,21u})
    { input.Restore(abilities::Snapshot{type,10,10,0},100);Check(input.OwnsKey()&&!input.Manual()&&!input.Request(101,true)); }
    input.Restore(abilities::Snapshot{1,10,10,0},100);
    input.Restore(Snapshot{1,Manual,0,0},100);
    Check(!input.Ready(100000)); // Local time cannot grant server authority.
    input.Restore(Snapshot{1,Manual|Preparing,.5f,0},101);
    Check(input.PrepareSeconds(101)==1&&input.PrepareSeconds(102)==0&&!input.Ready(102));
    input.Restore(Snapshot{1,Manual|Active,0,8},102);
    Check(input.ActiveSeconds(103)==7&&!input.Ready(10000));
    input.Restore(Snapshot{1,Manual|Active|Ready,0,8},104);
    Check(input.Ready(104)&&input.Request(104,true));
    input.Restore(Snapshot{1,Manual|Blocked,0,0},105);Check(!input.Request(106,true));
    input.ResetLife();Check(!input.OwnsKey());
    input.Restore(abilities::Snapshot{1,10,10,0},107);Check(!input.OwnsKey()&&!input.Request(108,true));
    input.Restore(Snapshot{1,Manual|Ready,0,0},108);Check(input.Request(108,true));
    input.Restore(abilities::Snapshot{2,10,10,0},109);Check(!input.OwnsKey());
    input.Restore(Snapshot{2,Manual|Ready,0,0},109);Check(input.Request(109,true));
    input.Restore(Snapshot{2,Manual|Active,0,std::numeric_limits<float>::max()},110);
    Check(input.ActiveSeconds(110)==86400&&input.ActiveSeconds(std::numeric_limits<double>::infinity())==0);
    input.Restore(Snapshot{},111);Check(!input.OwnsKey());
    input.Reset();input.Restore(abilities::Snapshot{1,10,10,0},112);Check(input.Request(112,true));
    input.Observe({abilities::Operation::Cooldown,1,0,0},113);Check(!input.OwnsKey());

    std::set<std::string> resources;
    for(const auto* path:abilities::DownloadResources)Check(resources.insert(path).second);
    Check(resources.size()==123);
    for(unsigned type=1;type<=55;++type)
    {
        const auto* family=abilities::ResourceFor(type);Check(family!=nullptr);
        Check(resources.contains(family->icon)&&resources.contains(family->background));
        if(family->key)Check(resources.contains(family->key));
        abilities::State state;Check(state.Restore({type,50,20,0}));
        const auto frame=state.Layout(1280,720,false);
        Check(frame.count==(family->key?3u:2u));
        Check(frame.quads[0].y==599&&frame.quads[0].height==30);
        state.Advance(10);Check(std::abs(state.Fraction()-.6f)<.00001f);
    }
    return checks;
}
