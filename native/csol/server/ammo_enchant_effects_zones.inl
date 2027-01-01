// SPDX-License-Identifier: GPL-3.0-or-later
namespace csol::scenario::enchant::fx::battle
{
// These fields have no use, touch, network baseline or solid hull. They are
// generation-stamped logical entities, never invisible edicts. Visuals use
// bounded PVS events and changing the visual budget cannot affect a tick.
template<std::size_t N>
Zone& Acquire(std::array<Zone,N>& fields,int limit, const Source& src, FieldKind kind,
              Point from, Point to,float duration,float radius, float damage, int perOwner=0, Zone* displaced=nullptr)
{
    const int count=std::clamp(limit,1,static_cast<int>(N));
    int free=-1, oldest=0, mine=-1, owned=0;
    for (int n=0;n<count;++n)
    {
        auto& z=fields[n];
        if (z.kind==FieldKind::Empty) { if (free<0) free=n; continue; }
        if (z.stamp<fields[oldest].stamp) oldest=n;
        if (z.src.actor==src.actor && z.src.slot.generation==src.slot.generation && z.kind==kind)
        {
            ++owned;
            if (mine<0 || z.stamp<fields[mine].stamp) mine=n;
        }
    }
    auto& z=fields[perOwner && owned>=perOwner ? mine : free>=0 ? free : oldest];
    if (displaced && z.kind!=FieldKind::Empty) *displaced=z;
    z={src,++scene.nextZone,kind,from,to,scene.now,scene.now+duration,scene.now,scene.now+.5f,radius,damage,radius};
    return z;
}
inline void Fog(const Source& src,Point at)
{
    const auto& cfg=Rules().nano;
    Acquire(scene.fields,int(scene.fields.size()),src,FieldKind::NanoFog,at,at,cfg.a_duration,cfg.a_radius,cfg.a_heal);
    Visual(src,Event::ProcA,at,at,0,0,cfg.a_radius,cfg.a_duration);
}
inline void Gas(const Source& src,const Target& t,float damage)
{
    const auto& cfg=Rules().plague;
    const int level=Lv(src);
    const float r=cfg.radius[level];
    Acquire(scene.gas,scene.policy.pools,src,FieldKind::Gas,t.foot,t.foot,
        cfg.duration[level],r,damage*cfg.damage[level]*(t.Major()?cfg.elite_bonus:1.f),2);
    Visual(src,Event::Attach,t.foot,t.foot,0,0,r,cfg.duration[level]);
}
inline void Field(const Source& src, FieldKind kind, Point a, Point b,
                  float duration, float radius,float damage)
{
    Acquire(scene.fields,int(scene.fields.size()),src,kind,a,b,duration,radius,damage);
    Visual(src,Event::ProcA,a,b,0,0,radius,duration);
}
inline void SetBomb(const Source& src,const Target& target,float damage,int generation)
{
    const auto& cfg=Rules().bomb;
    auto& m=StateFor(target.ref);
    if (m.bomb.end>scene.now) return;
    m.bomb={src,scene.now+cfg.duration,scene.now+.3f,damage,generation,target.Ordinary()};
    Visual(src,Event::Attach,target.at,target.at,0,target.entity,cfg.radius[Lv(src)],cfg.duration);
}
inline void TriggerBomb(TimedBomb bomb,const Target& t,bool early)
{
    const auto& src=bomb.src;
    if (!Owner(src)) return;
    const auto& cfg=Rules().bomb;
    const int level=Lv(src);
    if (early && cfg.early[level]<=0) return;
    const float power=bomb.damage*(early?1.f+cfg.early[level]:1.f);
    if (!early && t.Ordinary()) Queue(src,t.ref,t.hp+1,level>=2,true,false,0,true);
    Area area{src,t.at,t.Ordinary()?t.ref:Ref{},cfg.radius[level],power};
    area.gib=level>=2;
    area.siege=B(src);
    if (A(src) && bomb.generation<cfg.a_generations) area.spread=bomb.generation+1;
    Splash(area);
    Visual(src,Event::End,t.at,t.at,0,t.entity,area.radius);
}
inline void SetPressure(Monster& state,float ratio,float duration)
{
    state.specialSlow=state.specialUntil>scene.now ? std::max(state.specialSlow,ratio) : ratio;
    state.specialUntil=scene.now+duration;
}
inline void Slow(Monster& state,float amount,float duration)
{
    state.slow=state.statusUntil>scene.now ? std::max(state.slow,amount) : amount;
    state.statusUntil=scene.now+duration;
}
inline void SlowArea(const Source& src,Point at,float radius,float amount,float duration)
{
    Within(at,radius,[&](const Target& t,float)
    {
        if (t.Ordinary() && host::Visible(at,t.at) && Session(src.epoch))
            Slow(StateFor(t.ref),amount,duration);
    });
}
inline void SetDose(Pulse& pulse, const Source& src, float duration, float perSecond)
{
    const float first=pulse.until>scene.now ? pulse.next : scene.now+Step;
    pulse={src,scene.now+duration,first,perSecond};
}
// Only bullet impacts advance the detonation counter. A spent center
// retains one base DOT without borrowing a layer from the next cycle.
inline void AcidDose(Monster& m,const Source& src,int stacks)
{
    const auto& cfg=Rules().acid;
    const int level=Lv(src);
    if (m.corroded.until<=scene.now || !A(src) || m.corroded.src.actor!=src.actor ||
        m.corroded.src.slot.slot!=src.slot.slot || m.corroded.src.slot.generation!=src.slot.generation)
        m.nextAcid=0;
    m.acid=stacks;
    SetDose(m.corroded,src,std::max(Step,cfg.duration[level]),
        Strength(src)*cfg.dot[level]*std::max(1,stacks));
}
inline void SpreadAcid(const Source& src,Ref ref,int layers)
{
    auto& m=StateFor(ref);
    const int incoming=std::min(layers,int(Rules().acid.stacks)-1);
    // Never detonate from another explosion or a death callback. Refresh
    // an existing stronger stack without stealing its damage attribution.
    if (m.corroded.until>scene.now && m.acid>=incoming && Matches(m.corroded.src))
    {
        m.corroded.until=scene.now+std::max(Step,Rules().acid.duration[Lv(m.corroded.src)]);
        return;
    }
    AcidDose(m,src,incoming);
}
inline void Burn(const Source& src,const Target& t,float damage)
{
    const auto& cfg=Rules().fire;
    auto& m=StateFor(t.ref);
    const bool newDose=m.fire.until<=scene.now;
    SetDose(m.fire,src,cfg.duration[Lv(src)],damage);
    if (newDose)
    {
        m.burnFx=scene.now+.7f;
        Visual(src,Event::Attach,t.at,t.at,0,t.entity,0,cfg.duration[Lv(src)]);
    }
}
inline bool TickDose(Pulse& p,Ref ref,bool pierce,bool retain=false)
{
    if (!p.until || scene.now<p.next) return false;
    const auto now=std::min(scene.now,p.until);
    if (now>=p.next)
    {
        const int ticks=1+static_cast<int>((now-p.next)/Step);
        p.next+=ticks*Step;
        Queue(p.src,ref,p.perSecond*(ticks*Step),false,pierce);
        if (retain && scene.now>=p.until)
        {
            // Keep the final burn's owner until its death callbacks finish.
            p.until=scene.now;
            return true;
        }
    }
    if (scene.now>=p.until) p={};
    return false;
}
inline bool Deliver(const Packet& hit)
{
    if (!Owner(hit.source)) return false;
    Target t;
    if (!host::Current(hit.victim,t)) return false;
    const auto& src=hit.source;
    Packet packet=hit;
    if (!packet.execute && packet.measure==Measure::Fraction)
        packet.damage=TargetDamage(t,packet.damage);
    packet.measure=Measure::Health;
    if (!(packet.damage>0) || !std::isfinite(packet.damage) || !Session(src.epoch)) return false;
    const bool killed=host::Damage(packet);
    if (killed && src.slot.id==Beam && B(src) && Matches(src))
    {
        auto& h=Hand(src);
        if (h.previousSerial==src.serial && ++h.stacks>=Rules().beam.b_kills)
        {
            const auto& beam=Rules().beam;
            h.chargeAt=std::min(h.chargeAt,scene.now-beam.duration[Lv(src)]*beam.b_return);
        }
    }
    return killed;
}
inline void Burst(const Area& area)
{
    const auto& src=area.src;
    if (!Owner(src)) return;
    bool inherited=false;
    Within(area.at,area.radius,[&](const Target& t,float squared)
    {
        if (t.ref==area.skip || !host::Visible(area.at,t.at) || !Session(src.epoch)) return;
        const bool execute=t.Ordinary() && area.execute>0 && t.Ratio()<area.execute;
        float power=area.damage;
        if (area.siege && !t.Ordinary())
            power*=src.slot.id==Bomb ? Rules().bomb.b_siege : Rules().blast.b_siege;
        else if (area.falloff)
            power*=std::clamp(1.f-std::sqrt(squared)/area.radius,.15f,1.f);
        if (execute) power=t.hp+1;
        if (area.lift>0 && t.Ordinary())
        {
            auto rise=(t.at-area.at).Unit()*(area.lift*.55f);
            rise.z=area.lift;
            host::Impulse(t.ref,rise,true);
        }
        const bool killed=Deliver({src,t.ref,power,t.Ordinary()?0:area.cap,area.gib||execute,false,execute,execute});
        if (killed || !Session(src.epoch)) return;
        Target surviving;
        if (!host::Current(t.ref,surviving)) return;
        if (src.slot.id==Acid && Matches(src))
        {
            const auto& acid=Rules().acid;
            const int layers=B(src) ? std::max(1,int(acid.stacks*acid.b_transfer)) : 1;
            SpreadAcid(src,t.ref,layers);
        }
        if (area.poison>0)
            SetDose(StateFor(t.ref).poison,src,Rules().plague.b_duration,area.poison);
        if (!inherited && area.spread>=0 && t.Ordinary() && StateFor(t.ref).bomb.end<=scene.now)
        {
            inherited=true;
            SetBomb(src,surviving,area.damage,area.spread);
        }
    });
}
inline void Drain()
{
    auto& jobs=scene.jobs;
    if (jobs.draining) return;
    jobs.draining=true;
    const auto epoch=scene.epoch;
    while (jobs.count && Session(epoch))
    {
        const Job job=jobs.pending[jobs.head];
        jobs.head=(jobs.head+1)%jobs.pending.size();
        --jobs.count;
        if (job.splash) Burst(job.area);
        else Deliver(job.packet);
    }
    jobs.draining=false;
}

inline void HoleTick(Zone& z)
{
    const auto src=z.src;
    const auto& cfg=Rules().gravity;
    const int level=Lv(src);
    int pulled=0;
    Within(z.from,z.radius,[&](const Target& t,float)
    {
        if (!host::Visible(z.from,t.at) || !Session(src.epoch)) return;
        const float crush=t.Ordinary() ? cfg.crush[level] : std::max(cfg.crush[level],cfg.elite_crush);
        if (crush>0) Queue(src,t.ref,z.damage*crush*Step);
        if (!t.Ordinary())
        {
            SetPressure(StateFor(t.ref),cfg.elite_slow,Step+.08f);
            return;
        }
        ++pulled;
        auto to=z.from-t.at;
        to.z=0;
        const float speed=std::min(cfg.pull[level],std::sqrt(to.Squared())/Step);
        if (speed>1) host::Impulse(t.ref,to.Unit()*speed,false);
        if (pulled<=2) Visual(src,Event::Pulse,t.at,z.from,t.entity,0,z.radius,z.end-scene.now);
    });
    z.pulled=std::max(z.pulled,pulled);
}
inline void Collapse(const Zone& z)
{
    const auto& src=z.src;
    const auto& cfg=Rules().gravity;
    if (cfg.collapse[Lv(src)]>0)
    {
        Area area{src,z.from,{},z.radius,z.damage*cfg.collapse[Lv(src)]};
        if (A(src)) area.execute=cfg.a_execute;
        Splash(area);
    }
    if (B(src) && z.pulled)
    {
        const int count=std::min(z.pulled,int(cfg.b_target_cap));
        Friends(z.from,cfg.b_radius,[&](const Hero& hero)
        {
            host::Stamina(hero.index,count*cfg.b_stamina);
            if (Session(src.epoch) && host::Player(hero.index).life==hero.life)
                host::Ammo(hero.index,0,count*int(cfg.b_reserve));
        });
    }
    Visual(src,Event::End,z.from,z.from,0,0,z.radius);
}
inline void Hole(const Source& src, Point at,float damage)
{
    const auto& cfg=Rules().gravity;
    const int level=Lv(src);
    Zone old{};
    auto& hole=Acquire(scene.holes,scene.policy.singularities,src,FieldKind::Hole,at,at,
        cfg.duration[level],cfg.radius[level],damage,1,&old);
    const auto stamp=hole.stamp;
    // Expire a displaced hole exactly once, with its own center, owner and
    // pull count. Publish the replacement before any reentrant callbacks.
    if (old.kind==FieldKind::Hole && Owner(old.src)) Collapse(old);
    if (Session(src.epoch) && hole.stamp==stamp && hole.kind==FieldKind::Hole)
        Visual(src,Event::Attach,at,at,0,0,hole.radius,hole.end-hole.start);
}
inline void GasTick(Zone& z)
{
    const auto& cfg=Rules().plague;
    float multiplier=1;
    if (A(z.src))
        for (const auto& other:scene.gas)
            if (other.stamp!=z.stamp && other.kind==FieldKind::Gas && other.end>scene.now &&
                (other.from-z.from).Squared()<=Square(z.original+other.original) && Owner(other.src))
            { multiplier=cfg.a_multiplier; break; }
    z.radius=z.original*multiplier;
    const auto src=z.src;
    Within(z.from,z.radius,[&](const Target& t,float)
    {
        if (!host::Visible(z.from,t.at) || !Session(src.epoch)) return;
        auto& state=StateFor(t.ref);
        state.cloudUntil=scene.now+Step+.08f;
        state.cloudSlow=std::min(cfg.slow[Lv(src)],t.Ordinary()?1.f:.25f);
        state.poisonZone=src;
        state.zoneStamp=z.stamp;
        state.zoneBase=z.damage;
        Queue(src,t.ref,z.damage*multiplier*Step);
    });
}
inline void StripTick(const Zone& z)
{
    const auto epoch=z.src.epoch;
    Query();
    for (std::size_t i=0;i<scene.liveCount && Session(epoch);++i)
    {
        const auto& t=scene.live[i];
        auto p=Project(z.from,z.to,t.at);
        if (z.src.slot.id==Beam) p.z=t.foot.z;
        if ((t.Nearest(p)-p).Squared()<=Square(z.radius) && host::Visible(p,t.at))
            Queue(z.src,t.ref,z.damage*Step);
    }
}
inline void FinalBlast(const FinalShot& shot)
{
    Splash({shot.src,shot.to,{},shot.radius,shot.damage,0,0,0,false,true});
    Visual(shot.src,Event::ProcA,shot.from,shot.to,shot.src.actor,0,shot.radius);
}
inline void FinishMagazine(const FinalShot& shot)
{
    const auto index=FinalIndex(shot.src.actor,shot.src.slot.slot);
    const Stamp bit=Stamp{1}<<index;
    auto& q=scene.finals[index];
    if (!(scene.awaiting&bit))
    {
        if (Gate(shot.src,Rules().finale.icd)) { FinalBlast(shot); return; }
        q.first=q.count=0;
        scene.awaiting|=bit;
    }
    if (q.count==q.shots.size())
    {
        q.first=(q.first+1)%q.shots.size();
        --q.count;
    }
    q.shots[(q.first+q.count++)%q.shots.size()]=shot;
}
inline void FinishWaiting()
{
    const auto epoch=scene.epoch;
    // Only active slot queues are examined. The gate is charged on actual
    // delivery, never ahead of time. Move the job out before callbacks.
    for (Stamp active=scene.awaiting;active && Session(epoch);active&=active-1)
    {
        const int index=std::countr_zero(active);
        const Stamp bit=Stamp{1}<<index;
        if (!(scene.awaiting&bit) || scene.now<scene.people[index/2+1].hands[index%2].gate) continue;
        auto& q=scene.finals[index];
        const auto shot=q.shots[q.first];
        if (!Gate(shot.src,Rules().finale.icd)) { scene.awaiting&=~bit; continue; }
        q.first=(q.first+1)%q.shots.size();
        if (!--q.count) scene.awaiting&=~bit;
        FinalBlast(shot);
        Drain();
    }
}
inline void ZoneTick(Zone& z)
{
    if (z.kind==FieldKind::Empty || !Session(z.src.epoch)) return;
    if (scene.now>=z.end)
    {
        const auto last=z;
        z.kind=FieldKind::Empty;
        if (!Owner(last.src)) return;
        if (last.kind==FieldKind::Hole) Collapse(last);
        if (last.kind==FieldKind::Fragments)
        {
            for (float sign : {-1.f,1.f})
            {
                const Point end=host::Stop(last.from,last.from+Point{last.radius*.35f*sign,0,0});
                Splash({last.src,end,{},last.radius,last.damage,0,0,0,false,true});
                Visual(last.src,Event::ProcA,last.from,end,0,0,last.radius);
            }
        }
        return;
    }
    if (scene.now<z.next || z.kind==FieldKind::Fragments || !Owner(z.src)) return;
    const auto epoch=z.src.epoch, stamp=z.stamp;
    z.next=std::max(z.next+Step,scene.now+.01f);
    switch (z.kind)
    {
    case FieldKind::Hole: HoleTick(z); break;
    case FieldKind::Gas: GasTick(z); break;
    case FieldKind::Burn: Splash({z.src,z.from,{},z.radius,z.damage*Step}); break;
    case FieldKind::Plasma: StripTick(z); break;
    case FieldKind::NanoFog:
        Friends(z.from,z.radius,[&](const Hero& h) { Mend(h.index,z.damage*Step,0); });
        break;
    default: return;
    }
    if (Session(epoch) && z.stamp==stamp && scene.now>=z.visual)
    {
        z.visual=scene.now+.5f;
        Visual(z.src,Event::Pulse,z.from,z.to,0,0,z.radius,z.end-scene.now);
    }
}
inline void Zones()
{
    const auto epoch=scene.epoch;
    auto advance=[&](auto& fields)
    {
        for (auto& field:fields)
        {
            if (!Session(epoch)) return;
            if (field.kind==FieldKind::Empty) continue;
            ZoneTick(field);
            Drain();
        }
    };
    advance(scene.holes); advance(scene.gas); advance(scene.fields);
}
inline void Dots()
{
    const auto epoch=scene.epoch;
    for (std::size_t n=0;n<Capacity && Session(epoch);++n)
    {
        auto& m=scene.monsters[n];
        if (!m.lease) continue;
        const Ref ref{n,m.lease};
        if (m.surges && !host::Charging(ref)) m.surges=0;
        if (m.nextAcid && scene.now>=m.nextAcid)
        {
            const float due=m.nextAcid;
            m.nextAcid=0;
            if (m.corroded.until>=due && A(m.corroded.src))
            {
                Target t;
                if (host::Current(ref,t))
                {
                    const auto& cfg=Rules().acid;
                    const float ticks=1.f+std::floor(std::min(scene.now,m.corroded.until)-due);
                    Queue(m.corroded.src,ref,std::min(cfg.a_cap,t.maximum*cfg.a_fraction)*ticks,
                        false,true,false,0,false,Measure::Health);
                    if (due+ticks<=m.corroded.until) m.nextAcid=due+ticks;
                }
            }
        }
        if (m.markedLight && scene.now>=m.markedLight && m.marked.until>scene.now)
        {
            m.markedLight=scene.now+1.f;
            Target t;
            if (host::Night() && host::Current(ref,t))
            {
                const auto above=t.at+Point{0,0,t.half.z+12};
                Visual(m.marked.src,Event::Pulse,t.at,above,0,t.entity);
                if (!Session(epoch) || m.lease!=ref.lease) continue;
            }
        }
        if (m.fire.until>scene.now && scene.now>=m.burnFx)
        {
            Target t;
            if (host::Current(ref,t))
            {
                m.burnFx=scene.now+.7f;
                Visual(m.fire.src,Event::Pulse,t.at,t.at,0,t.entity,0,m.fire.until-scene.now);
                if (!Session(epoch) || m.lease!=ref.lease) continue;
            }
        }
        const bool finalAcid=TickDose(m.corroded,ref,A(m.corroded.src),true);
        const bool finalBurn=TickDose(m.fire,ref,false,true);
        TickDose(m.bleed,ref,false);
        TickDose(m.poison,ref,false);
        TickDose(m.melt,ref,true);
        TickDose(m.laserBurn,ref,false);
        if (m.bomb.end && (scene.now>=m.bomb.end || scene.now>=m.bomb.nextBeep))
        {
            Target t;
            if (!host::Current(ref,t)) continue;
            if (scene.now>=m.bomb.end)
            {
                const auto timed=m.bomb; m.bomb={};
                TriggerBomb(timed,t,false);
            }
            else
            {
                const float left=m.bomb.end-scene.now;
                m.bomb.nextBeep=scene.now+std::clamp(left*.25f,.08f,.45f);
                m.bomb.yellow=!m.bomb.yellow;
                Visual(m.bomb.src,m.bomb.yellow?Event::Critical:Event::Pulse,t.at,t.at,0,t.entity,0,left);
            }
        }
        if (scene.jobs.count) Drain();
        if (!Session(epoch) || m.lease!=ref.lease) continue;
        if (finalBurn && m.fire.until<=scene.now) m.fire={};
        if ((finalAcid || m.acid || m.nextAcid) && m.corroded.until<=scene.now)
        {
            m.corroded={}; m.acid=0; m.nextAcid=0;
        }
    }
}
inline void Tick(float now)
{
    const auto epoch=scene.epoch;
    if (!Session(epoch)) return;
    scene.now=now;
    scene.scanned=false;
    for (int n=1;n<=Players && Session(epoch);++n) UpdatePlayer(n);
    if (scene.awaiting && Session(epoch)) FinishWaiting();
    if (Session(epoch)) Dots();
    if (Session(epoch)) Zones();
    if (Session(epoch)) Drain();
}
}
