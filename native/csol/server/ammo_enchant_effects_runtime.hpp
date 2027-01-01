// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ammo_enchant_effects.h"
#include "ammo_enchant_effects_config.hpp"
#include "ammo_enchant_effects_world.h"
#include "../scenario/monsters/wave_capacity.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <bitset>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace csol::scenario::enchant::fx::battle
{
using world::Event;
constexpr std::size_t Capacity = WaveMonsterCapacity + 2;
constexpr int Players = 32;
constexpr int Arc=1, Cryo=2, Acid=3, Blast=4, Gravity=5, Behead=6, Fury=7, Pact=8,
    Fire=9, Plague=10, Holy=11, Midas=12, Nano=13, Mark=14, Shock=15, Bounce=16,
    Pierce=17, Split=18, Execute=19, Finale=20, Overclock=21, Beam=22, Roulette=23, Bomb=24,
    LaserRound=int(EffectId::LaserRound), DeathRayRound=int(EffectId::DeathRayRound);
constexpr bool IsRay(int id) { return id==LaserRound || id==DeathRayRound; }
constexpr float Step=.25f;
using Source = Projectile;
using Stamp = std::uint64_t;

struct Point
{
    float x{}, y{}, z{};
    constexpr Point operator+(Point p) const { return {x+p.x,y+p.y,z+p.z}; }
    constexpr Point operator-(Point p) const { return {x-p.x,y-p.y,z-p.z}; }
    constexpr Point operator*(float v) const { return {x*v,y*v,z*v}; }
    constexpr float Dot(Point p) const { return x*p.x+y*p.y+z*p.z; }
    constexpr float Squared() const { return Dot(*this); }
    Point Unit() const { const float length=std::sqrt(Squared()); return length>.0001f ? *this*(1.f/length) : Point{}; }
    bool Finite() const { return std::isfinite(x) && std::isfinite(y) && std::isfinite(z); }
};
constexpr float Square(float n) { return n*n; }
inline Point Project(Point from, Point to, Point at)
{
    const auto v=to-from;
    const float length=v.Squared();
    return length>.0001f ? from+v*std::clamp((at-from).Dot(v)/length,0.f,1.f) : from;
}

struct Ref
{
    std::size_t index{};
    Stamp lease{};
    explicit operator bool() const { return lease && index < Capacity; }
    bool operator==(const Ref&) const = default;
};
enum class Kind : unsigned char { Ordinary, Elite, Boss, Siren, Reptile };
struct Target
{
    Ref ref;
    Kind kind{};
    Point at, foot, half;
    float hp{}, maximum{};
    int entity{};
    bool Ordinary() const { return kind == Kind::Ordinary; }
    bool Major() const { return !Ordinary() && kind != Kind::Elite; }
    float Ratio() const { return maximum>0 ? std::clamp(hp/maximum,0.f,1.f) : 1.f; }
    // Distance to the real box, so a hit on a tall boss's shoulder or a
    // projectile skimming a crawler does not miss an effect at its own point.
    Point Nearest(Point p) const
    {
        const Point d=p-at;
        return at+Point{std::clamp(d.x,-half.x,half.x),std::clamp(d.y,-half.y,half.y),
            std::clamp(d.z,-half.z,half.z)};
    }
};
struct Hero
{
    int index{}, life{}, money{}, capacity{};
    Point at, forward;
    float health{}, maximum{};
    explicit operator bool() const { return index>=1 && index<=Players && health>0; }
};
// Effects normally carry a fraction. Explicit HP ticks and executions
// already own their final amount and must never be scaled a second time.
enum class Measure : unsigned char { Fraction, Health };
struct Packet
{
    Source source;
    Ref victim;
    float damage{}, cap{};
    bool gib{}, head{}, pierce{}, execute{};
    Measure measure{Measure::Fraction};
};

namespace host
{
// The only boundary that sees GoldSrc handles. No pointer from a query is
// retained across a damage callback, player retirement or map transition.
bool Read(std::size_t index, Target& result);
bool Current(Ref ref, Target& result);
Hero Player(int index);
bool Alive(const Source& source, bool requireLiving);
float Random();
Point Stop(Point from, Point to);
bool Visible(Point from, Point to);
bool Damage(const Packet& damage);
void Impulse(Ref ref, Point velocity, bool launch);
void Effect(const Source&, Event, Point from, Point to, int start, int end, float radius, float duration);
void Feedback(int index, Cue cue);
void Experience(const Source& source, int amount);
bool Stamina(int index, float amount);
void Kick(int index, float seconds, float duration);
void Cleanse(int index);
void SpeedChanged(int index);
float Heal(int index, float health, float armor, float bonus, float cap);
void Decay(int index, float amount);
void Ammo(int index, int clip, int reserve, int weapon=0);
void Grenade(int index);
bool DropBag(int index, int coins);
void BloodPrice(int index, float amount);
bool HoldRage(int index,Stamp generation,int life);
bool Night();
bool Charging(Ref ref);
void Interrupt(Ref ref);
}

struct Channel
{
    Stamp generation{}, since{};
    int id{}, stacks{}, count{}, medicalTarget{}, medicalLife{};
    unsigned projectileIndex{};
    Stamp previousSerial{}, attempted{}, focusSerial{};
    std::array<Stamp,16> projectiles{};
    Ref combo{}, mark{};
    float gate{}, lastAttempt{-1.f}, chainUntil{}, pierceUntil{}, chargeAt{},
        shotAt{}, power{}, grenadeAt{}, reloadScale{1}, finalPushAt{};
    bool readyShown{};
};
struct Person
{
    std::array<Channel,2> hands{};
    float haste{}, hasteUntil{}, strike{}, strikeUntil{}, armorDelay{}, armorDrain{}, armorTick{},
        frenzyUntil{}, frenzyPower{}, escapeAt{}, maxBonus{};
    Stamp rageGeneration{};
    int strikeSlot{}, rageSlot{}, rageLife{};
    bool boosted{};
};
struct Pulse
{
    Source src;
    float until{}, next{}, perSecond{};
};
struct Curse
{
    Source src;
    float until{}, ratio{};
};
struct Push
{
    Source src;
    float end{}, damage{}, force{};
    Point direction;
    Ref previous{};
    int hops{};
};
struct TimedBomb
{
    Source src;
    float end{}, nextBeep{}, damage{};
    int generation{};
    bool mobile{}, yellow{};
};
struct Lethal
{
    Source src;
    bool direct{}, head{}, execute{}, gib{}, charged{}, recorded{};
    Bounty bounty;
};
struct Monster
{
    Stamp lease{};
    int frost{}, acid{}, surges{};
    float freeze{}, shock{}, frostUntil{}, frostSlow{}, cryoExposure{}, lit{}, markedLight{},
        nextAcid{}, coilUntil{}, cloudUntil{}, cloudSlow{}, statusUntil{}, slow{},
        burnFx{}, specialSlow{}, specialUntil{};
    Curse marked, charged, holy;
    float markPenalty{};
    Source frostOwner, coilOwner, poisonZone;
    float shatter{}, coilDamage{}, zoneBase{};
    Stamp zoneStamp{};
    Pulse fire, bleed, poison, melt, laserBurn, corroded;
    Push push;
    TimedBomb bomb;
    Lethal death;
    bool resolved{};
};
struct Contact
{
    Stamp serial{};
    Ref ref;
    Point point, direction;
    int count{};
    bool head{}, credited{};
};
struct RayPellet
{
    Point direction{}, end{};
    Ref first{};
    float horizontal{}, vertical{};
};
struct Shot
{
    Source src;
    Point origin, direction, end;
    Ref laserVictim{};
    std::array<RayPellet,ray::Capacity> rays{};
    unsigned rayCount{};
    float previousFire{};
    int passed{};
    bool impact{}, direct{}, wall{}, emitted{}, eligible{}, attempted{}, sweep{}, delayed{}, rewarded{};
    std::bitset<Capacity> traced{}, processed{};
    std::array<Contact,Capacity> contacts{};
    // Reuse fixed trace rows. A serial check invalidates untouched rows, even
    // when a shotgun is followed by a burst or a delayed rocket callback.
    void Begin(Source source, Point from)
    {
        rayCount=0; src=source; origin=from; laserVictim={}; direction={}; end={}; previousFire=0; passed=0;
        impact=direct=wall=emitted=attempted=sweep=delayed=rewarded=false;
        eligible=true; traced.reset(); processed.reset();
    }
};
struct HitPlan
{
    Target target;
    Point point, direction;
    Source src;
    float cap{}, armor{1};
    float brittleBonus{}, combined{}, component{};
    int pellets{1};
    bool bypass{}, gib{}, execute{}, jackpot{}, head{}, direct{}, critical{}, charged{}, stackOnly{};
};

enum class FieldKind : unsigned char { Empty, Hole, Gas, Burn, Plasma, NanoFog, Fragments };
struct Zone
{
    Source src;
    Stamp stamp{};
    FieldKind kind{};
    Point from, to;
    float start{}, end{}, next{}, visual{}, radius{}, damage{}, original{};
    int pulled{};
};
struct Area
{
    Source src;
    Point at;
    Ref skip;
    float radius{}, damage{}, cap{}, lift{}, execute{};
    bool falloff{}, gib{}, siege{};
    int spread{-1};
    float poison{};
};
struct Job
{
    bool splash{};
    union { Packet packet; Area area; };
    constexpr Job():packet{} {}
    constexpr explicit Job(const Packet& hit):packet(hit) {}
    constexpr explicit Job(const Area& field):splash(true),area(field) {}
};
// Damage is queued until original weapon, hit and death callbacks unwind.
// Area jobs expand one target at a time. This also bounds the number of
// possible responses to a wave-wide death sequence by the monster budget.
struct Jobs
{
    std::array<Job,Capacity*10+64> pending{};
    unsigned head{}, count{}, peak{};
    bool draining{};
    void Add(const Job& value)
    {
        if (count>=pending.size()) return;
        pending[(head+count)%pending.size()]=value;
        peak=std::max(peak,++count);
    }
};
struct FinalShot
{
    Source src;
    Point from, to;
    float radius{}, damage{};
};
struct FinalQueue
{
    // Same retention window as delayed projectile serials. Overload
    // recycles only this slot's oldest entry, never another player's.
    std::array<FinalShot,16> shots{};
    unsigned first{}, count{};
};
static_assert(Players*2<=std::numeric_limits<Stamp>::digits);
constexpr unsigned FinalIndex(int actor,int hand) { return (actor-1)*2+hand-1; }
// A delayed volley can hit the same lease in different callbacks, with
// unrelated shots interleaved. Keep the same per-hand 16-serial window
// as proc accounting. A recycled column clears contiguous bits only.
struct ArrivalHistory
{
    std::array<Stamp,16> serials{};
    std::array<Stamp,Capacity> leases{};
    std::array<std::uint16_t,Capacity> masks{};
    unsigned next{};
    bool Contains(Stamp serial,Ref ref) const
    {
        if (leases[ref.index]!=ref.lease) return false;
        const auto it=std::find(serials.begin(),serials.end(),serial);
        return it!=serials.end() && (masks[ref.index] & (1u<<(it-serials.begin())));
    }
    void Record(Stamp serial,Ref ref)
    {
        auto it=std::find(serials.begin(),serials.end(),serial);
        if (it==serials.end())
        {
            it=serials.begin()+(next++ % serials.size());
            if (*it)
            {
                const auto keep=std::uint16_t(~(1u<<(it-serials.begin())));
                for (auto& mask:masks) mask&=keep;
            }
            *it=serial;
        }
        if (leases[ref.index]!=ref.lease)
        {
            leases[ref.index]=ref.lease;
            masks[ref.index]=0;
        }
        masks[ref.index]|=std::uint16_t(1u<<(it-serials.begin()));
    }
};
struct State
{
    Policy policy;
    Stamp epoch{}, nextSerial{}, nextZone{};
    float now{};
    std::array<Person,Players+1> people{};
    std::array<Monster,Capacity> monsters{};
    std::array<Zone,8> holes{};
    std::array<Zone,16> gas{};
    std::array<Zone,48> fields{};
    std::array<Target,Capacity> live{};
    std::size_t liveCount{};
    bool scanned{};
    Jobs jobs;
    Stamp awaiting{};
    std::array<FinalQueue,Players*2> finals{};
    // nextSerial is global and never reset on disconnect or map reset.
    std::array<ArrivalHistory,Players*2> arrivals{};
};
inline State scene;
inline bool Session(Stamp epoch) { return epoch && epoch==scene.epoch && scene.policy.effects; }
inline bool Owner(const Source& src, bool living=false)
{
    return Session(src.epoch) && src.actor>0 && src.actor<=Players && src.slot &&
        host::Alive(src,living) && Session(src.epoch);
}
inline const Config& Rules() { return *scene.policy.effects; }
inline bool A(const Source& src) { return src.slot.level>=4 && src.slot.branch==1; }
inline bool B(const Source& src) { return src.slot.level>=4 && src.slot.branch==2; }
inline int Lv(const Source& src) { return src.slot.level; }
// Store dimensionless strength in pending fields. A secondary hit resolves
// it against its own victim at delivery, including wall-triggered blasts,
// burn transfers and kills. No shooter or first-victim damage is retained.
inline float Strength(const Source& src)
{ return Rules().power.Tier(Lv(src))*src.slot.powerMult; }

inline float ImpactWeight(int id)
{
    const auto& cfg=Rules();
    const auto& p=cfg.power;
    // Only the accepted direct hit gets this weight. Splash, fragments and
    // charged beams already have their own damage and must not inherit it.
    switch (id)
    {
    case Gravity: return p.impact*cfg.gravity.direct_mult;
    case Behead: return p.support*cfg.behead.direct_mult;
    case Bounce: return p.impact*cfg.bounce.direct_mult;
    case Split: return p.impact*cfg.split.direct_mult;
    case Beam: return p.impact*cfg.beam.direct_mult;
    case Pact: case Pierce: case Execute: case Finale: case Overclock: case Roulette:
        return p.focused;
    case Cryo: case Fury: case Holy: case Midas: case Nano: case Mark: case Shock:
        return p.support;
    default: return p.impact;
    }
}

inline float TargetDamage(const Target& t,float strength)
{
    if (!(strength>0) || !(t.maximum>0) || !std::isfinite(t.maximum) || !std::isfinite(strength)) return 0;
    const auto& p=Rules().power;
    const float hp=t.maximum;
    // A few maps use ordinary AI for giant enemies. The part above the
    // regular wave range contributes at a reduced rate. The function is
    // continuous at that boundary and never depends on remaining health.
    switch (t.kind)
    {
    case Kind::Ordinary:
        return std::min(strength*(hp>40000 ? 40000+(hp-40000)*.1f : hp),2.f*hp);
    case Kind::Elite: return hp*std::min(.45f,p.elite*strength);
    case Kind::Boss: return hp*std::min(.025f,p.boss*strength);
    case Kind::Siren: case Kind::Reptile: return hp*std::min(.15f,p.special*strength);
    }
    return 0;
}
inline float Strike(const Person& user,const Target& target,float damage)
{
    if (!(damage>0) || user.strikeUntil<=scene.now) return damage;
    const float total=damage+TargetDamage(target,user.strike);
    return std::isfinite(total)?total:damage;
}
inline void Visual(const Source& src, Event event, Point from, Point to, int start=0, int end=0,
    float radius=0, float duration=0)
{
    if (Session(src.epoch)) host::Effect(src,event,from,to,start,end,radius,duration);
}
inline Channel& Hand(const Source& src)
{
    auto& h=scene.people[src.actor].hands[src.slot.slot-1];
    if (h.generation!=src.slot.generation || h.id!=src.slot.id)
    {
        const Stamp since=h.since;
        const float gate=h.generation && h.generation!=src.slot.generation ? 0.f : h.gate;
        h={}; h.id=src.slot.id; h.generation=src.slot.generation; h.since=since;
        h.gate=gate;
        h.chargeAt=scene.now;
    }
    if (src.slot.id==Beam) h.count=src.slot.level;
    return h;
}
inline bool Matches(const Source& src)
{
    if (!Owner(src)) return false;
    const auto& h=scene.people[src.actor].hands[src.slot.slot-1];
    return h.generation==src.slot.generation && h.id==src.slot.id && (!src.serial || src.serial>h.since);
}
inline void Gain(const Source& src, int amount=1)
{
    if (amount>0 && Matches(src)) host::Experience(src,amount);
}
inline Monster& StateFor(Ref ref)
{
    auto& state=scene.monsters[ref.index];
    if (state.lease!=ref.lease)
    {
        state={};
        state.lease=ref.lease;
    }
    return state;
}
inline const Monster* Find(Ref ref)
{
    return ref && scene.monsters[ref.index].lease==ref.lease ? &scene.monsters[ref.index] : nullptr;
}
inline bool Probability(float chance)
{
    return chance>=1 || (chance>0 && host::Random()<chance);
}
inline bool Gate(const Source& source, float icd)
{
    if (!Matches(source)) return false;
    auto& h=Hand(source);
    if (scene.now<h.gate) return false;
    h.gate=scene.now+icd;
    return true;
}
inline bool FirstProjectile(Channel& hand,Stamp serial)
{
    if (std::find(hand.projectiles.begin(),hand.projectiles.end(),serial)!=hand.projectiles.end()) return false;
    hand.projectiles[hand.projectileIndex++%hand.projectiles.size()]=serial;
    return true;
}
inline bool Proc(Shot& shot,float chance,float icd,bool certain=false)
{
    const auto& src=shot.src;
    if (!Matches(src)) return false;
    auto& h=Hand(src);
    if (scene.now<h.gate) return false;
    if (shot.delayed && !FirstProjectile(h,src.serial)) return false;
    if (src.slot.perShotOnly)
    {
        if (shot.attempted || src.serial==h.attempted ||
            (scene.now>=h.lastAttempt && scene.now-h.lastAttempt<.03f)) return false;
        h.attempted=src.serial; h.lastAttempt=scene.now;
        shot.attempted=true;
    }
    if (!certain && !Probability(std::min(1.f,chance*src.slot.procMult))) return false;
    h.gate=scene.now+icd;
    return true;
}
inline void Query()
{
    if (scene.scanned) return;
    scene.liveCount=0;
    const auto epoch=scene.epoch;
    for (std::size_t n=0;n<Capacity && Session(epoch);++n)
        if (host::Read(n,scene.live[scene.liveCount])) ++scene.liveCount;
    if (Session(epoch)) scene.scanned=true;
}
template<class Callback>
void Within(Point at, float radius, Callback callback)
{
    if (!(radius>0)) return;
    const auto epoch=scene.epoch;
    Query();
    for (std::size_t i=0;i<scene.liveCount && Session(epoch);++i)
    {
        const auto& sampled=scene.live[i];
        if ((sampled.Nearest(at)-at).Squared()>Square(radius)) continue;
        Target t;
        if (!host::Current(sampled.ref,t)) continue;
        const float sq=(t.Nearest(at)-at).Squared();
        if (sq<=Square(radius)) callback(t, sq);
    }
}
template<class Filter>
bool Nearest(Point at,float radius, Filter include, Target& result)
{
    float best=std::numeric_limits<float>::max();
    Within(at,radius,[&](const Target& t,float sq)
    {
        if (sq>=best || !include(t) || !host::Visible(at,t.at)) return;
        best=sq;
        result=t;
    });
    return best!=std::numeric_limits<float>::max();
}
template<class Callback>
void Friends(Point at,float radius,Callback callback)
{
    const auto epoch=scene.epoch;
    for (int n=1;n<=Players && Session(epoch);++n)
        if (const auto p=host::Player(n); p && (p.at-at).Squared()<=Square(radius)) callback(p);
}
inline void Queue(const Source& src, Ref target, float damage, bool gib=false, bool pierce=false,
                  bool head=false, float cap=0, bool execute=false, Measure measure=Measure::Fraction)
{
    if (!Session(src.epoch) || !target || !(damage>0) || !std::isfinite(damage)) return;
    scene.jobs.Add(Job{Packet{src,target,damage,cap,gib,head,pierce,execute,measure}});
}
inline void Splash(Area area)
{
    if (Session(area.src.epoch) && area.radius>0)
        scene.jobs.Add(Job{area});
}

void Fog(const Source& src, Point at);
void TriggerBomb(TimedBomb bomb, const Target& t, bool early);
void SetBomb(const Source& src,const Target& target,float damage,int generation);
void Zones();
void Dots();
bool Frost(const HitPlan& hit,float power);
void Corrode(const Source& src,const Target& t,int count);
void HitEffects(Shot& shot, const HitPlan& hit, float dealt,bool dead);
void End(Shot& shot);
void Killed(const Target& target,int killer);
void UpdatePlayer(int index);
void PushHit(const Target& victim, const Target* other);
}
