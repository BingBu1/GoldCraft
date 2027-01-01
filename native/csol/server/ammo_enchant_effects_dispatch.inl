// SPDX-License-Identifier: GPL-3.0-or-later
namespace csol::scenario::enchant::fx::battle
{
inline bool Ignite(Shot& shot,const HitPlan& hit,float power,bool dead)
{
    const auto& src=hit.src;
    const auto& cfg=Rules().fire;
    auto& fire=StateFor(hit.target.ref).fire;
    if (B(src) && hit.head && fire.until>scene.now && Gate(src,cfg.icd))
    {
        const float remaining=(fire.until-scene.now)*fire.perSecond;
        fire={};
        Splash({src,hit.target.at,{},cfg.b_radius,remaining,cfg.b_cap});
        Visual(src,Event::ProcB,hit.point,hit.target.at,0,0,cfg.b_radius);
        return true;
    }
    if (dead || !Proc(shot,cfg.chance[Lv(src)],cfg.icd)) return false;
    Burn(src,hit.target,power*cfg.burn[Lv(src)]);
    return true;
}
inline void Stream(Shot& shot,const HitPlan& h,float power)
{
    const auto& src=h.src;
    const auto& cfg=Rules().overclock;
    auto& hand=Hand(src);
    if (hand.combo!=h.target.ref || scene.now-hand.shotAt>cfg.timeout)
    {
        hand.stacks=0;
        hand.combo=h.target.ref;
    }
    if (hand.focusSerial==src.serial && hand.stacks) return;
    hand.focusSerial=src.serial;
    const int limit=int(cfg.stacks[Lv(src)]);
    hand.stacks=std::min(limit,hand.stacks+1);
    if (hand.stacks>=limit)
    {
        if (B(src)) SetDose(StateFor(h.target.ref).melt,src,cfg.b_duration,power*cfg.b_damage);
        Visual(src,Event::Charge,shot.origin,h.point,src.actor,h.target.entity);
    }
}
inline bool FirstFinal(Shot& shot)
{
    if (shot.attempted) return true;
    shot.attempted=FirstProjectile(Hand(shot.src),shot.src.serial);
    return shot.attempted;
}
inline bool FinalPush(const Source& src,float icd)
{
    if (!A(src)) return Gate(src,icd);
    // Rate-limit pushes under the shared gate without spending the last
    // round's blast on a preceding hit. Replace carries both deadlines.
    auto& hand=Hand(src);
    if (scene.now<hand.gate || scene.now<hand.finalPushAt) return false;
    hand.finalPushAt=scene.now+icd;
    return true;
}
inline void HitEffects(Shot& shot,const HitPlan& hit,float dealt,bool dead)
{
    const auto& src=hit.src;
    const auto& t=hit.target;
    const int level=Lv(src);
    const float power=Strength(src);
    const auto& cfg=Rules();
    bool earned=false;
    switch (src.slot.id)
    {
    case Arc:
        if (Proc(shot,cfg.arc.chance[level],cfg.arc.icd[level]))
        {
            if (!dead) Electrify(src,t,power,true);
            if (!Session(src.epoch)) break;
            Chain(src,t,power,int(cfg.arc.targets[level]),true);
            if (A(src) && hit.head && Session(src.epoch))
            {
                Splash({src,t.at,{},cfg.arc.a_radius,power*cfg.arc.a_damage});
                Visual(src,Event::ProcA,t.at+Point{0,0,300},t.at,0,t.entity,cfg.arc.a_radius);
            }
            earned=true;
        }
        break;
    case Cryo: earned=!dead && Frost(hit,power); break;
    case Acid:
        Corrode(src,t,hit.pellets);
        earned=true;
        break;
    case Blast:
        if (Proc(shot,cfg.blast.chance[level],cfg.blast.icd[level]))
        {
            if (dead) StateFor(t.ref).death.gib=true;
            Explosion(src,hit.point,power);
            earned=true;
        }
        break;
    case Gravity:
        if (Proc(shot,cfg.gravity.chance[level],cfg.gravity.icd[level]))
        {
            Hole(src,hit.point,power);
            earned=true;
        }
        break;
    case Behead:
        if (hit.head && !dead && !t.Ordinary())
        {
            auto& hand=Hand(src);
            if (hand.combo!=t.ref) { hand.combo=t.ref; hand.power=0; }
            hand.power+=dealt;
            const float threshold=cfg.behead.elite_threshold;
            if (hand.power>=threshold)
            {
                hand.power=std::fmod(hand.power,threshold);
                Focus(src,t,power,false);
                earned=true;
            }
        }
        break;
    case Fury:
        if (Gate(src,cfg.fury.icd) && Owner(src,true))
        {
            host::Stamina(src.actor,cfg.fury.stamina[level]);
            if (Owner(src,true)) Visual(src,Event::Hit,host::Player(src.actor).at,hit.point,src.actor,t.entity);
            earned=true;
        }
        break;
    case Pact:
        if (!shot.emitted)
        {
            shot.emitted=true;
            Visual(src,Event::Hit,shot.origin,hit.point,src.actor,t.entity);
            earned=true;
        }
        break;
    case Fire: earned=Ignite(shot,hit,power,dead); break;
    case Holy:
        if (Proc(shot,cfg.holy.chance[level],cfg.holy.icd[level]))
        {
            Whiteout(src,hit.point,power);
            earned=true;
        }
        break;
    case Mark:
        if (!t.Ordinary() && Gate(src,cfg.mark.icd))
        {
            Tag(src,t);
            earned=true;
        }
        break;
    case Shock:
        if (!dead && Proc(shot,cfg.shock.chance[level],cfg.shock.icd[level]))
        {
            if (t.Ordinary()) Impact(src,t,hit.direction,cfg.shock.push[level],power*cfg.shock.collision[level]);
            else
            {
                SetPressure(StateFor(t.ref),cfg.shock.elite_slow,cfg.shock.stun);
                Queue(src,t.ref,power*cfg.shock.elite_damage);
            }
            Visual(src,Event::Hit,hit.point,t.at,0,t.entity,cfg.shock.radius[level]);
            earned=true;
        }
        break;
    case Bounce:
        if (Proc(shot,cfg.bounce.chance[level],cfg.bounce.icd[level]))
            earned=Reflect(src,hit.point,t.ref,power);
        break;
    case Split:
        if (Proc(shot,cfg.split.chance[level],cfg.split.icd[level]))
        {
            Fan(hit,power);
            earned=true;
        }
        break;
    case Execute:
        earned=hit.execute || (!t.Ordinary() && t.Ratio()<cfg.execute.elite_threshold &&
            cfg.execute.elite_damage[level]>0);
        break;
    case Finale:
        if (InFinal(src) && FirstFinal(shot))
        {
            const float push=cfg.finale.push[level];
            if (!dead && t.Ordinary() && push>0 && !shot.processed[t.ref.index] &&
                (shot.sweep || (shot.sweep=FinalPush(src,cfg.finale.icd))))
            {
                shot.processed.set(t.ref.index);
                Impact(src,t,hit.direction,push,0);
            }
            if (!shot.emitted)
            {
                shot.emitted=true;
                Visual(src,Event::Hit,shot.origin,hit.point,src.actor,t.entity);
                earned=true;
            }
        }
        break;
    case Overclock:
        Stream(shot,hit,power);
        earned=true;
        break;
    case Roulette:
        if (hit.jackpot)
        {
            Visual(src,Event::Critical,hit.point,t.at,src.actor,t.entity,B(src)?cfg.roulette.b_radius:0.f);
            if (Owner(src,true)) host::Feedback(src.actor,Cue::Jackpot);
            if (B(src) && Gate(src,cfg.roulette.b_icd))
            {
                // Do not apply a separate uncapped packet to the jackpot victim.
                Splash({src,t.at,t.ref,cfg.roulette.b_radius,power*cfg.roulette.b_damage,scene.policy.nukeCap});
                Visual(src,Event::ProcB,t.at,t.at,0,t.entity,cfg.roulette.b_radius);
            }
        }
        earned=true;
        break;
    case Bomb:
        if (!dead && StateFor(t.ref).bomb.end<=scene.now &&
            Proc(shot,cfg.bomb.chance[level],cfg.bomb.icd[level]))
        {
            SetBomb(src,t,power*cfg.bomb.damage[level],0);
            earned=true;
        }
        break;
    case Pierce: case Beam: case LaserRound: case DeathRayRound: break; // Dispatched once, after native penetration and pellets.
    case Midas: case Plague: case Nano: break; // Killed or allied Trace only.
    }
    if (earned && (!src.slot.perShotOnly || !shot.rewarded))
    {
        shot.rewarded=true;
        Gain(src);
    }
}

inline void MarkDeath(const Curse& mark,const Target& t)
{
    const auto& src=mark.src;
    if (mark.until<=scene.now || !Matches(src)) return;
    const auto& cfg=Rules().mark;
    if (A(src))
    {
        Friends(t.at,cfg.a_radius,[&](const Hero& hero)
        {
            host::Stamina(hero.index,100000.f);
            if (Session(src.epoch) && host::Player(hero.index).life==hero.life)
                host::Ammo(hero.index,hero.capacity,0);
        });
    }
    if (B(src))
    {
        Target next;
        if (Nearest(t.at,cfg.b_radius,[&](const Target& v)
                {return t.ref!=v.ref && (!v.Ordinary() || v.maximum>=cfg.b_health);},next) &&
            Matches(src)) Tag(src,next);
    }
}
inline void PoolDeath(const Monster& m,const Target& t)
{
    const auto& src=m.poisonZone;
    // Paid replacement keeps already earned duration. A retired slot can
    // no longer renew a pool by killing continuously along a spawn route.
    if (m.cloudUntil<=scene.now || !Matches(src)) return;
    const auto& cfg=Rules().plague;
    for (auto& gas:scene.gas)
    {
        if (gas.stamp!=m.zoneStamp || gas.kind!=FieldKind::Gas || gas.end<=scene.now ||
            (t.Nearest(gas.from)-gas.from).Squared()>Square(gas.radius)) continue;
        gas.end+=cfg.extend[Lv(src)];
        if (B(src) && Gate(src,cfg.icd))
        {
            Area area{src,t.at,t.ref,cfg.b_radius,m.zoneBase*cfg.b_damage};
            area.poison=m.zoneBase*cfg.b_poison;
            Splash(area);
            Visual(src,Event::ProcB,t.at,t.at,0,0,cfg.b_radius);
        }
        break;
    }
}
inline void OnStatusDeath(const Monster& m,const Target& t)
{
    const auto epoch=scene.epoch;
    if (m.bomb.end>0) TriggerBomb(m.bomb,t,true);
    if (!Session(epoch)) return;
    if (m.freeze>scene.now && Owner(m.frostOwner))
    {
        const float radius=Rules().cryo.shatter[Lv(m.frostOwner)];
        if (radius>0)
        {
            Splash({m.frostOwner,t.at,t.ref,radius,m.shatter});
            Visual(m.frostOwner,Event::Kill,t.at,t.at,0,0,radius);
        }
    }
    if (m.coilUntil>scene.now && Owner(m.coilOwner))
        Chain(m.coilOwner,t,m.coilDamage,1,false);
    if (m.corroded.until>=scene.now && B(m.corroded.src) && Matches(m.corroded.src))
    {
        const auto& src=m.corroded.src;
        const auto& cfg=Rules().acid;
        const int half=int(m.acid*cfg.b_transfer);
        if (half)
        {
            Within(t.at,cfg.b_radius,[&](const Target& other,float)
            {
                if (other.ref!=t.ref && host::Visible(t.at,other.at) && Session(epoch))
                    SpreadAcid(src,other.ref,half);
            });
            Visual(src,Event::ProcB,t.at,t.at,0,0,cfg.b_radius);
        }
    }
    if (m.fire.until>=scene.now && Matches(m.fire.src))
    {
        const auto& src=m.fire.src;
        const auto& cfg=Rules().fire;
        const float radius=cfg.radius[Lv(src)];
        if (radius>0)
        {
            Within(t.at,radius,[&](const Target& other,float)
            {
                if (other.ref!=t.ref && host::Visible(t.at,other.at) && Session(epoch))
                    Burn(src,other,m.fire.perSecond);
            });
            Visual(src,Event::Kill,t.at,t.at,0,0,radius);
            if (A(src) && Session(epoch))
                Field(src,FieldKind::Burn,t.foot,t.foot,cfg.a_duration,radius,m.fire.perSecond*cfg.a_damage);
        }
    }
    if (Session(epoch)) PoolDeath(m,t);
    if (Session(epoch)) MarkDeath(m.marked,t);
}
inline void Killed(const Target& t,int killer)
{
    const auto* live=Find(t.ref);
    if (!live || live->resolved || !Session(scene.epoch)) return;
    // Death may be deferred to the end of a monster pool call, even for
    // effects. Preserve loot until Retire; no pointers into a previous hit.
    const auto old=*live;
    auto& victim=scene.monsters[t.ref.index];
    victim={}; victim.lease=t.ref.lease; victim.death=old.death; victim.resolved=true;
    OnStatusDeath(old,t);
    const auto& death=old.death;
    const auto& src=death.src;
    if (!death.recorded || killer!=src.actor || !Owner(src)) return;
    const auto& cfg=Rules();
    const int level=Lv(src);
    const float power=Strength(src);
    switch (src.slot.id)
    {
    case Behead:
        if (death.direct && death.head) Focus(src,t,power,true);
        break;
    case Fury: Rally(src,t); break;
    case Pact:
        if (!t.Ordinary() && cfg.pact.elite_heal[level]>0 && Owner(src,true))
            Mend(src.actor,cfg.pact.elite_heal[level],0);
        break;
    case Plague:
        if (death.direct && (t.Major() || Gate(src,cfg.plague.icd))) Gas(src,t,power);
        break;
    case Midas:
        if (B(src) && Matches(src))
        {
            auto& hand=Hand(src);
            const int cost=int(cfg.midas.b_kills);
            if (++hand.count>=cost && Owner(src,true))
            {
                // Reserve before entity callbacks. Failed placement keeps
                // the reward and any progress towards the following bag.
                hand.count-=cost;
                if (!host::DropBag(src.actor,int(cfg.midas.b_coins)) && Matches(src))
                    hand.count+=cost;
            }
        }
        Visual(src,Event::Kill,t.at,t.at);
        break;
    case Shock:
        if (!death.direct && death.gib && cfg.shock.radius[level]>0)
        {
            Within(t.at,cfg.shock.radius[level],[&](const Target& other,float)
            {
                if (!other.Ordinary() || other.ref==t.ref || !host::Visible(t.at,other.at) ||
                    !Session(src.epoch)) return;
                Slow(StateFor(other.ref),cfg.shock.slow,cfg.shock.stun);
                // Never overwrite the trajectory of a live bowling chain.
                if (StateFor(other.ref).push.end<=scene.now)
                    Impact(src,other,other.at-t.at,cfg.shock.push[level]*.25f,0);
            });
            Visual(src,Event::Kill,t.at,t.at,0,0,cfg.shock.radius[level]);
        }
        break;
    case Execute:
        if (!death.execute) break;
        if (A(src) && Matches(src) && Owner(src,true))
        {
            Hand(src).reloadScale=cfg.execute.a_reload;
            host::Ammo(src.actor,std::max(1,int(src.capacity*cfg.execute.a_clip)),0,src.weapon);
        }
        if (B(src) && Gate(src,cfg.execute.b_icd))
            SlowArea(src,t.at,cfg.execute.b_radius,cfg.execute.b_slow,cfg.execute.b_duration);
        Visual(src,Event::Kill,host::Player(src.actor).at,t.at,src.actor,0,B(src)?cfg.execute.b_radius:0);
        break;
    }
    Gain(src,t.Ordinary()?2:15);
}

inline void Through(Shot& shot,float power)
{
    const auto& src=shot.src;
    const auto& cfg=Rules();
    const int level=Lv(src);
    const bool beam=src.slot.id==Beam;
    const bool armor=src.slot.id==Pierce;
    const float range=beam?16384.f:armor?cfg.pierce.distance:cfg.behead.a_distance;
    const float width=beam?cfg.beam.width[level]:.1f;
    const Point from=beam ? shot.origin : shot.end;
    const auto direction=shot.direction.Unit();
    if (direction.Squared()<.99f) return;
    const Point end=host::Stop(from,from+direction*range);
    if (!Session(src.epoch)) return;
    const float length=(end-from).Dot(direction);
    struct Order { float depth; Ref ref; };
    std::array<Order,Capacity> order;
    int count=0;
    Query();
    for (std::size_t n=0;n<scene.liveCount && Session(src.epoch);++n)
    {
        const auto& sample=scene.live[n];
        if (!beam && (shot.processed[sample.ref.index] || shot.traced[sample.ref.index])) continue;
        const float depth=(sample.at-from).Dot(direction);
        if (depth<0 || depth>length) continue;
        const auto p=from+direction*depth;
        if ((sample.Nearest(p)-p).Squared()>Square(width)) continue;
        order[count++]={depth,sample.ref};
    }
    std::sort(order.begin(),order.begin()+count,[](const Order& a,const Order& b)
    { return a.depth==b.depth?a.ref.index<b.ref.index:a.depth<b.depth; });
    auto& hand=Hand(src);
    if (beam)
    {
        hand.previousSerial=src.serial;
        hand.stacks=0;
    }
    int rank=std::max(1,shot.passed);
    for (int n=0;n<count && Session(src.epoch);++n)
    {
        if (armor && rank>cfg.pierce.targets[level]) break;
        Target t;
        if (!host::Current(order[n].ref,t) || !host::Visible(from,t.at) || !Session(src.epoch)) continue;
        float ratio;
        if (beam)
        {
            ratio=cfg.beam.damage[level];
            if (B(src) && t.Major()) hand.chargeAt=std::min(hand.chargeAt,
                scene.now-cfg.beam.duration[level]*cfg.beam.b_return);
        }
        else ratio=armor ? 1+rank*cfg.pierce.increase[level] : 1+cfg.behead.a_critical;
        Queue(src,t.ref,power*ratio,false,armor && B(src) && cfg.pierce.b_bypass>0 && !t.Ordinary());
        ++rank;
    }
    if (!Session(src.epoch)) return;
    Visual(src,beam?Event::Charge:armor?Event::Hit:Event::ProcA,from,end,src.actor,0,
        beam?cfg.beam.radius[level]:0);
    if (beam && cfg.beam.radius[level]>0)
        Splash({src,end,{},cfg.beam.radius[level],power*cfg.beam.explosion});
    if (beam && A(src) && Session(src.epoch))
        Field(src,FieldKind::Plasma,from,end,cfg.beam.a_duration,cfg.beam.a_radius,power*cfg.beam.a_damage);
    if (armor && A(src) && Session(src.epoch))
        Field(src,FieldKind::Plasma,from,end,cfg.pierce.a_duration,cfg.pierce.a_radius,power*cfg.pierce.a_damage);
    if (rank>1) Gain(src);
}
struct LaserContact
{
    Ref target{};
    Point at{};
    float depth{};
};

// One pass over the frame's live list per ray. The same monster may overlap
// both forks or the main beam, but receives only one bonus per actual pellet.
inline LaserContact LaserRay(Shot& shot, Point from, Point direction, float width, float power, bool split, bool emit=true)
{
    const auto& src=shot.src;
    const Point end=host::Stop(from,from+direction*16384.f);
    if (!Matches(src) || !end.Finite()) return {};
    const float length=(end-from).Dot(direction);
    if (!(length>0)) return {};
    LaserContact first;
    // A native bullet can kill the first target before the shot closes.
    // Preserve its intersection for the prism even if its lease just ended.
    if (!split && shot.laserVictim)
    {
        const float depth=(shot.end-from).Dot(direction);
        if (depth>=0 && depth<=length)
            first={shot.laserVictim,from+direction*depth,depth};
    }
    Query();
    for (std::size_t n=0; n<scene.liveCount && Session(src.epoch); ++n)
    {
        const auto& sample=scene.live[n];
        if (shot.processed[sample.ref.index]) continue;
        const float depth=(sample.at-from).Dot(direction);
        if (depth<0 || depth>length) continue;
        const auto point=from+direction*depth;
        if ((sample.Nearest(point)-point).Squared()>Square(width)) continue;
        Target target;
        if (!host::Current(sample.ref,target) || !host::Visible(from,target.at)) continue;
        if (!Matches(src)) return {};
        shot.processed.set(target.ref.index);
        Queue(src,target.ref,power);
        if (!first.target || depth<first.depth)
            first={target.ref,point,depth};
    }
    if (emit && Matches(src))
        Visual(src,split?Event::ProcA:Event::Hit,from,end,split?0:src.actor,0,width);
    return first;
}

// A shot owns one tier bonus. Split just that increment over the emitted
// pellets, including misses. Never multiply it again for each victim or FX.
inline float RayMultiplier(const Source& src,float scale,unsigned pellets)
{
    const float growth=Rules().power.Tier(Lv(src))*scale;
    return src.slot.powerMult*(1.f+(pellets==1 ? growth : growth/float(pellets)));
}

inline void FireLaser(Shot& shot)
{
    const auto& src=shot.src;
    if (shot.delayed || !Owner(src,true) || !shot.origin.Finite()) return;
    const auto direction=shot.direction.Unit();
    if (!(direction.Squared()>.99f)) return;
    const auto& cfg=Rules().laser;
    const float width=cfg.width[Lv(src)];
    const float multiplier=RayMultiplier(src,cfg.level_scale,1);
    const float power=cfg.damage*multiplier;
    const auto first=LaserRay(shot,shot.origin,direction,width,power,false);
    if (!Matches(src)) return;
    if (first.target && A(src))
    {
        Point side=Point{-direction.y,direction.x,0}.Unit();
        if (side.Squared()<.99f) side={1,0,0};
        for (float sign : {-1.f,1.f})
        {
            const Point fork=(direction+side*(sign*cfg.a_spread)).Unit();
            LaserRay(shot,first.at,fork,width*.5f,power*cfg.a_damage,true);
            if (!Matches(src)) return;
        }
    }
    if (B(src))
    {
        auto& hand=Hand(src);
        Target target;
        const bool live=first.target && host::Current(first.target,target);
        if (!Matches(src)) return;
        if (!live || hand.combo!=first.target || scene.now-shot.previousFire>cfg.b_timeout)
            hand.stacks=0;
        hand.combo=live?first.target:Ref{};
        if (live)
        {
            hand.stacks=std::min(hand.stacks+1,int(cfg.b_hits));
            if (hand.stacks==int(cfg.b_hits))
            {
                auto& burn=StateFor(target.ref).laserBurn;
                const bool ignite=burn.until<=scene.now;
                SetDose(burn,src,cfg.b_duration,cfg.b_damage*multiplier);
                if (ignite) Visual(src,Event::Attach,target.at,target.at,0,target.entity,0,cfg.b_duration);
            }
        }
    }
    if (first.target) Gain(src);
}

// A pellet may traverse many targets. Its first contact seeds at most one
// awakening. Overlapping stars or blast radii cannot multiply the bonus on
// the same victim within this discharge. Native and main-ray hits are intact.
inline void RayAwakening(const Source& src,const LaserContact& hit,float rayPower,
                         std::bitset<Capacity>& affected)
{
    const auto& cfg=Rules().deathRay;
    const auto at=hit.at;
    const bool blast=B(src);
    const float power=rayPower*(blast ? cfg.b_damage : cfg.a_damage);
    ray::ImpactFx fx{unsigned(src.actor),blast};
    const auto pack=[](float v) { return static_cast<std::int16_t>(std::clamp(v*2,-32768.f,32767.f)); };
    fx.point={pack(at.x),pack(at.y),pack(at.z)};
    if (!blast)
    {
        for (unsigned n=0;n<ray::Hex.size();++n)
        {
            const Point axis{ray::Hex[n][0],ray::Hex[n][1],0};
            const Point end=host::Stop(at,at+axis*cfg.a_range);
            if (!Matches(src) || !end.Finite()) return;
            const float depth=std::clamp((end-at).Dot(axis),0.f,cfg.a_range);
            fx.lengths[n]=static_cast<std::uint16_t>(depth*4+.5f);
        }
    }
    const float radius=blast ? cfg.b_radius : cfg.a_range+cfg.a_width;
    Within(at,radius,[&](const Target& t,float) {
        if (affected[t.ref.index] || (!blast && t.ref==hit.target)) return;
        if (!blast)
        {
            bool found=false;
            for (unsigned n=0;n<ray::Hex.size();++n)
            {
                const Point axis{ray::Hex[n][0],ray::Hex[n][1],0};
                const float depth=(t.at-at).Dot(axis);
                if (!fx.lengths[n] || depth<0 || depth>fx.lengths[n]*.25f) continue;
                const auto p=at+axis*depth;
                if ((t.Nearest(p)-p).Squared()<=Square(cfg.a_width)) { found=true; break; }
            }
            if (!found) return;
        }
        if (!host::Visible(at,t.at) || !Matches(src)) return;
        affected.set(t.ref.index);
        Queue(src,t.ref,power);
    });
    if (Matches(src)) Host::DeathRayImpact(fx);
}
inline void FireDeathRay(Shot& shot)
{
    const auto& src=shot.src;
    if (shot.delayed || !Owner(src,true) || !shot.origin.Finite()) return;
    const auto& cfg=Rules().deathRay;
    const float width=cfg.width[Lv(src)];
    ray::Volley volley{unsigned(src.actor),std::max(1u,shot.rayCount)};
    const float power=cfg.damage*RayMultiplier(src,cfg.level_scale,volley.count);
    std::bitset<Capacity> centers, affected;
    bool connected=false;
    for (unsigned i=0;i<volley.count;++i)
    {
        auto direction=shot.direction;
        auto& display=volley.pellets[i];
        if (shot.rayCount)
        {
            const auto& pellet=shot.rays[i];
            direction=pellet.direction;
            shot.laserVictim=pellet.first;
            shot.end=pellet.end;
            display.horizontal=ray::Offset(pellet.horizontal);
            display.vertical=ray::Offset(pellet.vertical);
        }
        else direction=direction.Unit();
        if (!(direction.Squared()>.99f)) return;
        if (i)
        {
            // Damage and armor are resolved per pellet, including on a boss.
            // A double volley can hit the whole wave more times than the job
            // ring can hold. Drain before entering its final wave of space.
            if (scene.jobs.count+2*Capacity>scene.jobs.pending.size())
            {
                Drain();
                if (!Matches(src)) return;
            }
            shot.processed.reset();
        }
        // Preserve one legacy discharge, one sound and one XP step.
        const auto hit=LaserRay(shot,shot.origin,direction,width,power,false,i==0);
        if (!Matches(src)) return;
        if (!hit.target) continue;
        connected=true;
        if ((A(src) || B(src)) && !centers[hit.target.index])
        {
            centers.set(hit.target.index);
            RayAwakening(src,hit,power,affected);
            if (!Matches(src)) return;
        }
    }
    Host::DeathRay(volley);
    if (connected) Gain(src);
}
inline void End(Shot& shot)
{
    const auto& src=shot.src;
    if (!shot.eligible || !Matches(src)) return;
    shot.eligible=false;
    if (src.slot.id==LaserRound) { FireLaser(shot); return; }
    if (src.slot.id==DeathRayRound) { FireDeathRay(shot); return; }
    if (!shot.impact && !shot.direct) return;
    const auto& cfg=Rules();
    const int level=Lv(src);
    const float power=Strength(src);
    if (!(power>0)) return;
    switch (src.slot.id)
    {
    case Blast:
        if (!shot.direct && shot.wall && Proc(shot,cfg.blast.chance[level],cfg.blast.icd[level]))
        { Explosion(src,shot.end,power); Gain(src); }
        break;
    case Bounce:
        if (!shot.direct && shot.wall && Proc(shot,cfg.bounce.chance[level],cfg.bounce.icd[level]) &&
            Reflect(src,shot.end,{},power)) Gain(src);
        break;
    case Behead:
        if (src.piercing && shot.direct) Through(shot,power);
        break;
    case Pierce:
        if (shot.direct && Proc(shot,1.f,cfg.pierce.icd,true)) Through(shot,power);
        break;
    case Finale:
        if (!InFinal(src) || !FirstFinal(shot)) break;
        if (!shot.emitted) Visual(src,Event::Hit,shot.origin,shot.end,src.actor);
        if (A(src) && src.clip==0 && Matches(src))
            FinishMagazine({src,shot.origin,shot.end,cfg.finale.a_radius,power*cfg.finale.a_damage});
        break;
    case Beam:
        if (src.charged && Proc(shot,1.f,.03f,true)) Through(shot,power);
        break;
    }
}
inline void ReloadStart(const Source& src)
{
    auto& h=Hand(src);
    if (src.slot.id==Overclock || src.slot.id==LaserRound) { h.combo={}; h.stacks=0; }
}
inline void ReloadFinish(const Source& src,const Hero& player)
{
    Hand(src).reloadScale=1;
    if (A(src) && src.slot.id==Shock) ReloadPulse(src,player);
}
}
