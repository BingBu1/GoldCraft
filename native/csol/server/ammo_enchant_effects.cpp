// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "ammo_enchant.h"
#include "scenario/special/raid.h"
#include "ammo_enchant_weapon.h"
#include "ammo_enchant_effects_runtime.hpp"
#include "custom/weapon_mastery.h"
#include "scenario/core/game_rules_gate.h"
#include "scenario/core/scenario_breakable.h"
#include "scenario/core/scenario_runtime.h"
#include "scenario/core/scenario_drops.h"
#include "scenario/core/scenario_entity_lookup.h"
#include "scenario/monsters/scenario_monster_factory.h"
#include "scenario/monsters/scenario_monster_pool.h"
#include "weapons/ammo_registry.h"
#include "weapons/weapon_slots.h"
#include "weapons/wpn_cannon.h"
#include "entity_state.h"

#include "ammo_enchant_effects_direct.inl"
#include "ammo_enchant_effects_zones.inl"
#include "ammo_enchant_effects_procs.inl"
#include "ammo_enchant_effects_dispatch.inl"

namespace csol::scenario::enchant::fx
{
namespace sdk
{
using namespace battle;
static_assert(Capacity==CCSOLMonsterPool::CombatCapacity);
struct Identity
{
    EntityHandle<CBasePlayer> entity;
    Stamp generation{};
};
struct HitContext
{
    HitPlan plan;
    Shot* shot{};
    Stamp epoch{};
};
struct Delivery
{
    const Packet* packet;
    bool killed{};
};
// GoldSrc invokes these callbacks on the game thread. A nested unrelated
// attack masks the outer source regardless of whether it is enchanted.
CCSOLMonsterPool* pool{};
std::shared_ptr<const CSOLScenarioEntityAccess> access;
std::array<Identity,Players+1> users;
struct NetworkId { Stamp lease{}; int index{}; };
std::array<NetworkId,Capacity> network;
std::array<Shot,8> shots;
std::array<HitContext,16> hits;
unsigned shotDepth{}, hitDepth{}, guard{};
Delivery* delivery{};
const CSOLAmmoEnchantShot* current{};
Hit* currentHit{};

inline Point P(const Vector& v) { return {v.x,v.y,v.z}; }
inline Vector V(Point v) { return {v.x,v.y,v.z}; }
inline bool Ready()
{
    return pool && scene.policy.effects && access && access->Allowed() && pool->EntityAccessAllowed();
}
inline bool Connected(const CBasePlayer* p)
{
    return p && !p->has_disconnected && p->m_iTeam==CT && p->m_iJoiningState==JOINED &&
        (p->pev->flags&FL_CLIENT) && !(p->pev->flags&(FL_KILLME|FL_PROXY|FL_DORMANT));
}
inline bool Living(const CBasePlayer* p)
{
    return Connected(p) && p->pev->deadflag==DEAD_NO && p->pev->health>0 &&
        !(p->pev->flags&FL_SPECTATOR);
}
inline CBasePlayer* Get(int index,bool living=true)
{
    if (index<1 || index>Players || !Ready()) return nullptr;
    auto& user=users[index];
    auto* p=user.entity.Get<CBasePlayer>();
    if (!p)
    {
        const auto epoch=scene.epoch;
        const auto retained=access;
        p=dynamic_cast<CBasePlayer*>(CSOL_ScenarioPlayerEntity(index,retained));
        if (!Session(epoch) || !Connected(p)) return nullptr;
        user.entity=p;
        user.generation=0;
    }
    return (living?Living(p):Connected(p))?p:nullptr;
}
inline CBasePlayerWeapon* Gun(CBasePlayer& player)
{
    auto* gun=dynamic_cast<CBasePlayerWeapon*>(player.m_pActiveItem);
    return gun && gun->m_pPlayer==&player && gun->pev->owner==player.edict() &&
        !(gun->pev->flags&FL_KILLME)?gun:nullptr;
}
inline Hero Describe(CBasePlayer& player,int index,bool full=false)
{
    Hero hero;
    hero.index=index;
    hero.life=player.m_iNumSpawns;
    hero.money=player.m_iAccount;
    hero.health=player.pev->health;
    hero.maximum=player.pev->max_health;
    hero.at=P(player.pev->origin+(player.pev->mins+player.pev->maxs)*.5f);
    if (full)
    {
        Vector forward;
        UTIL_MakeVectorsPrivate(player.pev->v_angle,forward,nullptr,nullptr);
        hero.forward=P(forward);
        if (auto* gun=Gun(player)) hero.capacity=gun->iMaxClip();
    }
    return hero;
}
inline Source Capture(CBasePlayer& p,const CBasePlayerWeapon* gun,int hand=0)
{
    if (!Ready() || !Connected(&p)) return {};
    const auto epoch=scene.epoch;
    const EntityHandle<CBasePlayer> entity(&p);
    const int index=p.entindex();
    if (!Session(epoch) || index<1 || index>Players || entity.Get<CBasePlayer>()!=&p) return {};
    const EntityHandle<CBasePlayerWeapon> weapon(gun);
    const auto slot=Host::SlotFor(p,gun,hand);
    if (!slot || !Session(epoch) || entity.Get<CBasePlayer>()!=&p ||
        (gun && weapon.Get<CBasePlayerWeapon>()!=gun)) return {};
    auto& identity=users[index];
    if (identity.generation && (identity.generation!=slot.generation || identity.entity.Get<CBasePlayer>()!=&p))
        RemovePlayer(index);
    identity.entity=&p;
    identity.generation=slot.generation;
    Source src{slot,epoch,0,index,p.m_iNumSpawns};
    if (gun)
    {
        src.weapon=gun->m_iId;
        src.clip=gun->m_iClip;
        src.capacity=gun->iMaxClip();
    }
    return src;
}
inline Ref Key(CCSOLScenarioMonster& m)
{
    if (!Ready() || m.Pool()!=pool) return {};
    return {m.Slot(),pool->Lease(m)};
}
inline CCSOLScenarioMonster* Resolve(Ref ref)
{
    return Ready() && ref ? pool->ResolveLease(ref.index,ref.lease,true) : nullptr;
}
inline bool VitalStats(CCSOLScenarioMonster& m,Ref ref,Target& t,bool alive)
{
    if (!ref || !m.Type()) return false;
    const auto* v=m.pev;
    if (alive && (v->deadflag!=DEAD_NO || v->health<=0 || v->takedamage==DAMAGE_NO ||
        (v->flags&FL_KILLME) || v->team==CT || !pool->Borrowed(m))) return false;
    const auto& type=*m.Type();
    if (ref.index==CCSOLMonsterPool::SpecialSlot(CSOLSpecialKind::SirenHead)) t.kind=Kind::Siren;
    else if (ref.index==CCSOLMonsterPool::SpecialSlot(CSOLSpecialKind::Scp682)) t.kind=Kind::Reptile;
    else if (type.id==32800) t.kind=Kind::Elite;
    else if (type.propensity!=0 && !(type.propensity==2 && type.priority==2 && type.skill>=1000)) return false;
    else if (type.skill>=1000) t.kind=Kind::Boss;
    else if (!type.priority && CSOL_AppliesOrdinaryMonsterPhaseRules(type)) t.kind=Kind::Ordinary;
    else t.kind=Kind::Elite;
    t.ref=ref;
    t.hp=v->health;
    t.maximum=std::max(t.hp,v->max_health);
    return true;
}
inline bool Describe(CCSOLScenarioMonster& m,Ref ref,Target& t,bool alive=true)
{
    if (!VitalStats(m,ref,t,alive)) return false;
    const auto* v=m.pev;
    t.at=P(v->origin+(v->mins+v->maxs)*.5f);
    t.half=P((v->maxs-v->mins)*.5f);
    t.foot={t.at.x,t.at.y,v->origin.z+v->mins.z};
    if (!t.at.Finite() || !t.half.Finite() || t.half.x<0 || t.half.y<0 || t.half.z<0) return false;
    auto& id=network[ref.index];
    if (id.lease!=ref.lease)
    {
        const auto epoch=scene.epoch;
        const int index=m.entindex();
        if (!Session(epoch) || !Ready() || pool->ResolveLease(ref.index,ref.lease,alive)!=&m) return false;
        id={ref.lease,index};
    }
    t.entity=id.index;
    return true;
}
inline const Packet* Secondary(CCSOLScenarioMonster& target)
{
    if (!guard || !delivery || !delivery->packet) return nullptr;
    const auto& p=*delivery->packet;
    if (!Session(p.source.epoch) || Key(target)!=p.victim) return nullptr;
    return &p;
}
inline bool By(const Source& src,const entvars_t* attacker)
{
    if (!attacker || !Session(src.epoch) || src.actor<1 || src.actor>Players || !Ready()) return false;
    const auto& owner=users[src.actor];
    const auto* p=owner.entity.Get<CBasePlayer>();
    return Connected(p) && p->pev==attacker && owner.generation==src.slot.generation;
}
inline void Purge()
{
    for (auto& user:users) { user.entity.Set(nullptr); user.generation=0; }
    network.fill({});
}
}

namespace battle::host
{
bool Read(std::size_t index,Target& result)
{
    auto* monster=sdk::Ready()?sdk::pool->At(index):nullptr;
    return monster && sdk::Describe(*monster,sdk::Key(*monster),result);
}
bool Current(Ref ref,Target& result)
{
    auto* m=sdk::Resolve(ref);
    return m && sdk::Describe(*m,ref,result);
}
Hero Player(int index)
{
    auto* p=sdk::Get(index);
    return p?sdk::Describe(*p,index,true):Hero{};
}
bool Alive(const Source& src,bool living)
{
    if (!sdk::Ready() || src.actor<1 || src.actor>Players) return false;
    const auto& id=sdk::users[src.actor];
    const auto* p=id.entity.Get<CBasePlayer>();
    return id.generation==src.slot.generation && sdk::Connected(p) &&
        (!living || (sdk::Living(p) && p->m_iNumSpawns==src.life));
}
float Random() { return RANDOM_FLOAT(0.f,1.f); }
Point Stop(Point from,Point to)
{
    TraceResult trace{};
    UTIL_TraceLine(sdk::V(from),sdk::V(to),ignore_monsters,nullptr,&trace);
    return trace.fAllSolid || trace.fStartSolid?from:sdk::P(trace.vecEndPos);
}
bool Visible(Point from,Point to)
{
    if ((from-to).Squared()<.001f) return true;
    TraceResult trace{};
    UTIL_TraceLine(sdk::V(from),sdk::V(to),ignore_monsters,nullptr,&trace);
    return !trace.fAllSolid && !trace.fStartSolid && trace.flFraction>=.9999f;
}
bool Damage(const Packet& packet)
{
    if (!Owner(packet.source) || sdk::guard) return false;
    auto* attacker=sdk::Get(packet.source.actor,false);
    auto* target=sdk::Resolve(packet.victim);
    if (!attacker || !target || target->pev->team==static_cast<int>(attacker->m_iTeam) || sdk::pool->Busy()) return false;
    const CSOLAmmoEnchantDamageGuard lock;
    sdk::Delivery delivery{&packet};
    auto* previous=sdk::delivery;
    sdk::delivery=&delivery;
    // A successful lethal hit may return FALSE. The ordinary and special
    // Commit hooks set delivery.killed after their phase/death guards.
    target->TakeDamage(attacker->pev,attacker->pev,packet.damage,DMG_BULLET);
    sdk::delivery=previous;
    return delivery.killed && Session(packet.source.epoch);
}
void Impulse(Ref ref,Point velocity,bool launch)
{
    auto* m=sdk::Resolve(ref);
    if (!m || !m->Type() || m->Type()->priority || !CSOL_AppliesOrdinaryMonsterPhaseRules(*m->Type()) ||
        m->HostState().knockbackBlocked || m->HostState().frozenRemaining>0 || Frozen(*m)) return;
    const auto dir=sdk::V(velocity);
    if (launch)
    {
        m->ApplyCofMeleeControl(dir,dir.Length2D(),.1f);
        if (velocity.z>0 && sdk::Resolve(ref)==m)
        {
            m->pev->flags&=~FL_ONGROUND;
            m->pev->velocity.z=velocity.z;
        }
    }
    else m->HostState().soulControl.Impulse(gpGlobals->time,dir.x,dir.y,dir.Length2D(),Step);
}
void Effect(const Source& src,Event event,Point from,Point to,int start,int end,float radius,float duration)
{
    if (!Owner(src)) return;
    if (IsRay(src.slot.id) && (event==Event::Hit || event==Event::ProcA))
    {
        Host::Laser(src.actor,sdk::V(from),sdk::V(to),radius,event==Event::ProcA,src.slot.id==DeathRayRound);
        // The two forks share the main discharge. Revalidate after the
        // visual callback, which can retire the owner or change the map.
        if (event==Event::ProcA || !Owner(src)) return;
    }
    const int effect=src.slot.id==LaserRound && event==Event::Attach ? Fire : src.slot.id;
    world::Emit(src.actor,effect,event,sdk::V(from),sdk::V(to),
        start,end,radius,duration,src.slot.level,src.slot.branch);
}
void Feedback(int index,Cue cue)
{
    if (auto* p=sdk::Get(index)) Host::Feedback(*p,cue);
}
void Experience(const Source& src,int amount)
{
    if (auto* p=sdk::Get(src.actor,false);p && Alive(src,false)) Host::GainXP(*p,src.slot,amount);
}
bool Stamina(int index,float amount)
{
    auto* p=sdk::Get(index);
    return p && Host::Stamina(*p,amount);
}
void Kick(int index,float seconds,float duration)
{
    if (auto* p=sdk::Get(index)) Host::ReduceKick(*p,seconds,duration);
}
void Cleanse(int index)
{
    if (auto* p=sdk::Get(index)) Host::Cleanse(*p);
}
void SpeedChanged(int index)
{
    if (auto* p=sdk::Get(index)) p->ResetMaxSpeed();
}
float Heal(int index,float health,float armor,float conversion,float cap)
{
    auto* p=sdk::Get(index);
    if (!p) return 0;
    const float maxArmor=Host::MaxArmor(*p);
    if (sdk::Get(index)!=p) return 0;
    // Preserve ordinary armor. A denied heal cannot create bonus armor.
    if (HealthLocked(*p)) health=conversion=0;
    auto& v=*p->pev;
    const float healed=std::clamp(v.max_health-v.health,0.f,health);
    v.health+=healed;
    if (!(maxArmor>0)) return 0;
    v.armorvalue+=std::clamp(maxArmor-v.armorvalue,0.f,armor);
    const float prior=std::max(maxArmor,v.armorvalue);
    if (conversion>0)
        v.armorvalue+=std::clamp(maxArmor+cap-v.armorvalue,0.f,(health-healed)*conversion);
    if (v.armorvalue>0 && p->m_iKevlar==ARMOR_NONE) p->m_iKevlar=ARMOR_VESTHELM;
    return std::max(0.f,v.armorvalue-prior);
}
void Decay(int index,float amount)
{
    auto* p=sdk::Get(index);
    if (!p) return;
    const float maximum=Host::MaxArmor(*p);
    if (maximum>0 && sdk::Get(index)==p && p->pev->armorvalue>maximum)
        p->pev->armorvalue=std::max(maximum,p->pev->armorvalue-amount);
}
void Ammo(int index,int clip,int reserve,int weapon)
{
    auto* p=sdk::Get(index);
    auto* gun=p?sdk::Gun(*p):nullptr;
    if (!gun || (weapon && gun->m_iId!=weapon) || !ClassifyScenarioEnchantWeapon(*gun).hand) return;
    if (clip>0 && gun->m_iClip>=0 && gun->m_iClip<gun->iMaxClip() && !gun->m_fInSpecialReload)
        gun->m_iClip+=std::min(clip,gun->iMaxClip()-gun->m_iClip);
    const int ammo=gun->m_iPrimaryAmmoType;
    if (reserve>0 && ammo>0 && ammo<CSOL_AmmoSlotCount() && !CSOL_ClipAmmo(gun))
    {
        const int cap=gun->iMaxAmmo1();
        const int current=CSOL_AmmoCount(*p,ammo);
        if (current>=0 && cap>current) CSOL_SetAmmoCount(*p,ammo,current+std::min(reserve,cap-current));
    }
}
void Grenade(int index)
{
    if (auto* p=sdk::Get(index);p && !CSOL_HasWeapon(p,WEAPON_HEGRENADE))
        p->GiveNamedItem("weapon_hegrenade");
}
bool DropBag(int index,int coins)
{
    auto* p=sdk::Get(index);
    if (!p) return false;
    auto runtime=CSOL_ScenarioRuntimeForAccess(sdk::access.get());
    return runtime && runtime->drops && sdk::Get(index)==p && runtime->drops->SpawnBounty(*p,coins);
}
void BloodPrice(int index,float amount)
{
    if (auto* p=sdk::Get(index)) p->pev->health=std::max(1.f,p->pev->health-amount);
}
bool HoldRage(int index,Stamp generation,int life)
{
    const auto& id=sdk::users[index];
    auto* p=id.entity.Get<CBasePlayer>();
    if (!generation || id.generation!=generation || !sdk::Living(p) || p->m_iNumSpawns!=life) return false;
    p->pev->health=1.f;
    return true;
}
bool Night() { return Host::Night(); }
bool Charging(Ref ref)
{
    auto* m=sdk::Resolve(ref);
    return m && Host::Charging(*m);
}
void Interrupt(Ref ref)
{
    if (auto* m=sdk::Resolve(ref)) Host::Interrupt(*m);
}
}

struct Effects
{
    static battle::Shot* Current()
    {
        if (!sdk::current || sdk::guard) return nullptr;
        auto* shot=static_cast<battle::Shot*>(sdk::current->state_);
        return shot && shot->eligible && battle::Session(shot->src.epoch)?shot:nullptr;
    }
    static void Open(CSOLAmmoEnchantShot& scope,CBaseEntity* entity,const Vector& at,
                     const CBasePlayerWeapon* weapon,int consumed,const Projectile* delayed)
    {
        scope.previous_=sdk::current;
        sdk::current=&scope;
        if (!entity || sdk::guard || !Enabled() || !sdk::Ready() || sdk::shotDepth>=sdk::shots.size()) return;
        auto* player=dynamic_cast<CBasePlayer*>(entity);
        if (!sdk::Connected(player)) return;
        Projectile src;
        if (delayed)
        {
            if (!battle::Owner(*delayed) || !sdk::By(*delayed,player->pev) || !delayed->serial ||
                !battle::Matches(*delayed)) return;
            src=*delayed;
        }
        else
        {
            if (!sdk::Living(player)) return;
            if (!weapon) weapon=sdk::Gun(*player);
            if (!weapon || weapon->m_pPlayer!=player || (weapon->pev->flags&FL_KILLME)) return;
            scope.weaponOwner_=player->pev;
            MarkShot(*weapon);
            src=sdk::Capture(*player,weapon);
            if (!src.slot) return;
            src.consumed=std::clamp(consumed,0,1000);
            src.serial=++battle::scene.nextSerial;
            if (!src.serial) src.serial=++battle::scene.nextSerial;
        }
        auto& shot=sdk::shots[sdk::shotDepth++];
        scope.state_=&shot;
        shot.Begin(src,sdk::P(at));
        shot.delayed=delayed!=nullptr;
        if (!delayed) battle::Begin(shot,sdk::Describe(*player,src.actor,battle::IsRay(src.slot.id)));
    }
    static bool TeammateShot(const entvars_t* attacker)
    {
        // Only a genuine gun scope without an enchantment. Masked
        // callbacks, environment damage and invalid missiles cannot opt in.
        return attacker && !sdk::guard && sdk::current && !sdk::current->state_ &&
            sdk::current->weaponOwner_==attacker;
    }
    static void Close(CSOLAmmoEnchantShot& scope)
    {
        auto* shot=static_cast<battle::Shot*>(scope.state_);
        bool flush=false;
        if (shot)
        {
            battle::End(*shot);
            if (battle::Session(shot->src.epoch)) battle::Drain();
            --sdk::shotDepth;
            flush=!sdk::shotDepth && battle::Session(shot->src.epoch);
        }
        sdk::current=scope.previous_;
        if (flush) world::FlushSounds();
    }
    static void Trace(battle::Shot& shot,CBaseEntity* target,float raw,const Vector& dir,const TraceResult* tr)
    {
        if (!battle::Owner(shot.src) || !shot.eligible) return;
        const bool head=tr && tr->iHitgroup==HITGROUP_HEAD;
        const auto point=sdk::P(tr?tr->vecEndPos:target?target->pev->origin:dir);
        battle::Target sample;
        auto* monster=dynamic_cast<CCSOLScenarioMonster*>(target);
        const bool valid=monster && sdk::Describe(*monster,sdk::Key(*monster),sample);
        if (!battle::Session(shot.src.epoch)) return;
        const bool wall=!monster && tr && tr->flFraction<1.f && (!target || target->pev->solid==SOLID_BSP ||
            target->pev->movetype==MOVETYPE_PUSH || (target->pev->solid==SOLID_SLIDEBOX && !target->IsPlayer()));
        battle::Trace(shot,valid?&sample:nullptr,point,sdk::P(dir),raw,head,wall);
        if (shot.src.slot.id==battle::Nano && raw>0)
        {
            auto* p=dynamic_cast<CBasePlayer*>(target);
            if (!sdk::Living(p)) return;
            const int index=p->entindex();
            if (battle::Session(shot.src.epoch) && sdk::Get(index)==p) battle::Medical(shot,sdk::Describe(*p,index));
        }
    }
};
bool DirectShot(const entvars_s* attacker)
{
    const auto* shot=Effects::Current();
    return shot && sdk::By(shot->src,attacker) && battle::Matches(shot->src);
}
Hit::Hit(CCSOLScenarioMonster& monster,entvars_s* attacker,float& amount,bool weapon)
{
    previous_=sdk::currentHit;
    sdk::currentHit=this;
    if (!sdk::Ready() || !(amount>0) || sdk::hitDepth>=sdk::hits.size()) return;
    auto* shot=weapon?Effects::Current():nullptr;
    if (shot && !sdk::By(shot->src,attacker)) shot=nullptr;
    const auto* extra=sdk::Secondary(monster);
    if (sdk::guard && (!extra || !sdk::By(extra->source,attacker))) return;
    const auto key=sdk::Key(monster);
    if (!key || (!shot && !extra && !battle::Find(key))) return;
    auto& context=sdk::hits[sdk::hitDepth++];
    state_=&context;
    context={};
    context.shot=shot;
    context.epoch=battle::scene.epoch;
    auto& h=context.plan;
    if (!sdk::Describe(monster,key,h.target)) return;
    battle::Hero user;
    if (shot)
    {
        if (auto* p=sdk::Get(shot->src.actor,false)) user=sdk::Describe(*p,shot->src.actor);
        if (!battle::Session(context.epoch)) return;
    }
    amount=battle::Modify(h,shot,extra,user,amount,weapon && !shot && Effects::TeammateShot(attacker));
    bypass_=h.bypass;
    armor_=h.armor;
    gib_=h.gib;
}
Hit::~Hit()
{
    if (state_) --sdk::hitDepth;
    sdk::currentHit=previous_;
}
void Hit::Critical(float& damage)
{
    auto* context=static_cast<sdk::HitContext*>(state_);
    if (!context || sdk::currentHit!=this || sdk::guard || committed_ ||
        !battle::Session(context->epoch) || !sdk::Resolve(context->plan.target.ref)) return;
    battle::Critical(context->plan,damage);
}
int Hit::SourceId() const
{
    const auto* hit=static_cast<const sdk::HitContext*>(state_);
    return hit && battle::Session(hit->epoch) ? hit->plan.src.slot.id : 0;
}
float Hit::FinalDamage(float amount) const
{
    auto* context=static_cast<sdk::HitContext*>(state_);
    return context && battle::Session(context->epoch)?battle::Final(context->plan,amount):amount;
}
void Hit::Commit(float amount,bool lethal)
{
    if (!state_ || committed_) return;
    committed_=true;
    const auto& context=*static_cast<const sdk::HitContext*>(state_);
    const auto& h=context.plan;
    if (!battle::Session(context.epoch) || !h.target.ref || !sdk::Resolve(h.target.ref) ||
        !battle::Owner(h.src)) return;
    if (lethal && sdk::delivery && sdk::delivery->packet &&
        sdk::delivery->packet->victim==h.target.ref) sdk::delivery->killed=true;
    battle::Commit(context.shot,h,amount,lethal);
}
void Precache() { world::Precache(); }
void Bind(CCSOLMonsterPool& pool)
{
    sdk::Purge();
    sdk::pool=&pool;
    sdk::access=pool.EntityAccess();
    battle::Clear(Host::Rules());
    battle::scene.now=gpGlobals->time;
}
void Reset()
{
    battle::Clear({});
    sdk::Purge();
    sdk::pool=nullptr;
    sdk::access.reset();
    world::Reset();
}
void Frame()
{
    if (!sdk::Ready()) return;
    world::Frame();
    battle::scene.policy=Host::Rules();
    if (!sdk::Ready()) return;
    const auto epoch=battle::scene.epoch;
    battle::Tick(gpGlobals->time);
    if (battle::Session(epoch)) world::FlushSounds();
}
void Depart(int player)
{
    if (player<1 || player>battle::Players) return;
    world::Depart(player);
    battle::RemovePlayer(player);
    sdk::users[player].entity.Set(nullptr);
    sdk::users[player].generation=0;
}
void Died(int player) { battle::Death(player); }
void Changed(int player,int hand)
{
    battle::Replace(player,hand);
    if (hand<1 || hand>2) return;
    if (auto* p=sdk::Get(player,false))
    {
        const auto src=sdk::Capture(*p,nullptr,hand);
        if (src.slot) battle::Hand(src);
    }
}
void Retire(CCSOLScenarioMonster& m)
{
    const auto key=sdk::Key(m);
    if (battle::Find(key)) battle::scene.monsters[key.index].lease=0;
}
void Killed(CCSOLScenarioMonster& m,CBasePlayer* killer)
{
    const auto key=sdk::Key(m);
    const auto* state=battle::Find(key);
    if (!state) return;
    const auto& src=state->death.src;
    const int index=killer && sdk::By(src,killer->pev)?src.actor:0;
    battle::Target target;
    if (sdk::Describe(m,key,target,false)) battle::Killed(target,index);
}
Bounty Loot(CCSOLScenarioMonster& m,CBasePlayer* killer)
{
    if (!killer) return {};
    const auto* value=battle::Find(sdk::Key(m));
    return value && value->death.recorded && sdk::By(value->death.src,killer->pev)?
        value->death.bounty:Bounty{};
}
float WallDamage(CBaseEntity& wall,entvars_s* attacker,float damage)
{
    auto* shot=Effects::Current();
    if (!shot || !sdk::By(shot->src,attacker) || !(damage>0) || !battle::Matches(shot->src)) return damage;
    const auto* action=CSOLMasteryWeaponAction::Current();
    if (action && action->attacker==attacker && action->weapon &&
        action->credit.weapon==shot->src.weapon && action->CurrentFor(*action->weapon))
        damage*=action->modifiers.damage;
    if (!battle::Session(shot->src.epoch)) return damage;
    shot->wall=true;
    if (!shot->direct)
    {
        if (!shot->impact)
        {
            shot->end=sdk::P((wall.pev->absmin+wall.pev->absmax)*.5f);
            shot->direction=(shot->end-shot->origin).Unit();
            shot->impact=true;
        }
    }
    const auto* scenario=dynamic_cast<const CCSOLScenarioBreakable*>(&wall);
    if (scenario) return battle::Wall(shot->src,damage,scenario->EnchantHealth());
    const auto* ordinary=dynamic_cast<const CBreakable*>(&wall);
    return ordinary?battle::Wall(shot->src,damage,ordinary->m_flHealth):damage;
}
bool ForceGib(CCSOLScenarioMonster& m)
{
    const auto* state=battle::Find(sdk::Key(m));
    return state && state->death.recorded && state->death.gib;
}
int SecondaryWeapon(CCSOLScenarioMonster& m,entvars_s* attacker)
{
    auto* hit=sdk::Secondary(m);
    return hit && sdk::By(hit->source,attacker)?hit->source.weapon:0;
}
bool SecondaryHead(CCSOLScenarioMonster& m)
{
    const auto* hit=sdk::Secondary(m);
    return hit && hit->head;
}
float MonsterSpeed(CCSOLScenarioMonster& m)
{
    const auto* state=battle::Find(sdk::Key(m));
    return state?battle::Speed(*state):1.f;
}
bool Frozen(CCSOLScenarioMonster& m)
{
    const auto* state=battle::Find(sdk::Key(m));
    return state && (state->freeze>battle::scene.now || state->shock>battle::scene.now);
}
void Contact(CCSOLScenarioMonster& m,CBaseEntity* other)
{
    const auto ref=sdk::Key(m);
    auto* state=battle::Find(ref);
    if (!state || state->push.end<=battle::scene.now || !other || other==&m) return;
    battle::Target target,second;
    if (!sdk::Describe(m,ref,target)) return;
    auto* hit=dynamic_cast<CCSOLScenarioMonster*>(other);
    if (hit)
    {
        if (!sdk::Describe(*hit,sdk::Key(*hit),second)) return;
        if ((second.at-target.at).Dot(state->push.direction)<=0) return;
    }
    else
    {
        if (other->pev->solid!=SOLID_BSP) return;
        const auto normal=sdk::P(gpGlobals->trace_plane_normal);
        if (std::abs(normal.z)>.7f || normal.Dot(state->push.direction)>-.05f) return;
    }
    battle::PushHit(target,hit?&second:nullptr);
    battle::Drain();
}
void Pack(CCSOLScenarioMonster& m,entity_state_s& state)
{
    const auto* s=battle::Find(sdk::Key(m));
    if (!s || s->resolved || (state.effects&EF_NODRAW)) return;
    const float now=battle::scene.now;
    if (s->freeze>now) state.framerate=0;
    const auto glow=[&](int r,int g,int b,int amount)
    {
        state.renderfx=kRenderFxGlowShell;
        state.rendercolor.r=static_cast<byte>(r);
        state.rendercolor.g=static_cast<byte>(g);
        state.rendercolor.b=static_cast<byte>(b);
        state.renderamt=amount;
    };
    if (s->bomb.end>now) glow(255,s->bomb.yellow?235:38,0,15);
    else if (s->freeze>now) glow(107,228,255,9);
    else if (s->marked.until>now) glow(255,125,0,12);
    else if (s->lit>now) glow(255,242,166,14);
    else if (s->charged.until>now || s->coilUntil>now) glow(56,200,255,6);
    else if (s->corroded.until>now) glow(76,255,59,4);
}

namespace
{
const battle::Person* PlayerState(CBasePlayer& player)
{
    if (!sdk::Ready() || !sdk::Living(&player)) return nullptr;
    const auto epoch=battle::scene.epoch;
    const int index=player.entindex();
    if (!battle::Session(epoch) || index<1 || index>battle::Players ||
        sdk::users[index].entity.Get<CBasePlayer>()!=&player) return nullptr;
    return &battle::scene.people[index];
}
}
float PlayerSpeed(CBasePlayer& p)
{
    const auto* user=PlayerState(p);
    return user && user->hasteUntil>battle::scene.now ? 1.f+user->haste:1.f;
}
float MeleeDamage(CBasePlayer& p,CCSOLScenarioMonster& monster,float damage)
{
    if (sdk::guard || !(damage>0)) return damage;
    const auto* user=PlayerState(p);
    if (!user || user->strikeUntil<=battle::scene.now) return damage;
    battle::Target target;
    if (!sdk::VitalStats(monster,sdk::Key(monster),target,true)) return damage;
    return battle::Strike(*user,target,damage);
}
bool FuryActive(CBasePlayer& p)
{
    const auto* user=PlayerState(p);
    return user && user->strikeUntil>battle::scene.now;
}
bool HealthLocked(CBasePlayer& player) noexcept
{
    if (!gpGlobals || !sdk::Ready() || !sdk::Living(&player)) return false;
    const auto epoch=battle::scene.epoch;
    const int index=player.entindex();
    if (!battle::Session(epoch) || index<1 || index>battle::Players) return false;
    const auto& id=sdk::users[index];
    return id.entity.Get<CBasePlayer>()==&player && battle::RageActive(battle::scene.people[index],
        id.generation,player.m_iNumSpawns,gpGlobals->time);
}
float IncomingScale(entvars_s* attacker)
{
    if (!attacker || !sdk::Ready()) return 1;
    auto* m=dynamic_cast<CCSOLScenarioMonster*>(CBaseEntity::Instance(attacker));
    auto* s=m?battle::Find(sdk::Key(*m)):nullptr;
    return s && s->marked.until>battle::scene.now?1.f-s->markPenalty:1.f;
}
float LethalDamage(CBasePlayer& p,float amount,bool swallowed)
{
    if (swallowed || !sdk::Ready() || !sdk::Living(&p) || !(amount>=p.pev->health)) return amount;
    if (HealthLocked(p))
    {
        p.pev->health=1;
        return 0;
    }
    auto* gun=sdk::Gun(p);
    if (!gun) return amount;
    const auto src=sdk::Capture(p,gun);
    if (src.slot && battle::Prevent(src,sdk::Describe(p,src.actor),amount,false,gpGlobals->time))
    {
        p.pev->health=1;
        Host::Feedback(p,Cue::LastStand);
        return 0;
    }
    return amount;
}
Hud Status(CBasePlayer& p,const CBasePlayerWeapon& weapon)
{
    if (!Enabled())
    {
        Hud timing{};
        if (raid::Purifies(p,weapon)) timing.shotTime=raid::PurifierInterval;
        return timing;
    }
    const auto src=sdk::Capture(p,&weapon);
    auto value=src.slot?battle::Presentation(src,sdk::Describe(p,src.actor)):Hud{};
    value.shotTime*=raid::Interval(p,weapon);
    return value;
}
bool FreeReload(CBasePlayer& p,const CBasePlayerWeapon& weapon)
{
    return sdk::Living(&p) && sdk::Ready() && Host::SlotFor(p,&weapon).id==battle::Pact;
}
void ReloadStarted(CBasePlayer& p,const CBasePlayerWeapon& weapon)
{
    const auto src=sdk::Capture(p,&weapon);
    if (!src.slot) return;
    battle::ReloadStart(src);
    // The CoF 870 uses its own reload stage and keeps both SDK flags clear.
    if (src.slot.id==battle::DeathRayRound) Host::StopDeathRay(p,weapon);
}
void Reloaded(CBasePlayer& p,CBasePlayerWeapon& weapon)
{
    const auto src=sdk::Capture(p,&weapon);
    if (src.slot && sdk::Living(&p)) battle::ReloadFinish(src,sdk::Describe(p,src.actor,true));
}
}

namespace enchantFx=csol::scenario::enchant::fx;
CSOLAmmoEnchantDamageGuard::CSOLAmmoEnchantDamageGuard() { ++enchantFx::sdk::guard; }
CSOLAmmoEnchantDamageGuard::~CSOLAmmoEnchantDamageGuard() { --enchantFx::sdk::guard; }
bool CSOLAmmoEnchantDamageGuard::Active() { return enchantFx::sdk::guard!=0; }

CSOLAmmoEnchantShot::CSOLAmmoEnchantShot(CBaseEntity* shooter,const Vector& point,
                                         const CBasePlayerWeapon* weapon,int consumed)
{
    enchantFx::Effects::Open(*this,shooter,point,weapon,consumed,nullptr);
}
CSOLAmmoEnchantShot::CSOLAmmoEnchantShot(CBaseEntity* shooter,const Vector& point,
                                         const enchantFx::Projectile& saved)
{
    enchantFx::Effects::Open(*this,shooter,point,nullptr,0,&saved);
}
CSOLAmmoEnchantShot::~CSOLAmmoEnchantShot() { enchantFx::Effects::Close(*this); }
enchantFx::Projectile CSOLAmmoEnchantShot::Capture() const
{
    auto* s=static_cast<const enchantFx::battle::Shot*>(state_);
    return s && enchantFx::battle::Session(s->src.epoch)?s->src:enchantFx::Projectile{};
}
const CSOLAmmoEnchantShot* CSOLAmmoEnchantShot::Current()
{
    return enchantFx::Effects::Current()?enchantFx::sdk::current:nullptr;
}
void CSOLAmmoEnchantShot::Pellet(const Vector& direction,float horizontal,float vertical) const
{
    if (!state_) return;
    auto* shot=enchantFx::Effects::Current();
    if (shot && shot==state_)
        enchantFx::battle::Pellet(*shot,enchantFx::sdk::P(direction),horizontal,vertical);
}
void CSOLAmmoEnchantShot::Trace(CBaseEntity* target,float raw,const Vector& direction,const TraceResult* tr) const
{
    auto* shot=enchantFx::Effects::Current();
    if (shot && shot==state_) enchantFx::Effects::Trace(*shot,target,raw,direction,tr);
}
bool CSOLAmmoEnchantShot::Protects(const CBasePlayer& ally,const entvars_s* attacker) const
{
    const auto* shot=enchantFx::Effects::Current();
    return shot && state_==shot && ally.pev!=attacker && ally.m_iTeam==CT &&
        enchantFx::sdk::By(shot->src,attacker);
}
