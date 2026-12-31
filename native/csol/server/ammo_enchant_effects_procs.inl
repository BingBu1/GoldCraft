// SPDX-License-Identifier: GPL-3.0-or-later
namespace csol::scenario::enchant::fx::battle
{
inline void Electrify(const Source& src,const Target& t,float base,bool relay)
{
    const auto& cfg=Rules().arc;
    auto& s=StateFor(t.ref);
    if (Lv(src)>=3)
    {
        if (t.Ordinary()) s.shock=scene.now+cfg.stun[Lv(src)];
        if (relay) { s.coilUntil=scene.now+cfg.conduction; s.coilOwner=src; s.coilDamage=base; }
    }
    if (!B(src) || t.Ordinary()) return;
    s.charged={src,scene.now+cfg.b_duration,cfg.b_exposure};
    if (t.kind==Kind::Siren)
    {
        if (!host::Charging(t.ref)) s.surges=0;
        else if (++s.surges>=cfg.b_hits)
        {
            s.surges=0;
            host::Interrupt(t.ref);
        }
    }
}
inline void Chain(const Source& src,const Target& first,float power,int targets,bool relay)
{
    const auto& cfg=Rules().arc;
    Target from=first;
    std::bitset<Capacity> used;
    used.set(first.ref.index);
    for (int n=0;n<targets && Session(src.epoch);++n)
    {
        Target to;
        if (!Nearest(from.at,cfg.radius[Lv(src)],
                [&](const Target& t){return !used[t.ref.index];},to)) break;
        used.set(to.ref.index);
        Electrify(src,to,power,relay);
        Queue(src,to.ref,power*cfg.damage[Lv(src)]);
        Visual(src,Event::Hit,from.at,to.at,from.entity,to.entity);
        from=to;
    }
}
inline void Freeze(const Source& src, const Target& t, float power)
{
    const auto& cfg=Rules().cryo;
    auto& state=StateFor(t.ref);
    state.frost=0;
    state.frostOwner=src;
    state.shatter=power*cfg.shatter_damage;
    if (t.Ordinary())
    {
        state.freeze=scene.now+cfg.duration[Lv(src)];
        state.frostUntil=state.freeze;
        state.cryoExposure=state.frostSlow=0;
    }
    else
    {
        state.frostUntil=scene.now+cfg.elite_duration;
        state.cryoExposure=cfg.elite_exposure;
        state.frostSlow=cfg.elite_slow;
    }
    Visual(src,Event::Attach,t.at,t.at,0,t.entity,0,state.frostUntil-scene.now);
}
inline bool Frost(const HitPlan& h,float power)
{
    const auto& src=h.src;
    const auto& cfg=Rules().cryo;
    auto& state=StateFor(h.target.ref);
    if (state.freeze>scene.now || (state.cryoExposure>0 && state.frostUntil>scene.now)) return false;
    if (state.frostUntil<=scene.now) { state.frost=0; state.cryoExposure=0; }
    const int cap=int(cfg.stacks[Lv(src)]);
    state.frost=std::min(cap,state.frost+h.pellets);
    state.frostUntil=scene.now+cfg.stack_duration;
    state.frostSlow=std::min(h.target.Ordinary()?.8f:cfg.elite_slow,state.frost*cfg.slow[Lv(src)]);
    if (state.frost>=cap && Gate(src,cfg.icd))
    {
        Freeze(src,h.target,power);
        if (A(src) && Session(src.epoch))
        {
            Target nearby;
            if (Nearest(h.target.at,cfg.a_radius,[&](const Target& t)
                {return t.ref!=h.target.ref && t.Ordinary();},nearby) && Session(src.epoch))
                Freeze(src,nearby,power);
        }
    }
    else Visual(src,Event::Hit,h.point,h.target.at,0,h.target.entity);
    return true;
}
inline void Corrode(const Source& src,const Target& t,int count)
{
    const auto& cfg=Rules().acid;
    auto& m=StateFor(t.ref);
    const int cap=int(cfg.stacks);
    const int total=(m.corroded.until>scene.now ? m.acid : 0)+count;
    const int bursts=total/cap;
    // Pellets may be grouped by the host or committed individually. Carry
    // the remainder into the next cycle in either case, including lethal hits.
    AcidDose(m,src,total%cap);
    if (!bursts)
    {
        Visual(src,Event::Hit,t.at,t.at,0,t.entity);
        return;
    }
    if (A(src) && !m.nextAcid) m.nextAcid=scene.now+1.f;
    const float damage=Strength(src)*cfg.burst[Lv(src)];
    for (int i=0;i<bursts;++i)
    {
        // The center is lease-bound and hit exactly once. A lethal bullet
        // can still splash nearby survivors after the center has retired.
        Queue(src,t.ref,damage);
        Splash({src,t.at,t.ref,cfg.radius,damage});
    }
    Visual(src,Event::Critical,t.at,t.at,0,t.entity,cfg.radius);
}
inline void Explosion(const Source& src,Point at,float power)
{
    const auto& cfg=Rules().blast;
    const int level=Lv(src);
    Area area{src,at,{},cfg.radius[level],power*cfg.damage[level]};
    area.lift=cfg.lift[level]; area.falloff=true; area.gib=true; area.siege=B(src);
    Splash(area);
    if (A(src))
        Acquire(scene.fields,int(scene.fields.size()),src,FieldKind::Fragments,at,at,
            cfg.a_delay,cfg.a_radius,power*cfg.a_damage);
    Visual(src,Event::Hit,at,at,0,0,area.radius);
}
inline void Focus(const Source& src, const Target& target,float power,bool kill)
{
    if (!Matches(src) || !Owner(src,true)) return;
    const auto& cfg=Rules().behead;
    const int level=Lv(src);
    auto& hand=Hand(src);
    if (level>=3)
    {
        hand.stacks=std::min(int(cfg.stacks),hand.chainUntil>scene.now ? hand.stacks+1 : 1);
        hand.chainUntil=scene.now+cfg.duration;
    }
    if (A(src) && kill) hand.pierceUntil=scene.now+cfg.a_duration;
    const bool grenade=B(src) && kill && (++hand.count%int(cfg.b_kills)==0) && scene.now>=hand.grenadeAt;
    if (grenade) hand.grenadeAt=scene.now+cfg.b_cooldown;
    if (kill && cfg.radius[level]>0 && Gate(src,cfg.mist_icd))
        Splash({src,target.at,target.ref,cfg.radius[level],power*cfg.mist_damage});
    host::Ammo(src.actor,int(cfg.refund[level]),0,src.weapon);
    if (grenade && Owner(src,true)) host::Grenade(src.actor);
    Visual(src,Event::Kill,target.at,target.at,0,0,cfg.radius[level]);
}
inline void Rally(const Source& src,const Target& t)
{
    if (!Owner(src,true)) return;
    const auto& cfg=Rules().fury;
    const int level=Lv(src);
    Mend(src.actor,cfg.health[level],cfg.armor[level],B(src)?cfg.b_conversion:0.f,
        cfg.b_cap,cfg.b_decay_delay,cfg.b_decay);
    if (!Owner(src,true)) return;
    if (A(src))
    {
        auto& p=scene.people[src.actor];
        p.strike=Strength(src)*cfg.a_melee*ImpactWeight(Fury);
        p.strikeUntil=scene.now+cfg.a_duration;
        p.strikeSlot=src.slot.slot;
        host::Kick(src.actor,cfg.a_kick,cfg.a_duration);
    }
    if (!Owner(src,true)) return;
    const bool full=cfg.speed[level]>0 && host::Stamina(src.actor,0);
    if (full && Owner(src,true)) Haste(src.actor,cfg.speed[level],cfg.duration);
    if (Owner(src,true)) Visual(src,full?Event::Charge:Event::Kill,host::Player(src.actor).at,t.at,src.actor);
}
inline void Tag(const Source& src,const Target& t)
{
    auto& hand=Hand(src);
    for (auto& held:scene.people[src.actor].hands)
    {
        if (!held.mark) continue;
        auto& prev=scene.monsters[held.mark.index];
        if (prev.lease==held.mark.lease && prev.marked.src.actor==src.actor) prev.marked={};
        held.mark={};
    }
    hand.mark=t.ref;
    const auto& cfg=Rules().mark;
    auto& m=StateFor(t.ref);
    m.marked={src,scene.now+cfg.duration[Lv(src)],cfg.exposure[Lv(src)]};
    m.markPenalty=cfg.weaken[Lv(src)];
    m.markedLight=Lv(src)>=2 ? scene.now+.7f : 0;
    Visual(src,Event::Attach,t.at,t.at,0,t.entity,0,cfg.duration[Lv(src)]);
}
inline void Whiteout(const Source& src,Point at,float power)
{
    const auto& cfg=Rules().holy;
    const int level=Lv(src);
    const float radius=cfg.radius[level];
    Within(at,radius,[&](const Target& t,float)
    {
        if (!host::Visible(at,t.at) || !Session(src.epoch)) return;
        auto& s=StateFor(t.ref);
        if (t.Ordinary())
        {
            s.shock=std::max(s.shock,scene.now+cfg.duration[level]);
            s.holy={src,scene.now+cfg.duration[level],cfg.exposure[level]};
        }
        else
        {
            SetPressure(s,cfg.elite_slow,cfg.elite_duration);
            if (A(src))
            {
                s.lit=scene.now+cfg.a_duration;
                Queue(src,t.ref,power*cfg.a_damage);
            }
        }
    });
    if (B(src) && Session(src.epoch))
        Friends(at,radius,[&](const Hero& p)
        {
            if (!host::Visible(at,p.at)) return;
            host::Cleanse(p.index);
            if (Session(src.epoch) && host::Player(p.index).life==p.life)
                host::Stamina(p.index,cfg.b_stamina);
        });
    Visual(src,Event::Hit,at,at,0,0,radius,cfg.light[level]);
}
inline void Impact(const Source& src,const Target& t,Point direction,float force,float amount,Ref previous={},int hops=0)
{
    if (!t.Ordinary()) return;
    direction.z=0;
    direction=direction.Unit();
    auto velocity=direction*force;
    velocity.z=std::min(140.f,force*.2f);
    if (amount>0)
        StateFor(t.ref).push={src,scene.now+.7f,amount,force,direction,previous,hops};
    host::Impulse(t.ref,velocity,true);
}
inline void PushHit(const Target& victim,const Target* other)
{
    auto& push=StateFor(victim.ref).push;
    if (push.end<=scene.now || (other && (other->ref==push.previous || !other->Ordinary()))) return;
    const auto hit=push;
    push={};
    const auto& src=hit.src;
    if (!Owner(src)) return;
    const auto& cfg=Rules().shock;
    if (B(src) && other && hit.hops<cfg.b_chain)
    {
        Impact(src,*other,hit.direction,hit.force*cfg.b_push,hit.damage,victim.ref,hit.hops+1);
        Queue(src,other->ref,hit.damage,true);
    }
    if (!Session(src.epoch)) return;
    Queue(src,victim.ref,hit.damage,Lv(src)>=3);
    Visual(src,Event::Critical,victim.at,victim.at,0,victim.entity,cfg.radius[Lv(src)]);
}
inline void ReloadPulse(const Source& src,const Hero& actor)
{
    if (src.slot.id!=Shock || !A(src) || !actor || !Gate(src,Rules().shock.icd[Lv(src)])) return;
    const auto& cfg=Rules().shock;
    Within(actor.at,cfg.a_radius,[&](const Target& t,float)
    {
        const auto delta=t.at-actor.at;
        if (t.Ordinary() && delta.Dot(actor.forward)>=0 && host::Visible(actor.at,t.at) && Session(src.epoch))
            Impact(src,t,delta,cfg.a_push,0);
    });
    Visual(src,Event::ProcA,actor.at,actor.at,src.actor,0,cfg.a_radius);
}
inline bool Reflect(const Source& src,Point at, Ref first,float amount)
{
    const auto& cfg=Rules().bounce;
    std::bitset<Capacity> used;
    if (first) used.set(first.index);
    float power=amount*cfg.damage[Lv(src)];
    bool touched=false;
    for (int n=0;n<int(cfg.targets[Lv(src)]) && Session(src.epoch);++n)
    {
        Target t;
        if (!Nearest(at,cfg.radius[Lv(src)],[&](const Target& v){return !used[v.ref.index];},t)) break;
        used.set(t.ref.index);
        if (A(src)) power+=amount*cfg.damage[Lv(src)]*cfg.a_increase;
        Queue(src,t.ref,power*(B(src)?cfg.b_headshot:1.f),false,false,B(src));
        Visual(src,B(src)?Event::Critical:Event::Hit,at,t.at,0,t.entity);
        touched=true;
        at=t.at;
    }
    return touched;
}
inline void Fan(const HitPlan& h, float amount)
{
    const auto& src=h.src;
    const auto& cfg=Rules().split;
    const int level=Lv(src);
    const int count=int(cfg.count[level]);
    const float step=count>1 ? cfg.angle/(count-1) : 0;
    const auto forward=h.direction.Unit();
    std::bitset<Capacity> claimed;
    claimed.set(h.target.ref.index);
    const auto start=h.point+forward*8.f;
    const float halfAngle=cfg.angle*.5f;
    constexpr float radians=3.14159265f/180.f;
    const float correction=A(src)?std::tan(cfg.a_correction*radians):0;
    for (int n=0;n<count && Session(src.epoch);++n)
    {
        const float theta=(n*step-(count>1?halfAngle:0))*radians;
        const float cs=std::cos(theta),sn=std::sin(theta);
        const Point direction{forward.x*cs-forward.y*sn,forward.x*sn+forward.y*cs,forward.z};
        const auto end=host::Stop(start,start+direction*cfg.distance);
        float best=(end-start).Squared()+1;
        Target found;
        Within(start,cfg.distance,[&](const Target& t,float)
        {
            if (claimed.test(t.ref.index)) return;
            const auto delta=t.at-start;
            const float along=delta.Dot(direction);
            if (along<=0 || delta.Dot(forward)<=0 || Square(along)>=best) return;
            const auto closest=Project(start,end,t.at);
            if ((t.Nearest(closest)-closest).Squared()>Square(2.f+correction*along)) return;
            if (!host::Visible(start,t.at)) return;
            best=Square(along); found=t;
        });
        Point point=end;
        if (found.ref && Session(src.epoch))
        {
            const bool head=A(src) && (n%2==0);
            point=found.at;
            if (head) point.z+=found.half.z*.65f;
            claimed.set(found.ref.index);
            const float base=amount*cfg.damage[level];
            Queue(src,found.ref,base*(head?cfg.a_headshot:1.f),level>=3,false,head);
            if (B(src)) SetDose(StateFor(found.ref).bleed,src,cfg.b_duration,amount*cfg.b_damage);
        }
        Visual(src,Event::Hit,start,point,0,found.entity);
    }
}
}
