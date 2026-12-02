// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../scenario/bosses/teddy_blackhole_smoke.hpp"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace csol::balrog1_particles
{
using teddy_sparks::Vec3;
inline constexpr std::array<std::string_view,3> Sprites{
    "sprites/ef_balrog1.spr", "sprites/ef_balrog1_blue.spr", "sprites/ef_smoke_poison.spr"};
inline constexpr int RenderMode=5;
struct Emitter
{
    Vec3 origin{},velocity{};
    float spread{},size{300.f},growth{},life{1.2f};
    std::uint8_t sprite{},fps{14};
    bool Smoke() const noexcept {return sprite==2;}
    int Frames() const noexcept {return Smoke()?39:18;}
    int Count() const noexcept {return Smoke()?4:1;}
    float Interval() const noexcept {return Smoke()?.1f:.01f;}
};
inline std::optional<std::uint8_t> Identify(std::span<const std::uint8_t> bytes)
{
    for(std::uint8_t i=0;i<Sprites.size();++i)
        if(bytes.size()>Sprites[i].size() && bytes[Sprites[i].size()]==0 &&
            std::string_view(reinterpret_cast<const char*>(bytes.data()),Sprites[i].size())==Sprites[i])return i;
    return {};
}
// MP10FF0710 ->11493800, consumed by client02AA54A0. Only the exact
// original owner-zero B1 payloads are accepted; coordinate transport is host eighths.
inline std::optional<Emitter> Read(std::span<const std::uint8_t> bytes)
{
    const auto sprite=Identify(bytes);
    if(!sprite || bytes.size()!=Sprites[*sprite].size()+64)return {};
    std::size_t at=Sprites[*sprite].size()+1;
    const auto byte=[&]{return bytes[at++];};
    const auto word=[&]{const unsigned low=byte();return low|unsigned(byte())<<8;};
    const auto integer=[&]{const std::uint32_t low=word();return low|std::uint32_t(word())<<16;};
    const auto scalar=[&]{return std::bit_cast<float>(integer());};
    Emitter e;e.sprite=*sprite;
    if(word()!=0)return {};
    for(auto* vector:{&e.origin,&e.velocity})for(float& v:*vector)
        v=float(std::bit_cast<std::int16_t>(std::uint16_t(word())))*.125f;
    if(word()!=e.Count() || scalar()!=e.Interval())return {};
    e.life=scalar();
    if(e.life!=(e.Smoke()?1.3f:1.2f) || integer()!=(e.Smoke()?0x34u:0x30u))return {};
    if(byte()!=(e.Smoke()?2u:0u))return {};
    e.fps=byte();
    if((e.Smoke()?(e.fps<5||e.fps>10):e.fps!=14) || byte()!=5)return {};
    for(unsigned expected:e.Smoke()?std::array<unsigned,4>{110,255,50,50}:std::array<unsigned,4>{230,255,210,210})
        if(byte()!=expected)return {};
    e.spread=scalar();e.size=scalar();const float gravity=scalar(),fade=scalar();e.growth=scalar();
    if(!std::isfinite(e.spread)||!std::isfinite(e.size)||!std::isfinite(e.growth))return {};
    if(e.Smoke())
    {
        if(e.spread< -25.f||e.spread>25.f||e.size<20.f||e.size>25.f||
            e.growth<1.f||e.growth>2.f||gravity!=.08f||fade!=1.f)return {};
    }
    else if(e.spread!=0.f||e.size!=300.f||e.growth!=0.f||gravity!=0.f||fade!=3.5f)return {};
    if(integer()!=0u||integer()!=0u)return {};
    return at==bytes.size()?std::optional{e}:std::nullopt;
}
struct Particle : teddy_sparks::Particle
{
    Vec3 lastPosition{};
    float initialSize{},fade{},life{},lastUpdate{};
    int internalFlags{};
    std::uint8_t fps{};
};
template<class Random>
Particle Spawn(const Emitter& e,float emitterTime,float born,Random& random)
{
    Particle p;p.origin=p.lastPosition=e.origin;
    for(unsigned i=0;i<3;++i)p.velocity[i]=random(-1.f,1.f)*e.spread+e.velocity[i];
    random(1.f,1.5f); // Original factory consumes mass; this sprite's damping stays1.
    p.born=born;p.die=emitterTime+e.life;p.life=e.life;
    p.initialSize=p.size=e.size;p.growth=e.growth;p.alpha=e.Smoke()?110.f:230.f;
    p.color=e.Smoke()?std::array<std::uint8_t,3>{255,50,50}:std::array<std::uint8_t,3>{255,210,210};
    p.gravity=e.Smoke()?.08f:0.f;p.fade=e.Smoke()?1.f:3.5f;
    p.sprite=e.sprite;p.fps=e.fps;p.internalFlags=e.Smoke()?0x20:0;p.rotationVelocity=e.Smoke()?.2f:0.f;
    return p;
}
// Original internal20 branch01DE2210. The B1 caller has extraFlags0,
// damping1 and gravity.08; no additional impact effects are installed.
template<class World>
void Collide(Particle& p,float now,float previousTime,float gravity,World& world)
{
    if(!p.internalFlags)return;
    p.lastUpdate=now;
    const auto trace=world(2,p.lastPosition,p.origin,10,-1);
    if(trace.fraction!=1.f)
    {
        for(float& v:p.velocity)v=.6f*v;
        const float speed=static_cast<float>(std::sqrt(static_cast<double>(
            (p.velocity[0]*p.velocity[0]+p.velocity[1]*p.velocity[1])+p.velocity[2]*p.velocity[2])));
        if(speed<10.f){p.internalFlags=0;p.velocity={};p.rotationVelocity=0;p.origin=trace.endPosition;}
        const float delta=now-previousTime;
        p.origin=teddy_blackhole_smoke::VectorMA(p.lastPosition,delta*trace.fraction,p.velocity);
        float damping=.5f;
        const float acceleration=((-delta)*gravity)*p.gravity;
        if(trace.normal[2]>.9f && !(0.f<p.velocity[2]) && !(p.velocity[2]<acceleration*3.f))
        {p.velocity={};p.rotationVelocity=0;p.internalFlags=0;damping=0.f;}
        if(damping!=0.f)
        {
            const float dot=(trace.normal[0]*p.velocity[0]+trace.normal[1]*p.velocity[1])+trace.normal[2]*p.velocity[2];
            const float reflection=static_cast<float>(static_cast<double>(dot)*-2.0);
            p.velocity=teddy_blackhole_smoke::VectorMA(p.velocity,reflection,trace.normal);
        }
        if(damping!=1.f){for(float& v:p.velocity)v=damping*v;p.roll*=.9f;}
    }
    p.lastPosition=p.origin;
}
template<class World>
bool Tick(Particle& p,float now,float previousTime,float gravity,int frames,World& world)
{
    if(frames!=(p.sprite==2?39:18)||!std::isfinite(now)||!std::isfinite(previousTime)||
        !std::isfinite(gravity)||now<p.born)return false;
    const float age=now-p.born;
    if(p.die-now<=.5f && p.alpha>0.f)p.alpha-=age*.1f;
    if(p.alpha<0.f){p.alpha=0;p.die=now;}
    const float animation=age*float(p.fps)+0.f;
    if(!std::isfinite(animation)||animation>=2147483648.f)return false;
    p.frame=static_cast<int>(animation)%frames;
    p.size=p.initialSize+age*(p.growth*30.f);
    if(p.size<.0001f)p.die=now;
    p.alpha=(p.sprite==2?110.f:230.f)-(p.fade*30.f)*age;
    if(p.alpha<1.f)p.die=now;
    if(p.rotationVelocity!=0.f)
    {
        const float speed=static_cast<float>(std::sqrt(static_cast<double>(p.rotationVelocity*p.rotationVelocity)));
        p.roll=1.f+(age*(speed*30.f))*p.rotationVelocity;
    }
    const float delta=now-previousTime;const float acceleration=((-delta)*gravity)*p.gravity;
    for(unsigned i=0;i<3;++i)p.origin[i]+=p.velocity[i]*delta;
    p.velocity[2]+=acceleration;
    Collide(p,now,previousTime,gravity,world);
    if(p.alpha<0.f)p.alpha=0;
    return p.die==0.f||now<p.die;
}
}
