// SPDX-License-Identifier: GPL-3.0-or-later
// Host-independent integration harness. All hit ordering, timers, geometry,
// cooldowns, damage and death rules below use the production battle sources.
#include "native/csol/server/ammo_enchant_effects_runtime.hpp"
#include "native/csol/server/ammo_enchant_effects_direct.inl"
#include "native/csol/server/ammo_enchant_effects_zones.inl"
#include "native/csol/server/ammo_enchant_effects_procs.inl"
#include "native/csol/server/ammo_enchant_effects_dispatch.inl"

#include "native/csol/server/ammo_enchant_combat.h"
#include "native/csol/scenario/monsters/monster_damage.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <fstream>
#include <string>

static unsigned long allocations;
void* operator new(std::size_t bytes)
{
    ++allocations;
    if (void* p=std::malloc(bytes?bytes:1)) return p;
    std::abort();
}
void* operator new[](std::size_t n) { return ::operator new(n); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p,std::size_t) noexcept { std::free(p); }
void operator delete[](void* p,std::size_t) noexcept { std::free(p); }

namespace fx=csol::scenario::enchant::fx;
namespace b=fx::battle;
namespace ray=csol::scenario::enchant::ray;
namespace rig
{
using namespace b;
struct PersonData
{
    Stamp generation{1};
    int clip{}, reserve{}, xp{}, grenades{}, bags{}, feedback{}, cleanse{}, kicks{}, resets{};
    float stamina{}, armor{};
    Hero hero;
};
struct CombatData
{
    Target target;
    int strikes{}, impulses{}, interrupts{};
    float total{}, armor{};
    bool piercing{}, gib{}, head{}, winding{};
    Point lastImpulse;
    fx::Bounty loot;
};
struct Arena
{
    fx::Config config;
    std::array<PersonData,Players+1> players{};
    std::array<CombatData,Capacity> mobs{};
    Stamp lease{};
    int rolls{}, count{}, inDamage{}, maximumDepth{}, kills{}, visuals{}, accrued{}, reads{}, charges{};
    int contacts{}, ruptures{}, transfers{}, discharges{};
    ray::Volley volley{};
    ray::ImpactFx fx{};
    int effects{};
    float random{}, wall{20000.f};
    bool revoked{}, resetOnDamage{}, resetOnEffect{}, resetOnTrace{}, noEmit{}, noGround{};
};
Arena sim;
Shot gun;
int checks{}, failures{}, number{}, version{}, suites{};
inline bool Close(float a,float b) { return std::abs(a-b)<.003f*std::max(std::abs(b),1.f); }
inline void Test(bool ok,const char* name,int line)
{
    ++checks;
    if (ok) return;
    if (failures<80) std::printf("FAIL id=%d tier=%d line=%d %s\n",number,version,line,name);
    ++failures;
}
#define CHECK(value) ::rig::Test(!!(value),#value,__LINE__)
inline PersonData& Player(int i=1) { return sim.players[i]; }
inline CombatData& Mob(int i=0) { return sim.mobs[i]; }
inline Target& T(int i=0) { return Mob(i).target; }
inline Monster& M(int i=0) { return StateFor(T(i).ref); }
inline void Spawn(int n,float x=100,float y=0,Kind kind=Kind::Ordinary,float hp=10000)
{
    auto& data=Mob(n);
    data={};
    data.target={{std::size_t(n),++sim.lease},kind,{x,y,32},{x,y,0},{12,12,32},hp,hp,n+128};
    scene.scanned=false;
}
inline void Join(int index,Stamp generation=1)
{
    auto& p=Player(index);
    p={};
    p.generation=generation;
    p.hero={index,1,5000,30,{float((index-1)*40),0,32},{1,0,0},60,100};
    p.clip=15; p.reserve=30;
}
inline void Reset()
{
    sim=Arena{};
    // Normalize the coefficient tests to 100 points per 10,000 HP. They
    // isolate each ability, independently of its production impact weight.
    // IndependentPower and Stress below explicitly restore the live tuning.
    sim.config.power={.01f,.01f,.01f,.01f,1,1,1,1,1,1,.1f};
    sim.config.gravity.direct_mult=sim.config.behead.direct_mult=sim.config.beam.direct_mult=1;
    sim.config.bounce.direct_mult=sim.config.split.direct_mult=1;
    Clear({&sim.config});
    scene.now=10;
    Join(1); Join(2); Spawn(0);
}
inline Source SourceFor(int id,int variant,int index=1,int slot=1)
{
    const auto& player=Player(index);
    fx::Slot grant{player.generation,slot,id,std::min(variant,4),std::max(0,variant-3),1,1,false,10};
    return Source{grant,scene.epoch,0,index,player.hero.life,27,player.clip,player.hero.capacity,1};
}
inline Source Start(int id,int variant)
{
    number=id; version=variant;
    Reset();
    auto src=SourceFor(id,variant);
    Hand(src);
    return src;
}
inline void Open(Source src,int pellets=1)
{
    src.serial=++scene.nextSerial;
    src.slot.perShotOnly|=pellets>1;
    gun.Begin(src,Player(src.actor).hero.at);
    Begin(gun,Player(src.actor).hero);
}
inline void CloseShot() { End(gun); Drain(); }
inline void Kill(const Target& t,int index)
{
    auto& victim=sim.mobs[t.ref.index];
    if (const auto* state=Find(t.ref)) victim.loot=state->death.bounty;
    Killed(t,index);
    ++sim.kills;
}
// Same DMG_BULLET absorption and fractional armor loss as the server.
inline float Resolve(CombatData& mob, HitPlan& h, float damage)
{
    if (mob.armor>0)
    {
        csol::scenario::MonsterArmorDamage result;
        if (!csol::scenario::ResolveMonsterArmorDamage(damage,mob.armor,2,result)) std::abort();
        csol::scenario::enchant::combat::ScaleArmor(damage,mob.armor,h.bypass?0:h.armor,
            result.healthDamage,result.remainingArmor);
        mob.armor=result.remainingArmor;
        damage=result.healthDamage;
    }
    return Final(h,damage);
}
inline HitPlan Deal(int victim,float damage,bool head=false,int pellets=1)
{
    auto& mob=Mob(victim);
    auto& target=mob.target;
    HitPlan h;
    h.target=target;
    for (int n=0;n<pellets;++n)
        Trace(gun,&target,target.at,target.at-gun.origin,damage/float(pellets),head,false);
    const auto& p=Player(gun.src.actor).hero;
    const float amount=Resolve(mob,h,Modify(h,&gun,nullptr,p,damage));
    const float dealt=std::min(amount,target.hp);
    target.hp-=dealt;
    mob.total+=dealt;
    mob.gib=h.gib;
    mob.piercing=h.bypass;
    mob.head=h.head;
    Commit(&gun,h,dealt,target.hp<=0);
    if (target.hp<=0) Kill(target,gun.src.actor);
    return h;
}
inline HitPlan Shoot(Source src,int victim=0,float damage=100,bool head=false,int pellets=1)
{
    Open(src,pellets);
    const auto h=Deal(victim,damage,head,pellets);
    CloseShot();
    return h;
}
inline void Wait(float seconds)
{
    const auto to=scene.now+seconds;
    while (scene.now+.125f<to) Tick(scene.now+.125f);
    Tick(to);
}
template<std::size_t N>
int Count(const std::array<Zone,N>& zones)
{
    return int(std::count_if(zones.begin(),zones.end(),[](const Zone& z){return z.kind!=FieldKind::Empty;}));
}
}
void fx::Host::DeathRayImpact(const ray::ImpactFx& hit)
{
    ++rig::sim.effects;
    rig::sim.fx=hit;
}
void fx::Host::DeathRay(const ray::Volley& volley)
{
    ++rig::sim.discharges;
    rig::sim.volley=volley;
}
namespace csol::scenario::enchant::fx::battle::host
{
using rig::sim;
bool Read(std::size_t index,Target& t)
{
    ++sim.reads;
    t=sim.mobs[index].target;
    return t.ref && t.hp>0 && !sim.revoked;
}
bool Current(Ref ref,Target& t)
{
    if (!ref || sim.revoked) return false;
    t=sim.mobs[ref.index].target;
    return t.ref==ref && t.hp>0;
}
Hero Player(int index) { return sim.players[index].hero; }
bool Alive(const Source& src,bool living)
{
    const auto& p=sim.players[src.actor];
    return !sim.revoked && p.generation==src.slot.generation && p.hero.index==src.actor &&
        (!living || (p.hero && p.hero.life==src.life));
}
float Random() { ++sim.rolls; return sim.random; }
Point Stop(Point from,Point to)
{
    if (sim.resetOnTrace) { sim.resetOnTrace=false; Clear({}); }
    if (to.x<=sim.wall || to.x<=from.x) return to;
    return from+(to-from)*((sim.wall-from.x)/(to.x-from.x));
}
bool Visible(Point a,Point b)
{
    if (sim.resetOnTrace) { sim.resetOnTrace=false; Clear({}); }
    return (a.x<sim.wall)==(b.x<sim.wall);
}
bool Damage(const Packet& hit)
{
    auto& victim=sim.mobs[hit.victim.index];
    if (!Alive(hit.source,false) || victim.target.ref!=hit.victim || victim.target.hp<=0) std::abort();
    ++sim.count;
    ++sim.inDamage;
    sim.maximumDepth=std::max(sim.maximumDepth,sim.inDamage);
    if (sim.resetOnDamage)
    {
        sim.resetOnDamage=false;
        Clear({});
        --sim.inDamage;
        return false;
    }
    HitPlan h;
    h.target=victim.target;
    const auto amount=rig::Resolve(victim,h,Modify(h,nullptr,&hit,Player(hit.source.actor),hit.damage));
    const float dealt=std::min(victim.target.hp,amount);
    victim.target.hp-=dealt;
    victim.total+=dealt;
    victim.piercing|=h.bypass;
    victim.gib|=h.gib;
    victim.head|=h.head;
    ++victim.strikes;
    const bool dead=victim.target.hp<=0;
    Commit(nullptr,h,dealt,dead);
    if (dead) rig::Kill(victim.target,hit.source.actor);
    --sim.inDamage;
    return dead;
}
void Impulse(Ref ref,Point velocity,bool)
{
    auto& mob=sim.mobs[ref.index];
    if (!mob.target.Ordinary()) std::abort();
    if (mob.target.Major()) std::abort();
    ++mob.impulses;
    mob.lastImpulse=velocity;
}
void Effect(const Source& src,Event event,Point,Point,int,int,float radius,float)
{
    if (sim.resetOnEffect) { sim.resetOnEffect=false; Clear({}); }
    if (sim.noEmit) return;
    ++sim.visuals;
    if (src.slot.id==Acid)
    {
        if (event==Event::Hit) ++sim.contacts;
        if (event==Event::ProcB) ++sim.transfers;
        if (event==Event::Critical)
        {
            if (radius!=sim.config.acid.radius) std::abort();
            ++sim.ruptures;
        }
    }
}
void Feedback(int index,Cue cue)
{
    ++sim.players[index].feedback;
    if (cue==Cue::Charged) ++sim.charges;
}
void Experience(const Source& src,int xp) { sim.players[src.actor].xp+=xp; }
bool Stamina(int index,float amount)
{
    auto& p=sim.players[index];
    p.stamina=std::min(100.f,p.stamina+amount);
    return p.stamina>=100;
}
void Kick(int index,float,float) { ++sim.players[index].kicks; }
void Cleanse(int index) { ++sim.players[index].cleanse; }
void SpeedChanged(int index) { ++sim.players[index].resets; }
float Heal(int index,float health,float armor,float conversion,float cap)
{
    auto& p=sim.players[index];
    if (RageActive(scene.people[index],p.generation,p.hero.life,scene.now)) health=conversion=0;
    const auto gain=std::clamp(p.hero.maximum-p.hero.health,0.f,health);
    p.hero.health+=gain;
    const float before=std::max(100.f,p.armor);
    p.armor+=std::clamp(100.f-p.armor,0.f,armor);
    p.armor+=std::clamp(100.f+cap-p.armor,0.f,conversion*(health-gain));
    return std::max(0.f,p.armor-before);
}
void Decay(int index,float amount)
{
    auto& p=sim.players[index];
    if (p.armor>100) p.armor=std::max(p.armor-amount,100.f);
}
void Ammo(int index,int clip,int reserve,int)
{
    auto& p=sim.players[index];
    p.clip=std::min(p.hero.capacity,p.clip+clip);
    p.reserve=std::min(250,p.reserve+reserve);
}
void Grenade(int index) { ++sim.players[index].grenades; }
bool DropBag(int index,int coins)
{
    if (sim.noGround) return false;
    ++sim.players[index].bags;
    sim.accrued+=coins;
    return true;
}
bool HoldRage(int index,Stamp generation,int life)
{
    auto& p=sim.players[index];
    if (generation!=p.generation || !p.hero || life!=p.hero.life) return false;
    p.hero.health=1;
    return true;
}
void BloodPrice(int index,float amount)
{
    auto& hp=sim.players[index].hero.health;
    hp=std::max(1.f,hp-amount);
}
bool Night() { return true; }
bool Charging(Ref ref) { return sim.mobs[ref.index].winding; }
void Interrupt(Ref ref) { ++sim.mobs[ref.index].interrupts; }
}

namespace rig
{
inline void Core(int tier)
{
    const int lv=std::min(3,tier);
    const bool a=tier==4,b=tier==5;
    const auto& cfg=sim.config;
    auto src=Start(Arc,tier);
    for (int i=1;i<=6;++i) Spawn(i,100.f+i*38);
    Shoot(src,0,100,true);
    CHECK(Mob(lv+1).strikes>0 && Mob(lv+2).strikes==0);
    CHECK(Close(Mob(1).total,cfg.arc.damage[lv]*100+(a?160:0)));
    CHECK((Speed(M(1))==0)==(lv>=3));
    CHECK((Mob(0).strikes>0)==a);
    CHECK(Player().xp==1);
    Shoot(src);
    CHECK(Player().xp==1);
    if (b)
    {
        Spawn(0,100,0,Kind::Siren);
        Mob().winding=true;
        for (int i=0;i<3;++i) { Wait(.33f); Shoot(src); }
        CHECK(Mob().interrupts==1 && Close(Vulnerability(M()),1.25f));
        CHECK(Speed(M())==1);
    }
    ++suites;
    src=Start(Cryo,tier);
    Spawn(1,180);
    const int stacks=lv==1?5:lv==2?4:3;
    Shoot(src,0,100,false,stacks-1);
    CHECK(M().frost==stacks-1);
    CHECK(Close(Speed(M()),lv>1?1.f-(stacks-1)*.08f:1.f));
    Shoot(src);
    CHECK(Speed(M())==0);
    CHECK(Close(M().freeze-scene.now,lv==1?2:lv==2?2.2f:2.5f));
    CHECK((Speed(M(1))==0)==a);
    const auto before=Mob().total;
    Shoot(src,0,100,true);
    CHECK(Close(Mob().total-before,b?240:200));
    // Host critical sources run after hitgroup/armor. Re-reading the
    // monster's notification field would lose overwritten part/addon crits.
    for (bool head:{false,true})
    {
        Open(src);
        auto& victim=T();
        Trace(gun,&victim,victim.at,victim.at-gun.origin,100,head,false);
        HitPlan hit; hit.target=victim;
        float damage=Modify(hit,&gun,nullptr,Player().hero,100);
        CHECK(Close(damage,b && head ? 240 : 200));
        damage*=2;
        Critical(hit,damage);
        CHECK(Close(damage,b ? 480 : 400));
        Critical(hit,damage);
        CHECK(Close(damage,b ? 480 : 400));
        CloseShot();
    }
    T().hp=1;
    Shoot(src);
    CHECK((Mob(1).strikes==1)==(lv>=3));
    Spawn(2,50,0,Kind::Siren);
    Wait(.25f);
    Shoot(src,2,100,false,stacks);
    CHECK(Close(Speed(M(2)),.7f) && Close(Vulnerability(M(2)),1.15f));
    const auto freeze=M(2).frostUntil;
    Wait(.3f); Shoot(src,2);
    CHECK(M(2).frostUntil==freeze && !M(2).freeze);
    ++suites;
    src=Start(Acid,tier);
    Spawn(0,100,0,Kind::Boss,100000);
    sim.config.power.boss=.1f;
    Spawn(1,200);
    Spawn(2,230); sim.wall=220;
    Spawn(3,-73); // 161 units to the nearest face.
    const float dot=lv==1?8.f:lv==2?10.f:12.f;
    const float burst=lv==1?70.f:lv==2?75.f:80.f;
    CHECK(Shoot(src).armor==1 && M().acid==1 && Mob().total==100);
    CHECK(Close(M().corroded.until-scene.now,lv==1?6:8));
    Wait(.125f); Shoot(src); Wait(.125f);
    CHECK(M().acid==2 && Mob().strikes==1 && Close(Mob().total,200+dot*.5f));
    Shoot(src); Shoot(src);
    CHECK(M().acid==4 && Mob().strikes==1 && !Mob(1).strikes);
    CHECK(Vulnerability(M())==1 && SharedStrength(M())==0);
    Shoot(src);
    CHECK(!M().acid && Mob().strikes==2 && Close(Mob().total,500+dot*.5f+burst));
    CHECK(M(1).acid==(b?2:1) && Mob(1).strikes==1 && Close(Mob(1).total,burst));
    CHECK(!Mob(2).strikes && !M(2).corroded.until && !Mob(3).strikes && !M(3).corroded.until);
    Wait(.25f);
    CHECK(!M().acid && Close(Mob().total,500+dot*.75f+burst));
    CHECK(Close(Mob(1).total,burst+dot*.25f*(b?2:1)));
    Shoot(src);
    CHECK(M().acid==1 && Vulnerability(M())==1);
    Wait(.75f);
    CHECK(Close(Mob().total,600+dot*1.5f+burst+(a?500:0)) && Mob().piercing==a);
    for (int n=0;n<4;++n) Shoot(src);
    CHECK(!M().acid && Close(Mob().total,1000+dot*1.5f+2*burst+(a?500:0)));
    CHECK(M(1).acid==(b?2:1) && !scene.jobs.count);
    src=Start(Acid,tier);
    Spawn(1,135); Shoot(src); Wait(.25f);
    CHECK(Close(Mob().total,100+dot*.25f));
    Shoot(src); Shoot(src); T().hp=1; Shoot(src);
    CHECK(!T().hp && M(1).acid==(b?2:0) && !Mob(1).strikes);
    ++suites;
    src=Start(Blast,tier);
    Spawn(1,140,0,Kind::Reptile);
    Shoot(src);
    CHECK(Mob().strikes==1 && Mob().gib);
    CHECK(Close(Mob().total,200+(lv==1?45:lv==2?60:75)));
    CHECK(Close(Wall(src,100,100000),100+(lv==1?30:lv==2?50:75)*(b?2:1)));
    CHECK((Mob().impulses>0)==(lv>=3));
    CHECK(!Mob(1).impulses);
    if (b) CHECK(Close(Mob(1).total,150));
    Wait(.5f);
    CHECK(Mob().strikes==(a?3:1));
    ++suites;
    src=Start(Gravity,tier);
    Spawn(1,160,0,Kind::Siren);
    Spawn(2,190);
    T(2).hp=2500;
    Shoot(src);
    CHECK(Count(scene.holes)==1);
    CHECK(Close(scene.holes[0].radius,lv==1?150:lv==2?210:250));
    Wait(.25f);
    CHECK(Close(Speed(M(1)),.8f) && !Mob(1).impulses && Mob(1).strikes>0);
    CHECK(Mob(2).lastImpulse.x<0 && (Mob(2).strikes>0)==(lv>=2));
    CHECK(Player(2).reserve==30 && Player(2).stamina==0);
    Wait(cfg.gravity.duration[lv]);
    CHECK(Count(scene.holes)==0);
    CHECK((T(2).hp<=0)==a);
    CHECK(Player(2).reserve==(b?34:30) && Player(2).stamina==(b?8:0));
    ++suites;
    src=Start(Behead,tier);
    Spawn(1,150);
    T().hp=20;
    Shoot(src,0,100,true);
    CHECK(Player().clip==(lv==1?16:17));
    CHECK(Mob(1).strikes==(lv>=2?1:0));
    auto status=Presentation(src,Player().hero);
    CHECK(status.stacks==(lv>=3?1:0));
    CHECK(Close(status.shotTime,lv>=3?1.f/1.08f:1));
    if (a)
    {
        Spawn(2,220);
        const auto previous=Mob(1).total;
        Shoot(src,1);
        CHECK(Close(Mob(1).total-previous,250) && Close(Mob(2).total,150));
        CHECK(!(Presentation(src,Player().hero).flags&fx::MarkedRound));
    }
    if (b)
    {
        for (int i=0;i<3;++i)
        {
            Spawn(0,100,0,Kind::Ordinary,20);
            Wait(.3f); Shoot(src,0,100,true);
        }
        CHECK(Player().grenades==1 && Player().clip==24);
    }
    Spawn(0,100,0,Kind::Siren);
    const int ammo=Player().clip;
    Shoot(src,0,800,true);
    CHECK(Player().clip>=ammo+(lv==1?1:2));
    Wait(5.1f);
    CHECK(Presentation(src,Player().hero).stacks==0);
    ++suites;
    src=Start(Fury,tier);
    Shoot(src); Shoot(src);
    CHECK(Player().stamina==2*lv);
    Wait(.25f); Shoot(src);
    CHECK(Player().stamina==4*lv);
    Player().stamina=100;
    if (b) { Player().hero.health=100; Player().armor=100; }
    T().hp=1; Shoot(src);
    CHECK(Close(Player().hero.health,b?100:lv==1?63:lv==2?65:68));
    CHECK(Close(Player().armor,b?106:2*lv));
    CHECK(Close(scene.people[1].haste,lv>=3?.12f:0));
    CHECK((Player().kicks>0)==a);
    if (a) CHECK(Close(scene.people[1].strike,.006f));
    if (b) { Wait(9.f); CHECK(Close(Player().armor,100)); }
    ++suites;
    src=Start(Pact,tier);
    Spawn(1,150);
    for (int i=0;i<9;++i) Shoot(src);
    CHECK(Player().hero.health==60 && Mob(1).strikes==0);
    CHECK(Close(Mob().total,900+900*(lv==1?1.35f:lv==2?1.6f:1.8f)));
    Shoot(src);
    CHECK(Player().hero.health==58 && Mob(1).strikes==(b?1:0));
    CHECK(Close(Presentation(src,Player().hero).shotTime,lv==1?1:1.f/1.105f));
    Spawn(0,100,0,Kind::Elite,10);
    Shoot(src);
    CHECK(Player().hero.health==(lv>=3?98:58));
    CHECK(!Prevent(src,Player().hero,500,true));
    CHECK(Prevent(src,Player().hero,500,false)==a);
    if (a)
    {
        Spawn(0); Shoot(src);
        CHECK(Close(Mob().total,460));
        Wait(4.2f); CHECK(!Prevent(src,Player().hero,500,false));
        Wait(41); CHECK(Prevent(src,Player().hero,500,false));
    }
    ++suites;
}

inline void Elemental(int tier)
{
    const int lv=std::min(3,tier);
    const bool a=tier==4,b=tier==5;
    const auto& cfg=sim.config;
    auto src=Start(Fire,tier);
    Spawn(1,140);
    Shoot(src);
    CHECK(Close(M().fire.until-scene.now,lv==1?3.f:lv==2?4.5f:6.f));
    Wait(.5f);
    CHECK(Close(Mob().total,200+50*cfg.fire.burn[lv]));
    const float before=Mob().total;
    Shoot(src,0,100,true);
    if (b)
    {
        CHECK(Close(Mob().total-before,215+5.5f*34));
        CHECK(!M().fire.until && Mob(1).strikes==1);
    }
    else
    {
        CHECK(Close(Mob().total-before,lv==3?215:200));
        T().hp=1;
        Wait(.3f);
        CHECK(T().hp<=0);
        CHECK((M(1).fire.until>scene.now)==(lv>=2));
        CHECK(Count(scene.fields)==int(a));
    }
    ++suites;
    src=Start(Plague,tier);
    Spawn(1,150); Spawn(2,145,0,Kind::Boss);
    T().hp=1;
    Shoot(src);
    CHECK(Count(scene.gas)==1 && Close(scene.gas[0].radius,lv==1?110:lv==2?145:180));
    CHECK(Close(scene.gas[0].end-scene.now,lv==1?4.f:lv==2?5.5f:7.f));
    Wait(.25f);
    CHECK(Close(Speed(M(1)),lv==1?.8f:lv==2?.7f:.65f));
    CHECK(Close(Speed(M(2)),lv==1?.8f:.75f));
    const float end=scene.gas[0].end;
    const auto ally=SourceFor(Nano,1,2);
    T(1).hp=1;
    Shoot(ally,1);
    CHECK(Close(scene.gas[0].end,end+(lv>=3?1.5f:0.f)));
    if (b) CHECK(M(2).poison.until>scene.now);
    if (a)
    {
        Spawn(3,130,0,Kind::Ordinary,1);
        Shoot(src,3);
        Wait(.26f);
        CHECK(Count(scene.gas)==2);
        CHECK(Close(scene.gas[0].radius,252) && Close(scene.gas[1].radius,252));
    }
    ++suites;
    src=Start(Holy,tier);
    Spawn(1,120); Spawn(2,170,0,Kind::Reptile);
    Shoot(src);
    CHECK(Speed(M(1))==0 && Close(M(1).shock-scene.now,lv==1?1.2f:lv==2?1.6f:2.f));
    CHECK(Close(Vulnerability(M(1)),lv==3?1.2f:1.f));
    CHECK(Close(Speed(M(2)),.88f));
    CHECK((M(2).lit>scene.now)==a && (Mob(2).strikes>0)==a);
    CHECK(Player(2).cleanse==int(b) && Player(2).stamina==(b?25:0));
    Wait(2.1f);
    CHECK(Speed(M(1))==1 && Speed(M(2))==1);
    ++suites;
    src=Start(Midas,tier);
    Shoot(src);
    CHECK(Close(Mob().total,a?207.5f:200.f));
    T().hp=1; Shoot(src);
    const auto loot=Mob().loot;
    CHECK(Close(loot.money,1.f+lv*.2f));
    CHECK(Close(loot.chance,lv==1?1.f:lv==2?1.2f:1.35f));
    CHECK(Close(loot.coins,lv==3?1.15f:1.f) && !loot.guaranteed);
    CHECK(Player().xp==2);
    Spawn(0,100,0,Kind::Siren,1);
    Shoot(src);
    CHECK(Mob().loot.guaranteed && Close(Mob().loot.money,2*loot.money) && Player().xp==17);
    if (b)
    {
        for (int i=2;i<45;++i) { Spawn(0,100,0,Kind::Ordinary,1); Shoot(src); }
        CHECK(Player().bags==1 && sim.accrued==12);
        sim.noGround=true;
        for (int i=0;i<45;++i) { Spawn(0,100,0,Kind::Ordinary,1); Shoot(src); }
        CHECK(Player().bags==1 && Hand(src).count==45);
        sim.noGround=false;
        Spawn(0,100,0,Kind::Ordinary,1); Shoot(src);
        CHECK(Player().bags==2 && sim.accrued==24 && Hand(src).count==1);
    }
    ++suites;
    src=Start(Nano,tier);
    if (b) { Player(2).hero.health=100; Player(2).armor=100; }
    Open(src);
    Medical(gun,Player().hero);
    CHECK(Player().hero.health==60 && Player().xp==0);
    Medical(gun,Player(2).hero);
    Medical(gun,Player(2).hero);
    CloseShot();
    CHECK(Close(Player(2).hero.health,b?100.f:lv==1?66.f:lv==2?70.f:74.f));
    CHECK(Player(2).stamina==(lv==3?10:0));
    CHECK(Close(scene.people[2].haste,lv==1?0.f:lv==2?.12f:.15f));
    CHECK(Player().xp==1 && Player(2).feedback==1);
    if (b) CHECK(Player(2).armor==114);
    if (a)
    {
        for (int i=1;i<4;++i)
        {
            Wait(.21f); Open(src); Medical(gun,Player(2).hero); CloseShot();
        }
        Wait(.25f);
        CHECK(Count(scene.fields)==1 && Player().hero.health>60);
    }
    Shoot(src);
    CHECK(Mob().total==200);
    ++suites;
    src=Start(Mark,tier);
    Shoot(src); CHECK(!M().marked.until);
    Spawn(1,140,0,Kind::Elite); Spawn(2,180,0,Kind::Siren);
    T().maximum=200;
    Shoot(src,1);
    CHECK(Close(Vulnerability(M(1)),lv==1?1.10f:lv==2?1.16f:1.22f));
    CHECK(Close(M(1).marked.until-scene.now,lv==1?6:lv==2?8:10));
    CHECK(Close(M(1).markPenalty,lv==3?.1f:0));
    Wait(.21f); Shoot(src,2);
    CHECK(Vulnerability(M(1))==1 && Vulnerability(M(2))>1);
    T(2).hp=1; Shoot(SourceFor(Nano,1,2),2);
    CHECK(Player(2).stamina==(a?100:0) && Player().clip==(a?30:15));
    CHECK((Vulnerability(M(1))>1)==b);
    ++suites;
    src=Start(Shock,tier);
    Spawn(1,160); Spawn(2,80,0,Kind::Siren);
    Shoot(src);
    CHECK(Mob().impulses==1 && Close(Mob().lastImpulse.x,lv==1?360:lv==2?470:560));
    T().hp=5;
    PushHit(T(),&T(1)); Drain();
    CHECK((T().hp<=0)==(lv>=2));
    CHECK(Mob(1).impulses==int(lv>=3));
    CHECK((Speed(M(1))<1)==(lv>=3));
    Wait(.5f); Shoot(src,2);
    CHECK(!Mob(2).impulses && Mob(2).strikes==1 && Speed(M(2))>0);
    if (a)
    {
        Spawn(3,-100);
        Wait(.5f); ReloadFinish(src,Player().hero);
        CHECK(Mob(1).impulses==2 && Mob(3).impulses==0);
    }
    ++suites;
}

inline void Arsenal(int tier)
{
    const int lv=std::min(3,tier);
    const bool a=tier==4,b=tier==5;
    auto src=Start(Bounce,tier);
    Spawn(1,160); Spawn(2,205);
    Shoot(src);
    const float ricochet=lv==1?60:85;
    CHECK(Mob().strikes==0 && Mob(1).strikes==1);
    CHECK(Mob(2).strikes==(lv==3?1:0));
    CHECK(Close(Mob(1).total,ricochet*(b?3.f:a?1.3f:1.f)));
    if (a) CHECK(Close(Mob(2).total,ricochet*1.6f));
    CHECK(Mob(1).head==b);
    Wait(.25f);
    Open(src);
    Trace(gun,nullptr,{92,0,32},{1,0,0},100,false,true);
    CloseShot();
    CHECK(Mob().strikes==1);
    ++suites;
    src=Start(Pierce,tier);
    for (int i=1;i<=6;++i) Spawn(i,100.f+i*70,0,i==1?Kind::Boss:Kind::Ordinary);
    Shoot(src);
    CHECK(Mob().strikes==0 && Mob(lv+1).strikes==1 && Mob(lv+2).strikes==0);
    CHECK(Close(Mob(1).total,lv==1?115:lv==2?125:135));
    CHECK(Close(Wall(src,100,100000),lv==3?135:100));
    CHECK(Mob(1).piercing==b);
    if (a)
    {
        CHECK(Count(scene.fields)==1); Wait(.25f);
        CHECK(Mob(1).strikes>=2 && Mob(5).strikes>0);
    }
    ++suites;
    src=Start(Split,tier);
    const int count=lv+2;
    for (int i=0;i<count;++i)
    {
        const float theta=(-30.f+60.f*i/(count-1))*(3.14159265f/180.f);
        Spawn(i+1,108.f+200*std::cos(theta),200*std::sin(theta));
    }
    Spawn(8,35);
    Shoot(src);
    CHECK(!Mob().strikes && !Mob(8).strikes);
    for (int i=1;i<=count;++i)
    {
        CHECK(Mob(i).strikes==1);
        CHECK(Close(Mob(i).total,(lv==1?30:lv==2?38:45)*(a && i%2?1.5f:1.f)));
        CHECK(Mob(i).gib==(lv==3));
        CHECK((M(i).bleed.until>scene.now)==b);
    }
    ++suites;
    src=Start(Execute,tier);
    Spawn(1,160);
    const int percent=lv==1?18:lv==2?24:30;
    T().hp=float(percent*100);
    CHECK(!Shoot(src,0,1).execute);
    const auto finish=Shoot(src,0,1);
    CHECK(finish.execute && finish.gib && finish.bypass && T().hp<=0);
    CHECK(Player().clip==(a?22:15));
    CHECK(Close(Speed(M(1)),b?.6f:1.f));
    if (a)
    {
        CHECK(Presentation(src,Player().hero).reloadTime<1);
        ReloadStart(src);
        ReloadFinish(src,Player().hero);
        CHECK(Presentation(src,Player().hero).reloadTime==1);
    }
    Spawn(0,100,0,Kind::Reptile);
    T().hp=2000;
    CHECK(!Shoot(src).execute && Close(Mob().total,lv==1?200:lv==2?225:240));
    ++suites;
    src=Start(Finale,tier);
    src.capacity=20; src.clip=lv==1?4:lv==2?5:6;
    CHECK(!InFinal(src));
    --src.clip; CHECK(InFinal(src));
    Shoot(src);
    CHECK(Close(Mob().total,lv==1?250:lv==2?280:310));
    CHECK(Mob().impulses==(lv>=2?1:0) && Mob().gib==(lv==3));
    CHECK(Close(Wall(src,100,100000),Mob().total-100));
    src.capacity=1; src.clip=1;
    CHECK(Presentation(src,Player().hero).flags&fx::FinalClip);
    src.clip=0;
    CHECK(InFinal(src));
    Wait(.25f); Shoot(src);
    CHECK(Mob().strikes==int(a));
    CHECK(Close(Presentation(src,Player().hero).reloadTime,b?.5f:1.f));
    src.consumed=0;
    CHECK(!InFinal(src));
    ++suites;
    src=Start(Overclock,tier);
    const int limit=lv==1?10:lv==2?12:15;
    for (int i=1;i<=limit;++i)
    {
        const float before=Mob().total;
        Shoot(src);
        CHECK(Close(Mob().total-before,200+i*(lv==1?3:4)));
        CHECK(Presentation(src,Player().hero).stacks==i);
    }
    Shoot(src);
    CHECK(Presentation(src,Player().hero).stacks==limit);
    CHECK(Close(Presentation(src,Player().hero).shotTime,1.f/(1.f+limit*(lv==1?.015f:lv==2?.02f:.025f))));
    CHECK(Player().clip==(a?16:15));
    CHECK((M().melt.until>scene.now)==b);
    Spawn(1,200);
    Shoot(src,1);
    CHECK(Presentation(src,Player().hero).stacks==1);
    ReloadStart(src);
    CHECK(!Presentation(src,Player().hero).stacks);
    Shoot(src); Wait(1.6f);
    CHECK(Presentation(src,Player().hero).stacks==0);
    ++suites;
    src=Start(Beam,tier);
    Spawn(1,250,0,Kind::Siren); Spawn(2,360,90);
    CHECK(!Presentation(src,Player().hero).charge);
    Wait(lv==1?4.f:lv==2?3.2f:2.5f);
    CHECK(Presentation(src,Player().hero).charge==100 && sim.charges==1);
    Shoot(src);
    const float laser=lv==1?280:lv==2?360:450;
    CHECK(Close(Mob().total,200+laser) && Close(Mob(1).total,laser));
    CHECK(!Mob(2).strikes && Count(scene.fields)==int(a));
    CHECK(Presentation(src,Player().hero).charge==(b?50:0));
    ++suites;
    src=Start(Roulette,tier);
    sim.random=.5f;
    Shoot(src);
    const float low=a?100:lv==1?50:lv==2?60:70;
    CHECK(Close(Mob().total,100+(low+(lv==1?240:lv==2?300:350))*.5f));
    sim.random=0;
    Spawn(0,100,0,Kind::Boss,9000);
    Spawn(1,180);
    CHECK(Shoot(src,0,1000).jackpot);
    CHECK(Close(Mob().total,1000+9000*.025f));
    CHECK(Mob(1).strikes==int(b) && !Mob().strikes);
    Spawn(0);
    Shoot(src);
    CHECK(Close(Mob().total,lv==1?700:lv==2?900:1100));
    ++suites;
    src=Start(Bomb,tier);
    Spawn(1,155);
    Spawn(2,200,0,Kind::Reptile);
    Shoot(src);
    CHECK(Close(Speed(M()),1.5f) && Close(M().bomb.end-scene.now,2));
    Wait(2.1f);
    CHECK(T().hp<=0 && Mob().gib==(lv>=2));
    CHECK(Close(Mob(1).total,lv==1?190:lv==2?235:280));
    CHECK(Close(Mob(2).total,Mob(1).total*(b?2:1)));
    CHECK((M(1).bomb.end>scene.now)==a);
    Shoot(src,2);
    CHECK(Speed(M(2))==1 && M(2).bomb.end>scene.now);
    Wait(2.1f);
    CHECK(T(2).hp>0 && Mob(2).strikes>=2);
    src=Start(Bomb,tier);
    Spawn(1,155);
    Shoot(src); T().hp=1; Shoot(src);
    CHECK(Close(Mob(1).total,lv==3?378.f:0.f));
    ++suites;
}

inline void Boundaries()
{
    auto src=Start(Arc,3);
    Spawn(1,140); Spawn(2,180);
    src.slot.perShotOnly=true;
    sim.random=.9f; // A failed roll cannot give each pellet its own proc.
    Open(src,12);
    Deal(0,40,false,6); Deal(1,40,false,6); CloseShot();
    CHECK(sim.rolls==1 && !sim.count && !Player().xp);
    sim.random=0;
    Wait(.025f); Shoot(src);
    CHECK(sim.rolls==1);
    Wait(.01f); Shoot(src);
    CHECK(sim.rolls==2 && Player().xp==1 && Mob(1).strikes==1);
    auto paired=src;
    paired.weapon=33;
    Shoot(paired);
    CHECK(Player().xp==1); // Paired inventory shares this slot's ICD.
    auto pistol=SourceFor(Arc,2,1,2);
    Shoot(pistol);
    CHECK(Player().xp==2 && Mob(1).strikes==2);
    Replace(1,1);
    src=SourceFor(Blast,1);
    Shoot(src);
    CHECK(Player().xp==2);
    Wait(.31f); Shoot(src);
    CHECK(Player().xp==3);

    src=Start(Blast,1);
    src.slot.procMult=.5f;
    src.slot.powerMult=.8f;
    sim.random=.10f;
    Shoot(src);
    CHECK(!sim.count); // .18 x .5 < .10
    src.slot.procMult=3;
    src.slot.powerMult=1.5f;
    sim.random=.51f;
    Shoot(src);
    CHECK(Close(Mob().total,200+80+150+67.5f));
    const auto saved=gun.src;
    Wait(.6f);
    gun.Begin(saved,Player().hero.at); gun.delayed=true;
    Deal(0,100); CloseShot();
    const int once=sim.count;
    Wait(.6f);
    gun.Begin(saved,Player().hero.at); gun.delayed=true;
    Deal(0,100); CloseShot();
    CHECK(sim.count==once);
    CHECK(Matches(saved));
    Replace(1,1); Hand(src);
    CHECK(!Matches(saved)); // Same ID, new paid attachment: discard its old delayed bullets.
    src=Start(Blast,3);
    T().hp=1; Shoot(src);
    CHECK(M().death.gib);
    src=Start(Bomb,3);
    Shoot(src); T().hp=1; Shoot(src);
    CHECK(M().death.gib);
    src=Start(Arc,5);
    Spawn(0,100,0,Kind::Siren);
    Mob().winding=true;
    Shoot(src); Wait(.35f); Shoot(src);
    CHECK(M().surges==2 && !Mob().interrupts);
    Mob().winding=false; Wait(.35f);
    Mob().winding=true; Shoot(src);
    CHECK(M().surges==1 && !Mob().interrupts);
    src=Start(Mark,5);
    Spawn(0,100,0,Kind::Siren);
    Spawn(1,150,0,Kind::Reptile);
    Shoot(src);
    auto second=SourceFor(Mark,5,1,2);
    Shoot(second,1);
    CHECK(M().marked.until==0 && M(1).marked.until>scene.now);
    const auto previousVisuals=sim.visuals;
    Wait(1.1f);
    CHECK(sim.visuals==previousVisuals+1);

    src=Start(Pierce,3);
    Spawn(1,155); Spawn(2,185); Spawn(3,240);
    sim.wall=220;
    Open(src);
    Deal(0,100); Deal(1,100);
    CloseShot();
    CHECK(Close(Mob(1).total,235) && !Mob(1).strikes);
    CHECK(Close(Mob(2).total,170) && !Mob(3).strikes);
    src=Start(Acid,3);
    Spawn(0,100,0,Kind::Boss);
    Shoot(src,0,100,false,8);
    auto other=SourceFor(Mark,3,2);
    Shoot(other);
    CHECK(M().acid==3 && Close(Mob().total,380));
    CHECK(Close(Vulnerability(M()),1.22f));
    M().charged={src,scene.now+5,.25f};
    M().holy={src,scene.now+5,.40f};
    M().cryoExposure=.15f; M().frostUntil=scene.now+5;
    CHECK(Close(Vulnerability(M()),2));
    const auto first=T().ref;
    Queue(src,first,999);
    Spawn(0);
    CHECK(!Find(T().ref));
    Drain();
    CHECK(T().hp==10000 && Vulnerability(M())==1 && Speed(M())==1);

    src=Start(Cryo,5);
    const auto testCrit=[&](bool reroll=false)
    {
        Open(src);
        HitPlan hit; hit.target=T();
        float damage=Modify(hit,&gun,nullptr,Player().hero,100);
        if (reroll) { Replace(1,1); Hand(src); }
        Critical(hit,damage);
        CloseShot();
        return damage;
    };
    CHECK(Close(testCrit(),200));
    M().frostUntil=scene.now+2;
    CHECK(Close(testCrit(),200)); // A frost stack alone has no active slow.
    M().frostSlow=.08f;
    CHECK(Close(testCrit(),240));
    CHECK(Close(testCrit(true),200));
    Packet extra{src,T().ref,100};
    HitPlan indirect; indirect.target=T();
    float secondary=Modify(indirect,nullptr,&extra,Player().hero,100);
    Critical(indirect,secondary);
    CHECK(Close(secondary,100));
    Wait(2.1f);
    CHECK(Close(testCrit(),200));

    src=Start(Shock,5);
    Spawn(1,155);
    Shoot(src); PushHit(T(),&T(1)); Drain();
    CHECK(Mob(1).impulses==1 && Mob(1).strikes==1);
    PushHit(T(1),&T()); Drain();
    CHECK(Mob().impulses==1 && Mob().strikes==1); // no A -> B -> A collision loop
    src=Start(Arc,3);
    Spawn(1,145); T(1).hp=20; Spawn(2,220);
    Shoot(src);
    CHECK(Player().xp==3 && sim.maximumDepth==1);
    CHECK(Mob(2).strikes+Mob().strikes==2); // connected death gets only one relay
    src=Start(Midas,3);
    Spawn(0,100,0,Kind::Siren,5);
    Shoot(src);
    const auto credit=Player().xp;
    Killed(T(),1); Killed(T(),2);
    CHECK(credit==15 && Player().xp==credit && !Player(2).xp && M().death.bounty.guaranteed);
    src=Start(Bomb,4);
    for (int n=1;n<6;++n) Spawn(n,100.f+n*25);
    Shoot(src); Wait(6.5f);
    CHECK(sim.kills==3 && sim.maximumDepth==1);
    for (int n=0;n<6;++n) CHECK(!M(n).bomb.end);
    src=Start(Gravity,5);
    Hole(src,T().at,100); Hole(src,T().at,120);
    CHECK(Count(scene.holes)==1 && scene.holes[0].damage==120);
    src=SourceFor(Plague,3);
    for (int n=0;n<4;++n) Gas(src,T(),100);
    CHECK(Count(scene.gas)==2);
    for (int n=2;n<=22;++n)
    {
        Join(n);
        Hole(SourceFor(Gravity,3,n),T().at,10);
        Gas(SourceFor(Plague,3,n),T(),10);
    }
    CHECK(Count(scene.holes)==8 && Count(scene.gas)==16);
    for (const auto& z:scene.holes) CHECK(z.src.actor>=15);
    for (const auto& z:scene.gas) CHECK(z.src.actor>=7);
    src=Start(Gravity,3);
    Hole(src,T().at,.01f);
    Wait(.25f); Death(1); Player().hero.health=0;
    const float before=Mob().total;
    Wait(.25f); CHECK(Mob().total>before); // old field survives its owner's death
    RemovePlayer(1); Join(1,2);
    const auto previous=Mob().total;
    Wait(.6f);
    CHECK(!Count(scene.holes) && Mob().total==previous && !Player().xp);
    CHECK(!Owner(src));
    src=Start(Overclock,4);
    Shoot(src); Shoot(src); CHECK(Hand(src).stacks==2);
    Death(1);
    CHECK(Hand(src).stacks==0 && Hand(src).id==Overclock);
    const auto lease=T().ref;
    Queue(src,lease,100);
    Clear({&sim.config});
    CHECK(!Session(src.epoch) && !scene.jobs.count && !Find(lease));
    CHECK(!Count(scene.fields) && !Count(scene.holes) && !Count(scene.gas));
    src=Start(Blast,3);
    Spawn(1,110);
    sim.resetOnDamage=true;
    Shoot(src);
    CHECK(!Session(src.epoch) && sim.count==1 && !scene.jobs.count);
    src=Start(Blast,3);
    sim.resetOnEffect=true;
    Shoot(src);
    CHECK(!sim.count && !Player().xp && !Session(src.epoch));
    src=Start(Beam,3);
    Wait(3); sim.resetOnTrace=true;
    Shoot(src);
    CHECK(!Session(src.epoch) && !sim.count && !scene.jobs.count);
    src=Start(Arc,3);
    sim.noEmit=true;
    Spawn(1,155);
    Shoot(src);
    CHECK(!sim.visuals && Mob(1).strikes==1 && Player().xp==1);
    src=Start(Pact,4);
    Player().hero.maximum=1000; Player().hero.health=713;
    CHECK(Presentation(src,Player().hero).charge==29);
    Player().hero.health=2;
    src.slot.pactShots=1;
    Shoot(src); Shoot(src);
    CHECK(Player().hero.health==1 && Player().feedback==1);
    CHECK(!Prevent(src,Player().hero,10,true));
    src=Start(Fire,2);
    Spawn(1,150);
    Shoot(src); T().hp=114;
    Wait(4.25f);
    CHECK(Close(T().hp,3.5f) && !M(1).fire.until);
    Wait(.25f);
    CHECK(!T().hp && M(1).fire.until>scene.now); // expiry tick must still ignite
}
inline void HealOne(Source src,int patient)
{
    Open(src); Medical(gun,Player(patient).hero); CloseShot();
}
inline void MedicalReplacement()
{
    auto src=Start(Nano,4);
    auto off=SourceFor(Nano,4,1,2);
    Join(3); Join(4);
    auto other=SourceFor(Nano,4,3,1);
    for (int i=0;i<3;++i)
    {
        HealOne(src,2); HealOne(off,2); HealOne(other,4); Wait(.21f);
    }
    CHECK(Hand(src).stacks==3 && Hand(off).stacks==3 && Hand(other).stacks==3 && !Count(scene.fields));
    const auto gate=Hand(src).gate;
    RemovePlayer(2);
    Join(2,2);
    CHECK(Hand(src).gate==gate && Hand(other).stacks==3);
    HealOne(src,2); HealOne(off,2);
    CHECK(Hand(src).stacks==1 && Hand(off).stacks==1 && !Count(scene.fields));
    HealOne(other,4);
    CHECK(Hand(other).stacks==0 && Count(scene.fields)==1);
    src=Start(Nano,4);
    for (int i=0;i<3;++i) { HealOne(src,2); Wait(.21f); }
    Death(2); ++Player(2).hero.life;
    HealOne(src,2);
    CHECK(Hand(src).stacks==1 && !Count(scene.fields));
    Join(3); Wait(.21f); HealOne(src,3);
    CHECK(Hand(src).stacks==1 && Hand(src).medicalTarget==3 && !Count(scene.fields));
    Wait(.21f); HealOne(src,3); CHECK(Hand(src).stacks==2);
    Death(1); CHECK(!Hand(src).stacks && !Hand(src).medicalTarget);
}
inline void FogLifecycle()
{
    auto src=Start(Nano,4);
    for (int i=0;i<4;++i) { HealOne(src,2); if(i<3) Wait(.21f); }
    CHECK(Count(scene.fields)==1 && scene.fields[0].src.actor==1 && Player().xp==4);
    const auto pos=scene.fields[0].from;
    RemovePlayer(2); Join(2,2); Player(2).hero.at={2000,2000,32};
    Wait(.26f);
    CHECK(Player(2).hero.health==60 && Player(2).armor==0 && !scene.people[2].hasteUntil && !Player(2).xp);
    CHECK(Player().hero.health>60 && Player().xp==4);
    Player(2).hero.at=pos;
    Wait(.26f);
    CHECK(Player(2).hero.health>60 && Player(2).armor==0 && !scene.people[2].hasteUntil && !Player(2).xp);
    auto h=Player(2).hero.health;
    Death(1); Player().hero.health=0;
    Wait(.26f);
    CHECK(Player(2).hero.health>h && Player().hero.health==0 && Player().xp==4);
    h=Player(2).hero.health;
    RemovePlayer(1); Join(1,2);
    CHECK(scene.fields[0].src.actor==0 && !Owner(src));
    Wait(.26f);
    CHECK(Player().hero.health==60 && Player(2).hero.health==h && !Player().xp);
    Wait(.31f);
    CHECK(!Count(scene.fields) && Player().hero.health==60 && Player(2).hero.health==h);
}
inline Source Launch(Source src)
{
    Open(src); auto missile=gun.src; CloseShot(); return missile;
}
inline void Land(Source missile,int victim=0,float damage=100)
{
    gun.Begin(missile,Player(missile.actor).hero.at); gun.delayed=true;
    Deal(victim,damage); CloseShot();
}
inline void OverclockMissile(bool delayed)
{
    auto src=Start(Overclock,5);
    Source saved;
    for(int i=0;i<3;++i)
    {
        if (delayed) { saved=Launch(src); Wait(.03f); Land(saved); }
        else Shoot(src);
        Wait(.33f);
    }
    CHECK(Hand(src).stacks==3 && Close(Mob().total,624));
    if(delayed)
    {
        Land(saved);
        CHECK(Hand(src).stacks==3 && Close(Mob().total,724));
    }
    Spawn(1,200);
    if(delayed) Land(Launch(src),1); else Shoot(src,1);
    CHECK(Hand(src).stacks==1 && Close(Mob(1).total,204));
    auto other=src; other.weapon=34;
    if(delayed) Land(Launch(other),1); else Shoot(other,1);
    CHECK(Hand(src).stacks==2 && Close(Mob(1).total,412));
    auto pistol=SourceFor(Overclock,5,1,2);
    Shoot(pistol,1);
    CHECK(Hand(src).stacks==2 && Hand(pistol).stacks==1);
    ReloadStart(src);
    CHECK(!Hand(src).stacks && !Hand(src).combo && Hand(pistol).stacks==1);
    if(delayed) Land(Launch(src),1); else Shoot(src,1);
    CHECK(Hand(src).stacks==1);
    Wait(1.5f);
    if(delayed) Land(Launch(src),1); else Shoot(src,1);
    CHECK(Hand(src).stacks==2);
    Wait(1.51f);
    CHECK(!Hand(src).stacks && !Presentation(src,Player().hero).stacks);
    if(delayed) Land(Launch(src),1); else Shoot(src,1);
    CHECK(Hand(src).stacks==1);
    Spawn(1,200);
    if(delayed) Land(Launch(src),1); else Shoot(src,1);
    CHECK(Hand(src).stacks==1 && Close(Mob(1).total,204));
    auto stale=Launch(src);
    Replace(1,1); Hand(SourceFor(Cryo,2)); Replace(1,1); Hand(src);
    CHECK(!Matches(stale));
    Land(stale,1);
    CHECK(!Hand(src).stacks && Close(Mob(1).total,304));
}
inline void FieldXP(int id,int behavior)
{
    auto src=Start(id,3);
    Spawn(1,115);
    T(1).hp=1;
    if(id==Plague) T().hp=1;
    Shoot(src);
    int xp=Player().xp;
    int kills=sim.kills;
    auto first=(id==Plague?scene.gas[0]:scene.holes[0]).src;
    CHECK(first.actor==1 && Matches(first));
    switch(behavior)
    {
        case 0: src.weapon=2; src.slot.level=4; src.slot.branch=1; Hand(src); break;
        case 1: Death(1); Player().hero.health=0; break;
        case 2: Replace(1,1); Hand(SourceFor(Cryo,3)); Replace(1,1); Hand(src); break;
        case 3: RemovePlayer(1); Join(1,2); xp=0; break;
        case 4: Clear({&sim.config}); break;
    }
    Wait(.3f);
    CHECK(Matches(first)==(behavior<2));
    CHECK(sim.kills-kills==(behavior<=2));
    CHECK(Player().xp-xp==(behavior<2?2:0));
    if (behavior==3)
    {
        Wait(.3f); CHECK(!Count(scene.holes) && !Count(scene.gas));
        CHECK(Player().xp==0 && !Mob(1).impulses && !Mob(1).strikes);
    }
    if (behavior==4) CHECK(!Count(scene.holes) && !Count(scene.gas) && !scene.jobs.count);
}
inline void OldEffects()
{
    for(int id:{Plague,Gravity})
        for(int behavior=0;behavior<=4;++behavior) FieldXP(id,behavior);
    auto src=Start(Fire,3);
    Shoot(src);
    auto old=T().ref;
    Spawn(0);
    Wait(.65f);
    CHECK(!Find(T().ref) && !Mob().strikes && old!=T().ref && T().hp==10000);
    Shoot(src); T().hp=1;
    RemovePlayer(1); Join(1,2);
    Wait(.51f);
    CHECK(T().hp==1 && !Mob().strikes && !Player().xp && !sim.kills);
    src=Start(Plague,4);
    T().hp=1; Shoot(src);
    RemovePlayer(1); Join(1,2);
    auto fresh=SourceFor(Plague,4);
    Spawn(0,150,0,Kind::Ordinary,1); Shoot(fresh);
    Wait(.1f);
    CHECK(Count(scene.gas)==2 && scene.gas[1].src.actor==1 && Close(scene.gas[1].radius,180));
    CHECK(Player().xp==2);
}
inline void RageClock()
{
    for(int mode=0;mode<7;++mode)
    {
        auto src=Start(Pact,4);
        auto& p=Player();
        CHECK(!Prevent(src,p.hero,100,true) && Prevent(src,p.hero,100,false));
        p.hero.health=1;
        auto expiry=scene.people[1].frenzyUntil;
        CHECK(Close(expiry,scene.now+4));
        p.hero.health=78;
        Wait(.01f);
        CHECK(p.hero.health==1);
        p.hero.health=92;
        if(mode==1) { Death(1); ++p.hero.life; }
        if(mode==2) { RemovePlayer(1); Join(1,2); }
        if(mode==3) { ++p.hero.life; }
        if(mode==4) { ++p.generation; }
        if(mode==5) { Replace(1,1); Hand(SourceFor(Cryo,2)); }
        if(mode==6) p.hero.health=0;
        Wait(.011f);
        CHECK(p.hero.health==(mode==0?1:mode==2?60:mode==6?0:92));
        if(mode) { CHECK(!scene.people[1].frenzyUntil); continue; }
        Tick(expiry-.001f);
        CHECK(Presentation(src,p.hero).flags&fx::Frenzy);
        Tick(expiry);
        p.hero.health=77;
        Wait(.1f);
        CHECK(!(Presentation(src,p.hero).flags&fx::Frenzy) && p.hero.health==77);
        CHECK(!scene.people[1].frenzyUntil && !scene.people[1].rageSlot);
        CHECK(!Prevent(src,p.hero,500,false));
        Wait(41);
        CHECK(!Prevent(src,p.hero,500,true) && Prevent(src,p.hero,500,false));
    }
}
inline void FlagsAndCooldown()
{
    auto src=Start(Finale,4);
    Spawn(1,110);
    src.clip=1;
    Shoot(src);
    CHECK(Mob().impulses==1 && !Mob(1).strikes);
    Wait(.07f);
    src.clip=0;
    Shoot(src);
    CHECK(Mob(1).strikes==1 && Mob().impulses==1);
    CHECK(Hand(src).gate>scene.now);
    Wait(.25f);
    CHECK(Mob(1).strikes==1);
    src=Start(Finale,4);
    src.clip=4; Shoot(src); Wait(.03f);
    --src.clip; Shoot(src); Wait(.03f);
    --src.clip; Shoot(src);
    CHECK(Mob().impulses==1 && !Mob().strikes);
    Wait(.08f);
    --src.clip; Shoot(src);
    CHECK(Mob().impulses==2 && !Mob().strikes);
    src=Start(Finale,4);
    Spawn(1,110); Spawn(2,120);
    src.clip=0;
    Open(src,12); Deal(0,60,false,6); Deal(1,60,false,6); CloseShot();
    CHECK(Mob().strikes==1 && Mob(1).strikes==1 && Mob(2).strikes==1 && Player().xp==1);
    CHECK(Mob().impulses==1 && Mob(1).impulses==1 && !Mob(2).impulses);
    Wait(.13f);
    Open(src); Trace(gun,nullptr,{100,0,32},{1,0,0},100,false,true); CloseShot();
    CHECK(Mob(2).strikes==2);
    src=Start(Finale,4);
    Spawn(1,110);
    src.clip=0;
    auto saved=Launch(src);
    Land(saved); Wait(.22f); Land(saved); Wait(.22f);
    CHECK(Mob(1).strikes==1 && Mob().impulses==1);
    src=Start(Finale,4);
    Spawn(1,110);
    src.clip=0;
    Shoot(src); Wait(.05f); Shoot(src);
    CHECK(Mob(1).strikes==1);
    Wait(.06f); CHECK(Mob(1).strikes==1);
    Wait(.015f);
    CHECK(Mob(1).strikes==2 && Hand(src).gate>scene.now);
    Wait(.28f); CHECK(Mob(1).strikes==2 && !Count(scene.fields));
    for(int mode=0;mode<4;++mode)
    {
        auto old=Start(Arc,3);
        CHECK(Gate(old,.32f));
        Replace(1,1);
        src=SourceFor(Finale,4); src.clip=0; src.capacity=1;
        Spawn(1,110);
        const float gate=Hand(src).gate;
        Shoot(src);
        CHECK(Mob(1).strikes==0 && Mob().impulses==0 && Hand(src).gate==gate);
        if(mode==1) { Replace(1,1); Hand(SourceFor(Arc,2)); Replace(1,1); Hand(src); }
        if(mode==2) { RemovePlayer(1); Join(1,2); }
        if(mode==3) Clear({&sim.config});
        Wait(.31f);
        CHECK(!Mob(1).strikes);
        Wait(.025f);
        CHECK(Mob(1).strikes==(mode==0));
        Wait(.5f);
        CHECK(Mob(1).strikes==(mode==0) && !Count(scene.fields));
    }
    src=Start(Finale,5); src.clip=0; Shoot(src);
    CHECK(!Mob().strikes && Presentation(src,Player().hero).reloadTime<1 && Hand(src).gate>scene.now);
    src=Start(Finale,4); src.clip=0; src.consumed=0; Shoot(src);
    CHECK(!Mob().strikes && !Mob().impulses);
    src=Start(Finale,4); src.clip=2; Shoot(src);
    Replace(1,1); auto electric=SourceFor(Arc,3); Hand(electric);
    CHECK(!Gate(electric,.25f));
}
inline void FinalePressure()
{
    for (int fog:{0,48})
    {
        Reset();
        number=Finale; version=4;
        // Keep the large target alive for all 64 queued hits.
        sim.config.power.impact=.01f;
        sim.config.power.focused=.01f;
        Spawn(0,100,0,Kind::Ordinary,1000000);
        Spawn(1,120,0,Kind::Ordinary,1000000);
        const auto before=allocations;
        for (int actor=1;actor<=Players;++actor)
        {
            Join(actor);
            for(int slot=1;slot<=2;++slot)
            {
                auto old=SourceFor(Arc,3,actor,slot);
                Hand(old);
                CHECK(Gate(old,.32f));
                Replace(actor,slot);
                auto last=SourceFor(Finale,4,actor,slot);
                last.clip=0; last.capacity=1;
                Shoot(last);
                CHECK(Hand(last).gate==10.f+.32f);
            }
        }
        for(int n=0;n<fog;++n)
            Fog(SourceFor(Nano,4,n%Players+1),{100,0,32});
        CHECK(!Mob(1).strikes && !Mob().impulses);
        const int loaded=Count(scene.fields);
        CHECK(loaded==fog);
        Wait(.31f);
        CHECK(!Mob(1).strikes);
        Wait(.015f);

        CHECK(Mob(1).strikes==Players*2 && Close(Mob(1).total,Players*2*136000.f*.01f*1.6f));
        CHECK(Count(scene.fields)==fog && !scene.jobs.count && sim.maximumDepth==1);
        Wait(.5f);
        CHECK(Mob(1).strikes==Players*2 && allocations==before && !scene.awaiting);
    }
}
inline void FinaleSequence()
{
    auto src=Start(Finale,4);
    src.clip=0; src.capacity=1;
    Spawn(1,130);
    Shoot(src);
    const auto repeated=gun.src;
    Wait(.14f); Land(repeated); Wait(.14f);

    CHECK(Mob(1).strikes==1 && Mob().impulses==1);
    src=Start(Finale,4);
    src.clip=0; src.capacity=1;
    Spawn(1,130);
    CHECK(Gate(src,.4f));
    for(int i=1;i<=4;++i)
    {
        auto missile=Launch(src);
        Land(missile,0,float(10*i)); Land(missile,0,float(10*i));
        Wait(.05f);
    }
    CHECK(!Mob(1).strikes);
    Wait(.19f); CHECK(!Mob(1).strikes);
    Wait(.02f);
    for(int i=1;i<=4;++i)
    {
        CHECK(Mob(1).strikes==i && Close(Mob(1).total,160.f*i));
        Wait(.11f); CHECK(Mob(1).strikes==i);
        Wait(.015f);
    }
    Wait(1); CHECK(Mob(1).strikes==4 && !Count(scene.fields) && !scene.awaiting);
    for(int mode=0;mode<=4;++mode)
    {
        src=Start(Finale,4);
        src.clip=0;
        Spawn(1,130);
        CHECK(Gate(src,.20f));
        auto saved=Launch(src);
        Land(saved);
        if (mode==0) { Clear({}); Clear({&sim.config}); }
        if (mode==1) { Replace(1,1); Hand(SourceFor(Arc,3)); Replace(1,1); Hand(src); }
        if (mode==2) { RemovePlayer(1); Join(1,2); Hand(SourceFor(Finale,4)); }
        if (mode==3) { Death(1); Player().hero.health=0; }
        if (mode==4) { auto next=src; next.weapon=99; Hand(next); }
        Wait(.22f);
        CHECK(Mob(1).strikes==(mode>=3));
        Wait(.5f);
        CHECK(Mob(1).strikes==(mode>=3) && !Count(scene.fields) && !scene.jobs.count && !scene.awaiting);
    }
}
inline void ParallelRageClock()
{
    auto src=Start(Pact,4);
    auto& p=Player();
    const float commandTime=scene.now+.07f;
    CHECK(Prevent(src,p.hero,100,false,commandTime));
    auto& user=scene.people[1];
    const float until=commandTime+4;
    CHECK(user.frenzyUntil==until && user.escapeAt==commandTime+45);
    CHECK(!RageActive(user,p.generation,p.hero.life,until));
    CHECK(RageActive(user,p.generation,p.hero.life,until-.001f));
    CHECK(!RageActive(user,p.generation+1,p.hero.life,commandTime));
    CHECK(!RageActive(user,p.generation,p.hero.life+1,commandTime));
    CHECK(!Prevent(src,p.hero,100,false,until));
    CHECK(Prevent(src,p.hero,100,false,until-.001f));
    CHECK(!Prevent(src,p.hero,100,true,until-.001f));
    p.hero.health=1; p.armor=94;
    Mend(1,30,15,1,35);
    CHECK(p.hero.health==1 && p.armor==100 && !user.maxBonus);
    Tick(until);
    Mend(1,30,15,1,35);
    CHECK(p.hero.health==31 && p.armor==100);
}
inline void ActiveGasOverlap()
{
    auto src=Start(Plague,4);
    T().hp=1; Shoot(src);
    auto ally=SourceFor(Plague,4,2);
    Spawn(0,130,0,Kind::Ordinary,1);
    Shoot(ally); Wait(.1f);
    CHECK(Count(scene.gas)==2 && Close(scene.gas[0].radius,252) && Close(scene.gas[1].radius,252));
    RemovePlayer(1); Join(1,2);
    Wait(.22f);
    CHECK(scene.gas[1].src.actor==2 && Close(scene.gas[1].radius,180));
    CHECK(!Player().xp && Player(2).xp==2);
}
inline void CancelWhileDelivering()
{
    for(int mode=0;mode<2;++mode)
    {
        auto a=Start(Finale,4), b=SourceFor(Finale,4,1,2);
        a.clip=b.clip=0;
        Hand(b);
        CHECK(Gate(a,.2f) && Gate(b,.2f));
        Shoot(a); Shoot(b);
        CHECK(scene.awaiting==3);
        sim.resetOnEffect=mode==0;
        sim.resetOnDamage=mode==1;
        Wait(.21f);
        CHECK(!Session(a.epoch) && !scene.awaiting && !scene.jobs.count && !scene.jobs.draining);
        CHECK(sim.count==mode && sim.maximumDepth==mode);
    }
}
// Per 10,000 HP, one projectile, rifle. These expected values are
// independent of the implementation and the editable effect schema.
constexpr float LaserPoints[]{0,1356,1944,2616,3750,3750};
constexpr float DeathRayPoints[]{0,1140,1560,2040,2850,2850};
inline void Laser(int tier)
{
    auto src=Start(LaserRound,tier);
    sim.config=fx::Config{};
    const float width=tier==1?8.f:tier==2?14.f:20.f;
    Spawn(1,220);
    Spawn(2,310,12+width);
    Spawn(3,70,13+width); // Outside the main beam, before any prism fork.
    Spawn(4,560);
    sim.wall=500;
    const bool prism=tier==4;
    Shoot(src,0,100,false,9);
    CHECK(Mob().strikes==1 && Close(Mob().total,100+LaserPoints[tier]));
    CHECK(Mob(1).strikes==1 && Mob(2).strikes==1);
    CHECK(!Mob(3).strikes && !Mob(4).strikes && Player().xp==1);
    CHECK(sim.visuals==(prism?3:1) && sim.rolls==0);
    CHECK(!Count(scene.fields) && !scene.jobs.count);
    // A delayed missile reuses the same source. Its impact cannot fire a second beam.
    auto saved=gun.src;
    gun.Begin(saved,Player().hero.at);
    gun.delayed=true;
    Deal(0,10);
    CloseShot();
    CHECK(Mob().strikes==1 && Close(Mob().total,110+LaserPoints[tier]));
    CHECK(sim.visuals==(prism?3:1));
    ++suites;
}

inline void ShotgunRays()
{
    // Without a real Pellet boundary even nine traces through one target
    // belong to one bullet. Separate coincident pellets each own their ray.
    for (unsigned count : {6u,8u,9u,16u})
    {
        auto src=Start(DeathRayRound,3);
        sim.config=fx::Config{};
        Spawn(0,100,0,Kind::Boss,100000);
        const auto before=allocations;
        Open(src,count);
        for (unsigned i=0;i<count;++i)
        {
            Pellet(gun,{1,0,0},0,0);
            Trace(gun,nullptr,{500,0,32},{1,0,0},0,false,false);
        }
        CloseShot();
        CHECK(Mob().strikes==int(count) && Close(Mob().total,21.f*(count+2.4f)));
        CHECK(sim.visuals==1 && Player().xp==1 && !Hand(src).stacks);
        CHECK(sim.discharges==1 && sim.volley.count==count && !sim.volley.spread);
        CHECK(allocations==before);
        Shoot(src,0,100,false,9);
        CHECK(Mob().strikes==int(count)+1 && sim.volley.count==1 && !Hand(src).stacks);
    }
    auto src=Start(DeathRayRound,1);
    sim.config=fx::Config{};
    Spawn(0,300,60); Spawn(1,300,-60); Spawn(2,300,0); Spawn(3,600,120);
    sim.wall=410;
    Open(src,2);
    Pellet(gun,{1,.2f,0},-.2f,0);
    Pellet(gun,{1,-.2f,0},.2f,0);
    CloseShot();
    CHECK(Mob().strikes==1 && Mob(1).strikes==1 && !Mob(2).strikes && !Mob(3).strikes);
    CHECK(sim.volley.pellets[0].horizontal<0 && sim.volley.pellets[1].horizontal>0);
    src=Start(DeathRayRound,4);
    sim.config=fx::Config{};
    Spawn(1,175,129.904f); Spawn(2,175,-129.904f); Spawn(3,120);
    Open(src,2);
    Pellet(gun,{1,0,0},0,0);
    Deal(0,20000); // A native kill still anchors the first six-way effect.
    Pellet(gun,{1,0,0},0,0);
    CloseShot();
    CHECK(Mob(3).strikes==3 && Mob(1).strikes==1 && Mob(2).strikes==1);
    CHECK(sim.visuals==1 && sim.discharges==1 && !sim.volley.spread);
    CHECK(sim.effects==2 && !sim.fx.blast && sim.fx.point[0]==240);
    CHECK(Player().xp==3 && !scene.jobs.count);
    // A 16-ray shot through a full wave requires more than one queue drain.
    src=Start(DeathRayRound,1);
    sim.config=fx::Config{};
    sim.config.deathRay.level_scale=0; // Exact legacy per-pellet value, full queue.
    for (int i=0;i<int(Capacity);++i) Spawn(i,100.f+i);
    Open(src,16);
    for (int i=0;i<16;++i) Pellet(gun,{1,0,0},0,0);
    CloseShot();
    for (int i=0;i<int(Capacity);++i)
        CHECK(Mob(i).strikes==16 && Close(Mob(i).total,9600));
    CHECK(sim.visuals==1 && sim.discharges==1 && !scene.jobs.count && Player().xp==1);
}
inline void DualLasers()
{
    for (int tier=1;tier<=5;++tier)
    {
        const auto src=Start(DeathRayRound,tier);
        sim.config=fx::Config{};
        Spawn(0,100,0,Kind::Boss,100000);
        const auto heap=allocations;
        Open(src,16);
        for (int i=0;i<16;++i) Pellet(gun,{1,0,0},0,0);
        CloseShot();
        const int extra=tier==5;
        const float pellet=21.f+(DeathRayPoints[tier]*.035f-21.f)/16;
        CHECK(Mob().strikes==16+extra && Close(Mob().total,pellet*(16+extra)));
        CHECK(!sim.volley.spread && sim.discharges==1 && sim.volley.count==16);
        CHECK(sim.effects==int(tier>=4) && sim.fx.blast==(tier==5));
        CHECK(!Hand(src).stacks && !M().laserBurn.until && Player().xp==1 && allocations==heap);
        ++suites;
        const auto pulse=Start(LaserRound,tier);
        sim.config=fx::Config{};
        Open(pulse,16);
        for (int i=0;i<16;++i) Pellet(gun,{1,.5f,0},.5f,0);
        CHECK(!gun.rayCount);
        CloseShot();
        CHECK(Mob().strikes==1 && Close(Mob().total,LaserPoints[tier]) && sim.effects==0 && !sim.discharges);
        CHECK(sim.visuals==(tier==4 ? 3 : 1) && Hand(pulse).stacks==int(tier==5));
    }
    auto src=Start(DeathRayRound,4);
    sim.config=fx::Config{};
    for (unsigned i=0;i<6;++i)
        Spawn(int(i)+1,100+ray::Hex[i][0]*160,ray::Hex[i][1]*160);
    Spawn(7,100,130); // Between two arms.
    Spawn(8,230,225.17f); // On an arm outside its maximum length.
    Shoot(src);
    CHECK(sim.effects==1 && !sim.fx.blast && sim.fx.point[0]==200);
    for (int i=0;i<6;++i)
    {
        CHECK(sim.fx.lengths[i]==896);
        CHECK(Close(Mob(i+1).total,i==0 ? 4275.f : 1425.f));
    }
    CHECK(!Mob(7).strikes && !Mob(8).strikes && Close(Mob().total,2950));
    src=Start(DeathRayRound,4);
    sim.wall=150;
    Spawn(1,175,129.904f);
    Shoot(src);
    CHECK(sim.effects==1 && !Mob(1).strikes && sim.fx.lengths[0]==200 && sim.fx.lengths[1]==400);
    src=Start(DeathRayRound,5);
    sim.config=fx::Config{};
    sim.wall=125;
    Spawn(1,100,108); Spawn(2,100,109); Spawn(3,145,30);
    Shoot(src);
    CHECK(sim.effects==1 && sim.fx.blast && Close(Mob().total,5800) && Close(Mob(1).total,2850));
    CHECK(!Mob(2).strikes && !Mob(3).strikes && !M().laserBurn.until);
    // Two different first contacts, one overlapping bystander. Both visuals
    // are valid, the bystander receives just one separate blast component.
    src=Start(DeathRayRound,5);
    Spawn(0,300,60); Spawn(1,300,-60); Spawn(2,300,0);
    Open(src,3);
    Pellet(gun,{1,.2f,0},-.2f,0);
    Pellet(gun,{1,-.2f,0},.2f,0);
    Pellet(gun,{1,-.2f,0},.2f,0);
    CloseShot();
    CHECK(sim.effects==2 && Mob().strikes==2 && Mob(1).strikes==3 && Mob(2).strikes==1);
    CHECK(Player().xp==1 && !scene.jobs.count && sim.maximumDepth==1);
    const auto saved=gun.src;
    gun.Begin(saved,Player().hero.at); gun.delayed=true;
    Deal(0,10); CloseShot();
    CHECK(sim.effects==2 && sim.discharges==1);
    for (int tier : {4,5})
    {
        src=Start(DeathRayRound,tier);
        sim.wall=40;
        Open(src); CloseShot();
        CHECK(!sim.effects && sim.discharges==1 && !Player().xp);
        sim.wall=500; sim.resetOnEffect=true;
        Open(src); CloseShot();
        CHECK(!Session(src.epoch) && !sim.effects && sim.discharges==1 && !scene.jobs.count);
    }
    src=Start(DeathRayRound,5);
    sim.config=fx::Config{};
    for (int i=0;i<int(Capacity);++i) Spawn(i,100.f+i,0,Kind::Boss,100000);
    Open(src,16);
    for (int i=0;i<16;++i) Pellet(gun,{1,0,0},0,0);
    CloseShot();
    for (int i=0;i<int(Capacity);++i) CHECK(Mob(i).strikes==(i<=108 ? 17 : 16));
    CHECK(sim.effects==1 && !scene.jobs.count && scene.jobs.peak<scene.jobs.pending.size());
    auto pulse=Start(LaserRound,5);
    auto other=SourceFor(DeathRayRound,4,1,2);
    Shoot(pulse); Shoot(other);
    const auto secondary=gun.src;
    Shoot(pulse);
    CHECK(Hand(pulse).stacks==2 && !Hand(other).stacks && sim.effects==1 && sim.discharges==1);
    ReloadStart(pulse);
    CHECK(!Hand(pulse).stacks);
    CHECK(Matches(secondary) && Matches(gun.src));
    Replace(1,2);
    CHECK(!Matches(secondary) && Matches(gun.src) && !scene.jobs.count);
}
inline void ArsenalTuning()
{
    // Each multiplier applies to immediate impact only. Keep an unchanged
    // example from every other weight family in the same comparison.
    for (const auto [id,points] : {std::pair{Gravity,98.4375f},{Behead,154.35f},
        {Bounce,157.5f},{Split,157.5f},{Beam,141.75f},{Blast,78.75f},{Execute,141.75f},
        {Arc,78.75f},{Midas,110.25f},{Bomb,78.75f}})
    {
        auto s=Start(id,5);
        sim.config=fx::Config{};
        sim.random=.99f;
        Spawn(0,100,0,Kind::Boss,150000);
        Shoot(s,0,1);
        CHECK(Close(Mob().total,points+1));
        Spawn(0,100,0,Kind::Boss,150000);
        Mob().armor=10000;
        s.slot.powerMult=.8f;
        Wait(1.6f);
        Shoot(s,0,1);
        CHECK(Close(Mob().total,(points*.8f+1)*.5f));
    }
    for (int tier=1;tier<=5;++tier)
    {
        for (unsigned count : {1u,6u,8u,9u,16u})
        {
            auto s=Start(DeathRayRound,tier);
            sim.config=fx::Config{};
            Spawn(0,100,0,Kind::Boss,100000);
            const float single=DeathRayPoints[tier]*.035f;
            const float pellet=21.f+(single-21.f)/float(count);
            Open(s,count);
            for (unsigned i=0;i<count;++i) Pellet(gun,{1,0,0},0,0);
            CloseShot();
            CHECK(Close(Mob().total,(count+(tier==5))*pellet));
            CHECK(Mob().strikes==int(count)+(tier==5) && Player().xp==1);
            // A miss cannot donate its share to another pellet.
            Spawn(0,100,0,Kind::Boss,100000);
            Open(s,count);
            Pellet(gun,{1,0,0},0,0);
            for (unsigned i=1;i<count;++i) Pellet(gun,{0,1,0},0,0);
            CloseShot();
            CHECK(Close(Mob().total,pellet*(1+(tier==5))) && Mob().strikes==1+(tier==5));
        }
    }
    for (int id : {LaserRound,DeathRayRound})
    {
        auto s=Start(id,3);
        sim.config=fx::Config{};
        sim.config.laser.level_scale=sim.config.deathRay.level_scale=0;
        sim.config.laser.damage=sim.config.deathRay.damage=.11f;
        s.slot.powerMult=.8f;
        Shoot(s,0,1);
        CHECK(Close(Mob().total,881));
        Spawn(0);
        s.slot.powerMult=0;
        Shoot(s,0,1);
        CHECK(Mob().total==1 && !Mob().strikes);
    }
    auto s=Start(Bounce,4);
    sim.config=fx::Config{};
    Spawn(1,160,0,Kind::Boss,150000);
    Shoot(s,0,1);
    CHECK(Close(Mob().total,3001) && Close(Mob(1).total,870.1875f));
    s=Start(Split,4);
    sim.config=fx::Config{};
    Spawn(1,160,0,Kind::Boss,150000);
    Shoot(s,0,1);
    CHECK(Close(Mob().total,3001) && Close(Mob(1).total,354.375f));
}
inline void GravityReplacement()
{
    // Old and new centers never overlap. Enable the normal proc, cooldown
    // and expiry sequence and suppress only the periodic crush in this case.
    auto s=Start(Gravity,4);
    sim.config=fx::Config{};
    sim.config.gravity.crush.third=sim.config.gravity.elite_crush=0;
    Spawn(0,100,0,Kind::Boss,150000);
    Spawn(1,800,0,Kind::Boss,150000);
    Shoot(s,0,1);
    const auto old=scene.holes[0].stamp;
    Wait(1.75f);
    CHECK(!Mob().strikes);
    Shoot(s,1,1);
    CHECK(Count(scene.holes)==1 && scene.holes[0].stamp!=old);
    CHECK(Mob().strikes==1 && Close(Mob().total,1280.6875f) && !Mob(1).strikes);
    Wait(.5f);
    CHECK(Mob().strikes==1 && !Mob(1).strikes);
    Wait(2.f);
    CHECK(Mob().strikes==1 && Mob(1).strikes==1 && Close(Mob(1).total,1280.6875f));
    CHECK(!Count(scene.holes) && !scene.jobs.count && sim.maximumDepth==1);
    // Saturation, disconnect, recycled identity and scene change must not
    // credit a new owner, pay twice or re-add a hole during teardown.
    for (int mode=0;mode<5;++mode)
    {
        s=Start(Gravity,5);
        scene.policy.singularities=1;
        Hole(s,T().at,.01f);
        scene.holes[0].pulled=2;
        auto next=SourceFor(Gravity,3,2);
        Hand(next);
        if (mode==1) { RemovePlayer(1); Join(1,2); }
        if (mode==2) sim.resetOnEffect=true;
        if (mode==3) sim.resetOnDamage=true;
        if (mode==4) ++Player().generation;
        Hole(next,{800,0,32},.02f);
        if (mode==0)
        {
            CHECK(scene.jobs.count==1 && scene.jobs.pending[scene.jobs.head].area.src.actor==1);
            CHECK(scene.holes[0].src.actor==2 && Player(2).reserve==34 && Player(2).stamina==8);
        }
        Drain();
        CHECK(!scene.jobs.count && !scene.jobs.draining);
        if (mode==2 || mode==3)
        {
            CHECK(!Session(s.epoch) && !Count(scene.holes) && sim.count==(mode==3));
            continue;
        }
        CHECK(Count(scene.holes)==1 && sim.count==(mode==0));
        if (mode==0) CHECK(Close(Mob().total,150));
        else CHECK(Player(2).reserve==30 && !Player(2).stamina && !Mob().total);
        Wait(2.5f);
        CHECK(!Count(scene.holes) && Player(2).reserve==(mode==0?34:30));
    }
}

inline void LaserSequence()
{
    auto src=Start(LaserRound,4);
    sim.config=fx::Config{};
    Spawn(1,300,44);
    Spawn(2,300,-44);
    Spawn(3,500,88);
    Spawn(4,510,-90);
    Spawn(5,135); // All three rays overlap on this target.
    sim.wall=505;
    Shoot(src);
    CHECK(Mob().strikes==1 && Mob(5).strikes==1);
    CHECK(Close(Mob(1).total,1875) && Close(Mob(2).total,1875) && Close(Mob(3).total,1875));
    CHECK(!Mob(4).strikes && sim.visuals==3);
    src=Start(LaserRound,4);
    Spawn(1,300,44);
    Shoot(src,0,20000);
    CHECK(Mob(1).strikes==1 && sim.visuals==3);
    src=Start(LaserRound,5);
    sim.config=fx::Config{};
    Spawn(0,100,0,Kind::Boss,100000);
    for (int i=0;i<5;++i)
    {
        Shoot(src);
        CHECK(Presentation(src,Player().hero).charge==(i+1)*20);
        CHECK((StateFor(T().ref).laserBurn.until>scene.now)==(i==4));
        Wait(.02f);
    }
    CHECK(Mob().strikes==5 && Close(Mob().total,1156.25f));
    Wait(.25f);
    CHECK(Mob().strikes==6 && Close(Mob().total,1210.9375f));
    Spawn(1,60);
    Shoot(src,1);
    CHECK(Hand(src).stacks==1 && Hand(src).combo==T(1).ref);
    Spawn(1,60);
    Shoot(src,1);
    CHECK(Hand(src).stacks==1);
    Wait(1.1f);
    CHECK(!Presentation(src,Player().hero).charge);
    Shoot(src,1);
    CHECK(Hand(src).stacks==1);
    Open(src);
    Trace(gun,nullptr,{0,500,32},{0,1,0},10,false,true);
    CloseShot();
    CHECK(!Hand(src).stacks);
    src=Start(LaserRound,2);
    sim.wall=50;
    src.slot.perShotOnly=true;
    const auto initial=allocations;
    for (int i=0;i<60;++i)
    {
        Open(src);
        CloseShot();
        Wait(.016f);
    }
    CHECK(sim.visuals==60 && !sim.count && !Player().xp && allocations==initial);
    sim.resetOnTrace=true;
    Open(src);
    CloseShot();
    CHECK(sim.visuals==60 && !scene.jobs.count);
}

// The original 24 enchantments merge an additional component into Modify.
// Laser damage is tested separately because the ray alone owns it.
inline void IndependentPower()
{
    for(int id=Arc;id<=Bomb;++id)
    {
        float last=0;
        for(int tier=1;tier<=5;++tier)
        {
            const auto sample=[&](float raw)
            {
                auto src=Start(id,tier);
                sim.config=fx::Config{};
                sim.random=.5f;
                src.slot.procMult=.5f; src.slot.powerMult=.8f;
                Spawn(0,100,0,Kind::Ordinary,2020);
                if (id==Acid)
                {
                    Shoot(src,0,raw);
                    CHECK(Mob().total==raw && !Mob().strikes);
                    Wait(Step);
                    CHECK(Mob().strikes==1);
                    return Mob().total-raw;
                }
                Open(src);
                Trace(gun,&T(),T().at,{1,0,0},raw,false,false);
                HitPlan plan; plan.target=T();
                float total=Modify(plan,&gun,nullptr,Player().hero,raw);
                CloseShot();
                return total-raw;
            };
            const float low=sample(1), high=sample(850);
            CHECK(low>0 && std::abs(low-high)<.001f);
            CHECK(tier>=5 || low>last);
            last=low;
        }
    }
    for (float raw:{1.f,32.f,750.f})
    {
        auto src=Start(Arc,4);
        sim.config=fx::Config{};
        src.slot.procMult=.5f; src.slot.powerMult=.8f;
        Spawn(0,100,0,Kind::Ordinary,1020);
        Spawn(1,140,0,Kind::Ordinary,2020);
        Spawn(2,180,0,Kind::Ordinary,5300);
        Shoot(src,0,raw);
        CHECK(Close(Mob(1).total,2020*.66f));
        CHECK(Close(Mob(2).total,5300*.66f));
        CHECK(Mob(1).strikes==1 && Mob(2).strikes==1);
    }
}
inline void ArmoredWaves(const char* samples)
{
    // Modern grade 6. Actual wave pairs, including the high-armor late
    // city wave and giant AI. No headshots, random procs or attack bonus.
    struct Wave { int hp, armor; const char* map; Kind kind{Kind::Ordinary}; };
    constexpr Wave waves[]={
        {1020,53,"lostcity"}, {2020,38,"lostcity"}, {4900,530,"lostcity"},
        {5300,380,"lostcity"}, {8100,110,"2gate"}, {40000,550,"evacuate3"},
        {320000,16000,"at_attack"}, {1400150,20085,"trap"},
        {960160,3160,"lostcity",Kind::Elite}, {22500000,1200000,"lastclue",Kind::Boss},
        {18000,0,"siren",Kind::Siren}, {15000,0,"682",Kind::Reptile}
    };
    const auto exercise=[](Wave wave)
    {
        int most[6]{}, least[6]{0,20000,20000,20000,20000,20000};
        for (int id=Arc;id<=Bomb;++id) for (int tier=1;tier<=5;++tier)
        {
            auto src=Start(id,tier);
            sim.config=fx::Config{};
            src.slot.procMult=0;
            src.slot.powerMult=.8f;
            src.slot.pactShots=20;
            sim.random=.5f;
            Spawn(0,100,0,wave.kind,float(wave.hp));
            Mob().armor=float(wave.armor);
            const float reference=wave.hp<=40000 ? float(wave.hp) : 40000+(wave.hp-40000)*.1f;
            constexpr float potency[6]={0,.36f,.64f,.96f,1.5f,1.5f};
            const float unit=potency[tier]*.8f*.1f;
            const float resist=wave.kind==Kind::Boss?.0035f:wave.kind==Kind::Elite?.2f:.05f;
            const float impact=wave.kind==Kind::Ordinary ? reference*unit : float(wave.hp)*(resist*unit);
            // An independent low-end model in the engine's float precision.
            // Large chapter targets accumulate rounding across thousands of hits.
            float hp=float(wave.hp), armor=float(wave.armor);
            int budget=0;
            while (hp>0 && budget<20000)
            {
                const float absorbed=std::min((1+impact)*.5f,2*armor);
                hp-=(1+impact)-absorbed;
                armor-=absorbed*.5f;
                ++budget;
            }
            if (hp>0) std::abort();
            // Corrosion pays on a five-hit cycle. Allow the unfinished
            // cycle to reach its next burst against armor and giant HP.
            if (id==Acid) budget+=4;
            int count=0;
            while(T().hp>0 && count<budget)
            {
                const auto hit=Shoot(src,0,1);
                ++count;
                if (count==1 && !T().Ordinary()) CHECK(!hit.execute && T().hp>0);
                if (id==Arc && count==1)
                {
                    const auto expected=impact+1;
                    CHECK(Close(Mob().total,expected-std::min(expected*.5f,2.f*wave.armor)));
                }
                Wait(.1f);
            }
            CHECK(T().hp==0 && sim.kills==1 && Close(Mob().total,float(wave.hp)));
            CHECK(Player().xp>=(T().Ordinary()?2:15) && (id!=Arc || count==budget));
            most[tier]=std::max(count,most[tier]); least[tier]=std::min(count,least[tier]);
        }
        std::printf("armor %s hp=%d armor=%d kind=%d shots tier1=%d-%d tier2=%d-%d tier3=%d-%d maxA=%d-%d maxB=%d-%d\n",
            wave.map,wave.hp,wave.armor,int(wave.kind),least[1],most[1],least[2],most[2],least[3],most[3],
            least[4],most[4],least[5],most[5]);
    };
    if (!samples) { for (auto wave:waves) exercise(wave); return; }
    // Optional export from the live resource resolver. Each row is
    // <map name> <max HP> <starting armor> <kind>, without probability weights.
    std::ifstream source(samples);
    int hp=0, armor=0, count=0, kind=0;
    std::string name;
    while (source >> name)
    {
        if (!(source >> hp >> armor >> kind) || name.size()>63 || hp<1 || hp>50000000 ||
            armor<0 || armor>hp/2 || kind<0 || kind>int(Kind::Reptile)) std::abort();
        exercise({hp,armor,name.c_str(),Kind(kind)});
        ++count;
    }
    CHECK(count>0 && source.eof() && !source.bad());
    std::printf("resolved waves %d, independent armor cases %d\n",count,count*120);
}
inline void RetiredPool()
{
    for (int mode=0;mode<4;++mode)
    {
        auto src=Start(Plague,3);
        sim.config=fx::Config{};
        Spawn(1,130);
        T().hp=1; Shoot(src);
        const auto end=scene.gas[0].end;
        CHECK(Close(end,scene.now+7));
        if (mode==0) { src.weapon=1; src.slot.level=4; src.slot.branch=1; Hand(src); }
        if (mode==1) { Death(1); Player().hero.health=0; }
        if (mode==2) { Replace(1,1); Hand(SourceFor(Cryo,3)); }
        if (mode==3) { Replace(1,1); Hand(SourceFor(Plague,3)); }
        T(1).hp=1;
        Wait(.3f);
        CHECK(sim.kills==2 && Mob(1).strikes==1);
        CHECK(Close(scene.gas[0].end,end+(mode<2?1.5f:0.f)));
        Wait(7);
        CHECK(Count(scene.gas)==int(mode<2));
        Wait(2);
        CHECK(!Count(scene.gas));
    }
    for (int id:{Acid,Fire})
    {
        auto src=Start(id,5);
        Spawn(1,130);
        Shoot(src,0,100,false,id==Acid?4:1);
        T().hp=1;
        Replace(1,1);
        auto fresh=SourceFor(Nano,3);
        Hand(fresh); Shoot(fresh);
        CHECK(!T().hp && !M(1).fire.until && !M(1).acid);
    }
}
inline void FuryStrike()
{
    auto src=Start(Fury,4);
    sim.config=fx::Config{};
    src.slot.powerMult=.8f;
    T().hp=1; Shoot(src);
    const auto& user=scene.people[1];
    Spawn(0,100,0,Kind::Ordinary,2020);
    CHECK(Close(user.strike,.1008f));
    CHECK(Strike(user,T(),0)==0);
    for (float raw:{1.f,360.f,850.f})
    {
        CHECK(Close(Strike(user,T(),raw)-raw,2020*.1008f));
        Spawn(1,120,0,Kind::Siren,18000);
        CHECK(Close(Strike(user,T(1),raw)-raw,18000*.1008f*.05f));
    }
    Wait(3.01f);
    CHECK(Strike(user,T(),360)==360);
    T().hp=1; Shoot(src); Death(1);
    CHECK(Strike(user,T(),1)==1);
}
inline void ResistanceAndSupport()
{
    auto src=Start(Acid,4);
    sim.config=fx::Config{};
    src.slot.powerMult=.8f;
    for (auto [kind,hp,point,limit]:std::array{
        std::array<float,4>{float(Kind::Ordinary),2020,242.4f,4040},
        std::array<float,4>{float(Kind::Elite),2020,48.48f,909},
        std::array<float,4>{float(Kind::Siren),18000,108,2700},
        std::array<float,4>{float(Kind::Reptile),15000,90,2250},
        std::array<float,4>{float(Kind::Boss),1000000,420,25000}})
    {
        Spawn(0,100,0,Kind(int(kind)),hp);
        T().hp=hp*.01f;
        CHECK(Close(TargetDamage(T(),.12f),point) && Close(TargetDamage(T(),100),limit));
    }
    Spawn(0,100,0,Kind::Ordinary,2020);
    CHECK(!TargetDamage(T(),-1) && !TargetDamage(T(),std::numeric_limits<float>::infinity()));
    Corrode(src,T(),1);
    for (float raw:{1.f,32.f,850.f})
    {
        HitPlan team, environment;
        team.target=environment.target=T();
        CHECK(Modify(team,nullptr,nullptr,Player(2).hero,raw,true)==raw && team.armor==1);
        CHECK(Modify(environment,nullptr,nullptr,Player(2).hero,raw,false)==raw);
        M().marked={src,scene.now+1,.4f};
        CHECK(Close(Modify(team,nullptr,nullptr,Player(2).hero,raw,true)-raw,2020*.168f*.4f));
        M().marked={};
    }
    Wait(1.01f);
    CHECK(Close(Mob().total,2020*.12f*1.2f) && Mob().piercing);
    Spawn(0,100,0,Kind::Elite,2020);
    Corrode(src,T(),5);
    Drain(); Wait(1.f);
    // The MAX A post-burst bonus is in HP, outside target resistance.
    CHECK(Close(Mob().total,2020*(.80f+.12f)*1.2f*.2f+30.3f));
    src=Start(Blast,5);
    sim.config=fx::Config{};
    src.slot.powerMult=.8f;
    CHECK(Close(Wall(src,31,60000)-31,2160) && Close(Wall(src,850,60000)-850,2160));
    CHECK(Wall(src,31,0)==31);
    src.slot.powerMult=0;
    Spawn(1,140);
    Shoot(src,0,31);
    CHECK(Close(Mob().total,31) && !Mob(1).strikes && Wall(src,31,60000)==31);
    src=Start(Pact,5);
    sim.config=fx::Config{};
    src.slot.pactShots=1; src.slot.powerMult=.8f;
    Spawn(0,100,0,Kind::Ordinary,150);
    Spawn(1,120,0,Kind::Ordinary,5300);
    Open(src); CloseShot();
    CHECK(Close(Mob().total,144) && Close(Mob(1).total,5300*.96f));
}
inline void RepeatedImpacts()
{
    auto src=Start(Arc,4);
    Open(src,9);
    Deal(0,10);
    Deal(0,10);
    Spawn(1,145);
    Deal(1,10);
    Deal(0,10);
    CHECK(Close(Mob().total,130) && Close(Mob(1).total,110));
    Spawn(0);
    Deal(0,10);
    CHECK(Close(Mob().total,110));
    CloseShot();
    for (int id:{Cryo,Acid})
    {
        src=Start(id,1);
        Open(src,3);
        for (int i=0;i<3;++i) Deal(0,10);
        CloseShot();
        CHECK(Close(Mob().total,id==Cryo?130.f:30.f));
        CHECK((id==Cryo?M().frost:M().acid)==3 && Player().xp==1);
        if (id==Acid) { Wait(.25f); CHECK(Close(Mob().total,36)); }
    }
    src=Start(Nano,4);
    const auto a=Launch(src), b=Launch(src);
    Land(a); Land(b); Land(a);
    CHECK(Close(Mob().total,500));
    Spawn(0); Land(a);
    CHECK(Close(Mob().total,200));
    Spawn(1,165); Land(a,1);
    CHECK(Close(Mob(1).total,200));
    src=Start(Roulette,5);
    sim.config=fx::Config{};
    Spawn(0,100,0,Kind::Boss,5000000);
    Open(src);
    HitPlan critical;
    critical.target=T();
    const float total=Modify(critical,&gun,nullptr,Player().hero,12000);
    CHECK(critical.jackpot && Close(total,17000));
    const auto amplified=Final(critical,total*2);
    CHECK(Close(amplified,29000) && Close(Final(critical,amplified),amplified));
    CloseShot();
}
inline void AcidCycles()
{
    // Count pellets at each accepted damage boundary. A late lethal pellet
    // still pays the splash, without counting a new XP award for that shot.
    for (const bool merged:{false,true})
    {
        auto src=Start(Acid,3);
        Spawn(1,140);
        Open(src,11);
        if (merged) Deal(0,110,false,11);
        else for (int n=0;n<11;++n) Deal(0,10);
        CHECK(!Mob(1).strikes && M().acid==1 && Player().xp==1);
        CHECK(sim.ruptures==(merged?1:2) && sim.contacts==(merged?0:9) && !sim.transfers);
        CloseShot();
        CHECK(Mob().strikes==2 && Mob(1).strikes==2 && Close(Mob().total,270));
        CHECK(Close(Mob(1).total,160) && M(1).acid==1 && sim.maximumDepth==1);
        src=Start(Acid,3);
        Spawn(1,140); T().hp=50;
        Open(src,5);
        if (merged) Deal(0,50,false,5);
        else for (int n=0;n<5;++n) Deal(0,10);
        CloseShot();
        CHECK(!T().hp && sim.kills==1 && !Mob().strikes);
        CHECK(sim.ruptures==1 && !sim.transfers);
        CHECK(Player().xp==3); // One accepted proc plus two ordinary-kill XP.
        CHECK(Mob(1).strikes==1 && M(1).acid==1 && Close(Mob(1).total,80));
    }
    auto src=Start(Acid,3);
    auto peer=SourceFor(Acid,4,2);
    Spawn(1,140); Spawn(2,308);
    Shoot(peer,1,1,false,4);
    Shoot(src,0,1,false,5);
    CHECK(M(1).acid==4 && M(1).corroded.src.actor==2 && !M(2).corroded.until);
    CHECK(Mob(1).strikes==1 && !Mob(2).strikes);
    Shoot(peer,1);
    CHECK(!M(1).acid && M(2).acid==1 && Mob(2).strikes==1 && M().acid==1);
    CHECK(Player().xp==1 && Player(2).xp==2 && sim.maximumDepth==1);
    src=Start(Acid,5);
    Spawn(1,140); Shoot(src,0,1,false,4);
    T().hp=1; Wait(Step);
    CHECK(!T().hp && M(1).acid==2 && !Mob(1).strikes);
    CHECK(sim.transfers==1 && !sim.ruptures);
    T(1).hp=1; Spawn(2,165); Wait(Step);
    CHECK(!T(1).hp && M(2).acid==1 && !Mob(2).strikes);
    src=Start(Acid,5);
    Spawn(1,140);
    Shoot(src,0,1,false,4);
    T().hp=1;
    Tick(scene.now+8); // final tick must retain its source until death.
    CHECK(sim.kills==1 && M(1).acid==2 && !M().corroded.until);
    src=Start(Acid,1);
    Shoot(src,0,1); Tick(scene.now+2);
    CHECK(Close(Mob().total,17) && Mob().strikes==1);
    Wait(4); Wait(1);
    CHECK(Close(Mob().total,49) && !M().acid && !M().corroded.until);
    Shoot(src,0,1);
    CHECK(M().acid==1 && Close(M().corroded.next,scene.now+Step));
    src=Start(Acid,4);
    Spawn(1,140); Shoot(src,0,1,false,5);
    const auto paid=Mob().total;
    CHECK(M().nextAcid>scene.now);
    RemovePlayer(1); Join(1,2);
    Wait(2);
    CHECK(Mob().total==paid && !M().nextAcid && !M().corroded.until && !M(1).acid);
    src=Start(Acid,4);
    Shoot(src,0,1,false,5);
    Spawn(0); Wait(2);
    CHECK(T().hp==10000 && !M().acid && !M().nextAcid && !M().corroded.until);
    for (int mode=0;mode<3;++mode)
    {
        src=Start(Acid,3);
        Spawn(1,120);
        sim.resetOnEffect=mode==0;
        sim.resetOnDamage=mode==1;
        sim.resetOnTrace=mode==2;
        const auto epoch=scene.epoch;
        Shoot(src,0,1,false,5);
        CHECK(!Session(epoch) && !scene.jobs.count && !scene.jobs.draining);
        CHECK(T(1).hp==10000 && !Find(T(1).ref));
    }
    src=Start(Acid,1);
    sim.config.acid.stacks=1;
    sim.config.acid.duration.first=.1f;
    sim.config.acid.radius=20;
    Spawn(1,132); Spawn(2,133);
    Shoot(src);
    CHECK(!M().acid && !M(1).acid && Mob(1).strikes==1 && !Mob(2).strikes);
    Wait(Step);
    CHECK(Close(Mob().total,172) && Close(Mob(1).total,72) && !M(1).corroded.until);
    for (int tier:{3,4})
    {
        src=Start(Acid,tier);
        Spawn(0,100,0,Kind::Elite);
        Mob().armor=200;
        Shoot(src);
        CHECK(Close(Mob().armor,175) && Close(Mob().total,50));
        Wait(Step);
        CHECK(Close(Mob().total,tier==4?53.f:51.5f) && Mob().piercing==(tier==4));
    }
}
inline void BombFrequency()
{
    for (int tier=1;tier<=5;++tier)
    {
        auto src=Start(Bomb,tier);
        const float rate=tier==1?.50f:tier==2?.65f:.80f;
        const float icd=tier==1?.50f:tier==2?.35f:.20f;
        Spawn(1,140);
        sim.random=rate;
        Shoot(src);
        CHECK(sim.rolls==1 && !M().bomb.end && !Hand(src).gate);
        sim.random=std::nextafter(rate,0.f);
        Shoot(src);
        const float end=M().bomb.end, ready=scene.now+icd;
        CHECK(sim.rolls==2 && end==scene.now+2 && Hand(src).gate==ready);
        Tick(std::nextafter(ready,0.f)); Shoot(src,1);
        CHECK(sim.rolls==2 && !M(1).bomb.end);
        Tick(ready); Shoot(src);
        CHECK(sim.rolls==2 && M().bomb.end==end && Hand(src).gate==ready);
        Shoot(src,1);
        CHECK(sim.rolls==3 && M(1).bomb.end==scene.now+2 && Player().xp==2);
        src=Start(Bomb,tier); src.slot.perShotOnly=true;
        Spawn(1,140);
        sim.random=rate;
        Open(src,9);
        Deal(0,10,false,4); Deal(0,10); Deal(1,10,false,4);
        CloseShot();
        CHECK(sim.rolls==1 && !M().bomb.end && !M(1).bomb.end);
        for (float mult:{1.f,.5f,.7f,1.8f,3.f})
        {
            src=Start(Bomb,tier);
            src.slot.procMult=mult;
            int hits=0;
            // A complete uniform grid isolates the probability from recoil,
            // cooling and already occupied targets, without a flaky RNG test.
            for (int n=0;n<1000;++n)
            {
                Spawn(0);
                sim.random=(n+.5f)/1000.f;
                Shoot(src);
                hits+=M().bomb.end>scene.now;
                scene.now+=1.f;
            }
            CHECK(hits==int(std::round(1000*std::min(1.f,rate*mult))));
            if (mult==1) std::printf("bomb tier %d: %d/1000, cooldown %.2f s\n",tier,hits,double(icd));
        }
    }
}
inline void Stress(bool lasers,bool acidBomb=false,bool deathRay=false)
{
    Reset();
    sim.config=fx::Config{};
    number=0; version=0;
    const std::array<int,4> kinds{Arc,Blast,Gravity,Fire};
    std::array<Source,16> loadout;
    for (int i=0;i<16;++i)
    {
        Join(i+1);
        auto& src=loadout[i];
        src=acidBomb ? SourceFor(i%4<2?Acid:Bomb,4+i%2,i+1) :
            lasers ? SourceFor(deathRay?DeathRayRound:LaserRound,4+i%2,i+1) : SourceFor(kinds[i%4],4,i+1);
        src.slot.perShotOnly=(i%8)>=4;
        src.slot.procMult=src.slot.perShotOnly?1.f:.5f;
        src.slot.powerMult=src.slot.perShotOnly?1.f:.8f;
        Hand(src);
    }
    for (int i=0;i<int(Capacity);++i) Spawn(i,70.f+(i%17)*29,(i/17)*28.f,
        i==200?Kind::Siren:i==201?Kind::Reptile:Kind::Ordinary,100000.f);
    constexpr int frames=6000;
    std::array<long long,frames> times{};
    using Clock=std::chrono::steady_clock;
    const auto start=Clock::now();
    const auto initial=allocations;
    int shots=0, pellets=0;
    for (int frame=0;frame<frames;++frame)
    {
        const auto timestamp=Clock::now();
        Tick(10.f+frame*.01f);
        for (int i=0;i<16;++i)
        {
            const auto& src=loadout[i];
            const int interval=src.slot.perShotOnly?20:5;
            if ((frame+i)%interval) continue;
            const int count=src.slot.perShotOnly?9:1;
            const int victim=(frame*13+i*17)%int(Capacity);
            if (T(victim).hp<=0) Spawn(victim,70.f+victim%17*29,victim/17*28.f,T(victim).kind,100000.f);
            if (deathRay)
            {
                Open(src,count);
                for (int pellet=0;pellet<count;++pellet)
                {
                    const auto aim=(T(victim).at-gun.origin).Unit();
                    Pellet(gun,aim,0,0);
                }
                Deal(victim,30,frame%25==0,count);
                CloseShot();
            }
            else Shoot(src,victim,30,frame%25==0,count);
            ++shots; pellets+=count;
        }
        times[frame]=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-timestamp).count();
    }
    const auto elapsed=std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-start).count();
    const auto allocated=allocations-initial;
    std::sort(times.begin(),times.end());
    std::printf("host simulation: 60 s, %d frames, 16 shooters, %u targets, %d shots/%d pellets, "
        "%d secondary, peak pending %u, nesting %d, operator new calls %lu, elapsed %lld ms, P95 %lld ns, scene %zu bytes\n",
        frames,unsigned(Capacity),shots,pellets,sim.count,scene.jobs.peak,sim.maximumDepth,allocated,elapsed,
        times[frames*95/100],sizeof(scene));
    CHECK(!allocated && sim.count>10000 && sim.maximumDepth==1 && !scene.jobs.count);
    CHECK(scene.jobs.peak<scene.jobs.pending.size());
    CHECK(Count(scene.holes)<=8 && Count(scene.gas)<=16);
    CHECK(!Mob(200).impulses && !Mob(201).impulses);
}
}
int main(int argc,char** argv)
{
    if (argc>2) return 2;
    for (int tier=1;tier<=5;++tier)
    {
        rig::Core(tier); rig::Elemental(tier); rig::Arsenal(tier); rig::Laser(tier);
    }
    rig::DualLasers();
    CHECK(rig::suites==130);
    rig::LaserSequence();
    rig::ShotgunRays();
    rig::ArsenalTuning(); rig::GravityReplacement();
    rig::IndependentPower(); rig::ResistanceAndSupport(); rig::RetiredPool(); rig::FuryStrike();
    rig::ArmoredWaves(argc==2?argv[1]:nullptr); rig::RepeatedImpacts();
    rig::Boundaries();
    rig::AcidCycles(); rig::BombFrequency();
    rig::Stress(false);
    std::printf("corrosion/bomb ");
    rig::Stress(false,true);
    std::printf("laser prism/focus ");
    rig::Stress(true);
    std::printf("death ray hex/blast ");
    rig::Stress(true,false,true);
    rig::MedicalReplacement(); rig::FogLifecycle();
    rig::OverclockMissile(false); rig::OverclockMissile(true);
    rig::OldEffects(); rig::FlagsAndCooldown(); rig::RageClock();
    rig::FinalePressure(); rig::FinaleSequence(); rig::CancelWhileDelivering();
    rig::ActiveGasOverlap(); rig::ParallelRageClock();
    std::printf("battle: %d tier/branch scenarios, %d checks, %d failed\n",
        rig::suites,rig::checks,rig::failures);
    return rig::failures?1:0;
}
