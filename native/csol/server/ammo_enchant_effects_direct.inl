// SPDX-License-Identifier: GPL-3.0-or-later
// Included once, with the same deterministic combat implementation in SDK tests.
namespace csol::scenario::enchant::fx::battle
{
inline void Clear(Policy policy)
{
    // Do not construct a multi-megabyte temporary on a Win32 game thread.
    // Invalidate first so a nested callback can never resume a prior lease.
    ++scene.epoch;
    if (!scene.epoch) ++scene.epoch;
    scene.policy=policy;
    scene.nextZone=0;
    scene.awaiting=0;
    scene.liveCount=0;
    scene.scanned=false;
    scene.jobs.count=scene.jobs.head=scene.jobs.peak=0;
    for (auto& p:scene.people) p={};
    for (auto& m:scene.monsters) m.lease=0;
    for (auto& z:scene.holes) z.kind=FieldKind::Empty;
    for (auto& z:scene.gas) z.kind=FieldKind::Empty;
    for (auto& z:scene.fields) z.kind=FieldKind::Empty;
}
inline void RemovePlayer(int actor)
{
    if (actor<1 || actor>Players) return;
    scene.people[actor]={};
    scene.awaiting&=~(Stamp{3}<<FinalIndex(actor,1));
    // A new connection can have the same slot and spawn count as the patient.
    for (auto& user:scene.people)
        for (auto& h:user.hands)
            if (h.medicalTarget==actor)
                h.medicalTarget=h.medicalLife=h.stacks=0;
    for (auto& m:scene.monsters)
    {
        if (!m.lease) continue;
        if (m.marked.src.actor==actor) m.marked={};
        if (m.push.src.actor==actor) m.push={};
        if (m.bomb.src.actor==actor) m.bomb={};
        if (m.corroded.src.actor==actor) { m.corroded={}; m.acid=0; m.nextAcid=0; }
    }
    const auto orphan=[&](auto& fields)
    {
        for (auto& z:fields)
            if (z.kind!=FieldKind::Empty && z.src.actor==actor)
            {
                z.end=std::min(z.end,scene.now+.5f);
                z.src.actor=0; // Ground effect fades independently. Never resolve a future occupant.
            }
    };
    orphan(scene.holes); orphan(scene.gas); orphan(scene.fields);
}
inline void Death(int actor)
{
    if (actor<1 || actor>Players) return;
    auto& user=scene.people[actor];
    user.hasteUntil=user.strikeUntil=user.frenzyUntil=user.maxBonus=0;
    user.boosted=false;
    for (auto& h:user.hands)
    {
        h.stacks=0; h.combo={}; h.chainUntil=h.pierceUntil=0;
        h.medicalTarget=h.medicalLife=0;
        h.power=0;
        h.reloadScale=1;
    }
}
inline void Replace(int actor,int hand)
{
    if (actor<1 || actor>Players || hand<1 || hand>2) return;
    auto& user=scene.people[actor];
    scene.awaiting&=~(Stamp{1}<<FinalIndex(actor,hand));
    auto& h=user.hands[hand-1];
    if (auto* marked=Find(h.mark); marked && marked->marked.src.actor==actor &&
        marked->marked.src.slot.slot==hand) scene.monsters[h.mark.index].marked={};
    if (user.strikeSlot==hand) user.strikeUntil=0;
    if (user.rageSlot==hand) user.frenzyUntil=0;
    // Switching a gun never calls Replace. A paid reroll cannot shorten the
    // slot's existing cooldown or repeat an unspent pellet.
    const float gate=std::max(h.gate,h.finalPushAt);
    h={}; h.gate=gate; h.since=scene.nextSerial; h.chargeAt=scene.now;
}
inline void Haste(int index,float amount,float seconds)
{
    if (!(amount>0)) return;
    auto& p=scene.people[index];
    const bool changed=p.hasteUntil<=scene.now || p.haste<amount;
    if (p.hasteUntil<=scene.now || p.haste<amount) p.haste=amount;
    p.hasteUntil=std::max(p.hasteUntil,scene.now+seconds);
    p.boosted=true;
    if (changed) host::SpeedChanged(index);
}
inline void Mend(int index,float health,float armor,float conversion=0,float cap=0,
    float delay=0,float decay=0)
{
    const auto epoch=scene.epoch;
    const float gained=host::Heal(index,health,armor,conversion,cap);
    if (gained>0 && Session(epoch))
    {
        auto& p=scene.people[index];
        p.maxBonus=std::min(std::max(cap,p.maxBonus),p.maxBonus+gained);
        p.armorDelay=scene.now+delay;
        p.armorTick=p.armorDelay;
        p.armorDrain=decay;
    }
}
inline float HealthRatio(const Hero& p)
{ return p.maximum>0 ? std::clamp(p.health/p.maximum,0.f,1.f) : 1.f; }
inline bool InFinal(const Source& src)
{
    if (src.slot.id!=Finale || src.consumed<=0 || src.capacity<1 || src.clip<0) return false;
    const auto& cfg=Rules().finale;
    const int count=std::max(1,static_cast<int>(src.capacity*cfg.threshold[Lv(src)]));
    return src.clip<count;
}
inline int Charge(const Source& src,const Channel& h)
{
    const float duration=Rules().beam.duration[Lv(src)];
    if (scene.now>=h.chargeAt+duration) return 100;
    return std::clamp(static_cast<int>(100.f*(scene.now-h.chargeAt)/duration),0,99);
}
inline Hud Presentation(Source src,const Hero& p)
{
    Hud result{};
    if (!src.slot || !Session(src.epoch) || src.actor<=0 || src.actor>Players) return result;
    auto& hand=Hand(src);
    auto& user=scene.people[src.actor];
    const int level=Lv(src);
    result.weapon=src.weapon;
    if (user.frenzyUntil>scene.now) result.flags|=HudFlags::Frenzy;
    switch (src.slot.id)
    {
    case Behead:
    {
        auto& cfg=Rules().behead;
        result.stacks=hand.chainUntil>scene.now ? hand.stacks : 0;
        result.shotTime=result.reloadTime=1.f/(1.f+result.stacks*cfg.focus[level]);
        if (hand.pierceUntil>scene.now) result.flags|=HudFlags::MarkedRound;
        break;
    }
    case Pact:
        result.charge=std::clamp(static_cast<int>((1.f-HealthRatio(p))*100.f+.5f),0,100);
        result.shotTime=1.f/(1.f+(1.f-HealthRatio(p))*Rules().pact.rate[level]);
        break;
    case Execute:
        result.reloadTime=1.f/hand.reloadScale;
        break;
    case Finale:
        if (src.clip>0)
        {
            --src.clip; // HUD describes the next shot, not the one just fired.
            src.consumed=1;
            if (InFinal(src)) result.flags|=HudFlags::FinalClip;
        }
        else if (src.clip==0 && B(src)) result.reloadTime=1.f/Rules().finale.b_reload;
        break;
    case Overclock:
        if (scene.now-hand.shotAt<=Rules().overclock.timeout) result.stacks=hand.stacks;
        result.shotTime=1.f/(1.f+result.stacks*Rules().overclock.rate[level]);
        break;
    case LaserRound:
        if (B(src) && scene.now-hand.shotAt<=Rules().laser.b_timeout)
            result.charge=100*hand.stacks/int(Rules().laser.b_hits);
        break;
    case Beam:
        result.charge=Charge(src,hand);
        if (result.charge==100) result.flags|=HudFlags::Charged;
        break;
    }
    return result;
}
inline void UpdatePlayer(int index)
{
    auto& p=scene.people[index];
    const auto epoch=scene.epoch;
    if (p.frenzyUntil>0 && (p.frenzyUntil<=scene.now ||
        !host::HoldRage(index,p.rageGeneration,p.rageLife)))
    {
        p.frenzyUntil=p.frenzyPower=0;
        p.rageSlot=p.rageLife=0;
        p.rageGeneration=0;
    }
    if (p.boosted && scene.now>=p.hasteUntil)
    {
        p.boosted=false;
        host::SpeedChanged(index);
        if (!Session(epoch)) return;
    }
    if (p.maxBonus>0 && scene.now>=p.armorTick)
    {
        const float amount=std::min(p.maxBonus,p.armorDrain);
        p.maxBonus-=amount; p.armorTick=scene.now+1;
        host::Decay(index,amount);
        if (!Session(epoch)) return;
    }
    for (auto& hand:p.hands)
    {
        if (hand.id==Beam && !hand.readyShown &&
            scene.now>=hand.chargeAt+Rules().beam.duration[hand.count])
        {
            hand.readyShown=true;
            host::Feedback(index,Cue::Charged);
            if (!Session(epoch)) return;
        }
        if ((hand.id==Behead && hand.chainUntil<=scene.now) ||
            (hand.id==Overclock && scene.now-hand.shotAt>Rules().overclock.timeout))
        { hand.stacks=0; hand.combo={}; }
    }
}
inline bool RageActive(const Person& user,Stamp generation,int life,float now)
{
    return user.frenzyUntil>now && generation && user.rageGeneration==generation && user.rageLife==life;
}
inline bool Prevent(const Source& src,const Hero& p,float damage,bool swallowed,float now=scene.now)
{
    if (swallowed || !p || damage<p.health || !Session(src.epoch)) return false;
    auto& user=scene.people[p.index];
    if (RageActive(user,src.slot.generation,p.life,now)) return true;
    if (src.slot.id!=Pact || !A(src) || user.escapeAt>now) return false;
    const auto& cfg=Rules().pact;
    user.escapeAt=now+cfg.a_cooldown;
    user.rageSlot=src.slot.slot;
    user.rageGeneration=src.slot.generation;
    user.rageLife=src.life;
    user.frenzyUntil=now+cfg.a_duration;
    user.frenzyPower=cfg.a_rage;
    return true;
}
inline void Begin(Shot& shot,const Hero& user)
{
    auto& src=shot.src;
    auto& hand=Hand(src);
    const int level=Lv(src);
    const auto& cfg=Rules();
    shot.previousFire=hand.shotAt;
    hand.shotAt=scene.now;
    switch (src.slot.id)
    {
    case Behead:
        src.piercing=A(src) && hand.pierceUntil>scene.now;
        hand.pierceUntil=0;
        if (B(src) && hand.chainUntil>scene.now && hand.stacks>=cfg.behead.b_focus &&
            src.consumed>0 && Probability(cfg.behead.b_chance))
            host::Ammo(src.actor,src.consumed,0,src.weapon);
        break;
    case Pact:
    {
        const auto cost=cfg.pact.cost;
        const auto threshold=std::max(1,src.slot.pactShots);
        hand.count+=std::max(1,src.consumed);
        if (hand.count<threshold) break;
        const int payments=hand.count/threshold;
        hand.count%=threshold;
        if (user.health<=1) break;
        host::BloodPrice(src.actor,cost*payments);
        if (!Owner(src,true)) return;
        host::Feedback(src.actor,Cue::Blood);
        Visual(src,Event::Self,shot.origin,user.at,src.actor,src.actor);
        if (!B(src) || !Matches(src) || !Gate(src,.03f)) break;
        const auto& pact=Rules().pact;
        std::bitset<Capacity> used;
        for (int n=0;n<static_cast<int>(pact.b_targets) && Session(src.epoch);++n)
        {
            Target nearest;
            if (!Nearest(user.at,pact.b_radius,[&](const Target& t) { return !used[t.ref.index]; },nearest)) break;
            used.set(nearest.ref.index);
            // Keep b_damage in HP. On high-tier targets the level's pact
            // coefficient can exceed that floor. Apply resistance once.
            if (nearest.maximum>0)
                Queue(src,nearest.ref,std::max(Strength(src)*pact.damage[level],
                    src.slot.powerMult*pact.b_damage/nearest.maximum));
            Visual(src,Event::ProcB,user.at,nearest.at,src.actor,nearest.entity);
        }
        break;
    }
    case Overclock:
        if (scene.now-shot.previousFire>cfg.overclock.timeout)
        { hand.stacks=0; hand.combo={}; }
        if (A(src) && hand.stacks>=cfg.overclock.stacks[level] && src.consumed>0 &&
            Probability(cfg.overclock.a_chance)) host::Ammo(src.actor,src.consumed,0,src.weapon);
        break;
    case LaserRound:
    case DeathRayRound:
        // Projectiles may not produce a trace until much later.
        shot.direction=user.forward;
        break;
    case Beam:
        src.charged=Charge(src,hand)==100;
        hand.chargeAt=scene.now;
        hand.count=level;
        hand.readyShown=false;
        break;
    }
}
inline void Medical(Shot& shot,const Hero& p)
{
    const auto& src=shot.src;
    if (src.slot.id!=Nano || !p || p.index==src.actor || !Owner(src,true)) return;
    const auto& cfg=Rules().nano;
    if (!Gate(src,cfg.icd)) return;
    auto& h=Hand(src);
    if (h.medicalTarget!=p.index || h.medicalLife!=p.life)
    {
        h.medicalTarget=p.index; h.medicalLife=p.life;
        h.stacks=0;
    }
    const bool pulse=A(src) && ++h.stacks>=cfg.a_hits;
    if (pulse) h.stacks=0;
    Mend(p.index,cfg.health[Lv(src)],0,B(src) ? 1.f : 0.f,cfg.b_cap,cfg.b_decay_delay,cfg.b_decay);
    if (!Owner(src,true) || host::Player(p.index).life!=p.life) return;
    if (cfg.stamina[Lv(src)]>0) host::Stamina(p.index,cfg.stamina[Lv(src)]);
    if (!Session(src.epoch) || host::Player(p.index).life!=p.life) return;
    Haste(p.index,cfg.speed[Lv(src)],cfg.duration);
    if (!Session(src.epoch) || host::Player(p.index).life!=p.life) return;
    host::Feedback(p.index,Cue::Medical);
    Visual(src,Event::Hit,shot.origin,p.at,src.actor,p.index);
    if (pulse && Session(src.epoch)) Fog(src,p.at);
    Gain(src);
}
// Called by the actual spread loops. Trace itself is not a pellet boundary:
// a piercing bullet or a skipped player can report several contacts.
inline void Pellet(Shot& shot, Point direction, float horizontal, float vertical)
{
    if (shot.src.slot.id!=DeathRayRound || !shot.eligible || shot.delayed ||
        shot.rayCount==shot.rays.size() || !direction.Finite() ||
        !std::isfinite(horizontal) || !std::isfinite(vertical)) return;
    shot.rays[shot.rayCount++]={direction.Unit(),{},{},horizontal,vertical};
}
inline void Trace(Shot& shot, const Target* target, Point point, Point direction,
                  float raw,bool head,bool wall)
{
    if (!shot.eligible || !Session(shot.src.epoch) || !point.Finite() || !direction.Finite() ||
        !(raw>0) || !std::isfinite(raw)) return;
    if (!shot.impact || (!shot.direct && target))
    {
        shot.end=point;
        shot.direction=direction.Unit();
    }
    shot.impact=true;
    shot.wall|=wall;
    if (!target || !target->ref) return;
    if (shot.rayCount)
    {
        auto& pellet=shot.rays[shot.rayCount-1];
        if (!pellet.first) { pellet.first=target->ref; pellet.end=point; }
    }
    auto& row=shot.contacts[target->ref.index];
    if (row.serial!=shot.src.serial || row.ref!=target->ref)
        row={shot.src.serial,target->ref,point,direction.Unit(),0,false};
    ++row.count;
    row.head|=head;
    row.point=point;
    shot.traced.set(target->ref.index);
}
inline float Vulnerability(const Monster& m)
{
    const auto now=scene.now;
    float expose=0;
    if (m.marked.until>now) expose+=m.marked.ratio;
    if (m.charged.until>now) expose+=m.charged.ratio;
    if (m.frostUntil>now) expose+=m.cryoExposure;
    if (m.holy.until>now) expose+=m.holy.ratio;
    return std::min(scene.policy.vulnerabilityCap,1.f+expose);
}
inline float Speed(const Monster& m)
{
    float ratio=1;
    const float now=scene.now;
    if (m.freeze>now || m.shock>now) return 0;
    if (m.frostUntil>now) ratio=std::min(ratio,1.f-m.frostSlow);
    if (m.cloudUntil>now) ratio=std::min(ratio,1.f-m.cloudSlow);
    if (m.statusUntil>now) ratio=std::min(ratio,1.f-m.slow);
    if (m.specialUntil>now) ratio=std::min(ratio,1.f-m.specialSlow);
    if (m.bomb.end>now && m.bomb.src.slot.id==Bomb && m.bomb.mobile)
        ratio*=Rules().bomb.speed;
    return ratio;
}
inline Bounty Reward(const Source& src,const Target& t)
{
    Bounty loot;
    if (src.slot.id!=Midas || !Session(src.epoch)) return loot;
    const auto& cfg=Rules().midas;
    loot.money=cfg.money[Lv(src)]*(t.Major()?cfg.elite_bonus:1.f);
    loot.chance=cfg.chance[Lv(src)];
    loot.coins=cfg.coins[Lv(src)];
    loot.guaranteed=t.Major();
    return loot;
}

inline float Wall(const Source& src,float damage,float maximum)
{
    if (!(damage>0) || !(maximum>0) || !std::isfinite(maximum)) return damage;
    const auto id=src.slot.id;
    float weight=0;
    if (id==Blast) weight=Rules().blast.wall[Lv(src)]*(B(src)?Rules().blast.b_siege:1.f);
    else if (id==Pierce) weight=Rules().pierce.wall[Lv(src)];
    else if (id==Pact) weight=Rules().pact.damage[Lv(src)];
    else if (InFinal(src)) weight=Rules().finale.damage[Lv(src)];
    const float extra=maximum*std::min(.1f,Rules().power.wall*Strength(src)*weight);
    return std::isfinite(damage+extra) ? damage+extra : damage;
}
// A teammate with an empty slot still benefits from the active debuff.
// Use the strongest active provider's tier, never the teammate's weapon.
inline float SharedStrength(const Monster& m)
{
    float value=0;
    const auto use=[&](const Curse& c) {
        if (c.until>scene.now && c.ratio>0) value=std::max(value,Strength(c.src));
    };
    use(m.marked); use(m.charged); use(m.holy);
    if (m.frostUntil>scene.now && m.cryoExposure>0)
        value=std::max(value,Strength(m.frostOwner));
    return value*Rules().power.support;
}
inline float Modify(HitPlan& h, Shot* shot, const Packet* secondary,
                    const Hero& actor,float amount,bool teamHit=false)
{
    const Target& target=h.target;
    const auto* m=Find(target.ref);
    const float now=scene.now;
    const auto& cfg=Rules();
    if (!(amount>0) || !std::isfinite(amount)) return amount;
    const float weapon=amount;
    if (secondary)
    {
        h.src=secondary->source; h.bypass=secondary->pierce; h.head=secondary->head;
        h.gib=secondary->gib; h.cap=secondary->cap; h.execute=secondary->execute && target.Ordinary();
        h.charged=h.src.slot.id==Beam;
        // A secondary packet carries already scaled damage. Never apply
        // damage/weapon upgrades or hit procs a second time.
        return amount;
    }
    float strength=0;
    if (shot && shot->eligible && Matches(shot->src))
    {
        const auto& src=shot->src;
        h.src=src;
        const int level=Lv(src);
        auto& row=shot->contacts[target.ref.index];
        const bool traced=shot->traced[target.ref.index] && row.ref==target.ref && row.count>0;
        if (traced)
        {
            h.pellets=row.count;
            h.head=row.head;
            h.point=row.point;
            h.direction=row.direction;
            row.count=0; row.head=false;
        }
        else
        {
            h.point=target.at; h.direction=(target.at-shot->origin).Unit();
        }
        h.direct=true;
        if (!shot->direct)
        {
            shot->direction=h.direction; shot->end=h.point;
            if (IsRay(src.slot.id)) shot->laserVictim=target.ref;
            shot->direct=true;
        }
        // Multiple pellets can flush separate multi-damage transactions.
        // One accepted impact per shot and victim owns the enchantment.
        if ((row.serial==src.serial && row.ref==target.ref && row.credited) ||
            (shot->delayed && scene.arrivals[FinalIndex(src.actor,src.slot.slot)].Contains(src.serial,target.ref)))
        {
            h.direct=false;
            h.stackOnly=traced && !shot->delayed && src.slot.perShotOnly &&
                (src.slot.id==Cryo || src.slot.id==Acid);
            return weapon;
        }
        // These effects own their entire bonus through the beam or DOT and
        // detonation. Keep the accepted impact for Commit, including kills.
        if (IsRay(src.slot.id) || src.slot.id==Acid) return weapon;
        strength=Strength(src)*ImpactWeight(src.slot.id);
        auto& user=scene.people[src.actor];
        auto& hand=Hand(src);
        if (user.frenzyUntil>now) strength*=user.frenzyPower;
        switch (src.slot.id)
        {
        case Cryo:
            if (B(src) && m && (m->freeze>now || (m->frostUntil>now && m->frostSlow>0)))
            {
                if (h.head) strength*=1.f+cfg.cryo.b_critical;
                else h.brittleBonus=cfg.cryo.b_critical;
            }
            break;
        case Behead:
            if (src.piercing)
            {
                strength*=1.f+cfg.behead.a_critical;
                h.critical=true;
                shot->processed.set(target.ref.index);
            }
            break;
        case Pact: strength*=1.f+cfg.pact.damage[level]; break;
        case Fire:
            if (m && m->fire.until>now) strength*=1.f+cfg.fire.vs_burning[level];
            break;
        case Midas:
            if (A(src)) strength*=1.f+std::min(cfg.midas.a_cap, (actor.money/1000)*cfg.midas.a_per_thousand);
            break;
        case Pierce:
            if (!shot->processed.test(target.ref.index))
            {
                ++shot->passed;
                shot->processed.set(target.ref.index);
            }
            strength*=1.f+std::min(std::max(shot->passed-1,0),int(cfg.pierce.targets[level]))*cfg.pierce.increase[level];
            h.bypass=B(src) && !target.Ordinary() && cfg.pierce.b_bypass>0;
            break;
        case Execute:
            if (target.Ordinary())
            {
                h.gib=h.execute=target.Ratio()<cfg.execute.threshold[level];
                if (h.execute) h.bypass=true;
            }
            else if (target.Ratio()<cfg.execute.elite_threshold) strength*=1.f+cfg.execute.elite_damage[level];
            break;
        case Finale:
            if (InFinal(src))
            {
                strength*=1.f+cfg.finale.damage[level];
                h.gib=level>=3;
            }
            break;
        case Overclock:
        {
            // Begin handles pauses at launch. A delayed hit opens another
            // Shot without Begin and must use the slot's real fire clock.
            const int prior=hand.combo==target.ref && now-hand.shotAt<=cfg.overclock.timeout ?
                hand.stacks : 0;
            const int stacks=std::min(prior+(hand.focusSerial!=src.serial || hand.combo!=target.ref),
                int(cfg.overclock.stacks[level]));
            strength*=1.f+stacks*cfg.overclock.damage[level];
            break;
        }
        case Roulette:
        {
            const auto& r=cfg.roulette;
            h.jackpot=Probability(r.chance[level]);
            const float low=A(src) ? r.a_floor : r.floor[level];
            strength*=h.jackpot ? r.damage[level] : low+(r.ceiling[level]-low)*host::Random();
            if (h.jackpot && !target.Ordinary())
                h.cap=std::min(scene.policy.nukeCap,target.maximum*.5f);
            break;
        }
        }
    }
    if (m)
    {
        const float exposure=Vulnerability(*m);
        if (h.direct) strength*=exposure;
        else if (teamHit && !shot && exposure>1.f) strength=SharedStrength(*m)*(exposure-1.f);
    }
    float bonus=TargetDamage(target,strength);
    if (h.cap>0) bonus=std::min(bonus,h.cap);
    const float total=weapon+bonus;
    if (h.cap>0) { h.combined=total; h.component=bonus; }
    if (!std::isfinite(total)) return weapon;
    // Preserve the host's armor and critical stages. The late brittle
    // multiplier applies only to the independent component of this hit.
    if (h.brittleBonus>0) h.brittleBonus*=bonus/total;
    return total;
}
inline void Critical(HitPlan& hit,float& damage)
{
    if (!hit.direct || hit.head || hit.critical || !(hit.brittleBonus>0) || !(damage>0) ||
        !Matches(hit.src)) return;
    hit.critical=true;
    const float scaled=damage*(1.f+hit.brittleBonus);
    if (std::isfinite(scaled)) damage=scaled;
}
inline float Final(HitPlan& hit,float damage)
{
    if (!(damage>0)) return damage;
    if (hit.execute && hit.target.Ordinary()) return std::max(damage,hit.target.hp+1);
    if (!(hit.cap>0)) return damage;
    if (!hit.direct) return std::min(damage,hit.cap);
    // Host criticals can amplify the combined hit. Clip only the jackpot
    // share. Reward and health stages may both call Final on one hit.
    if (hit.combined>0 && hit.component>0 && damage>hit.combined)
    {
        const float projected=damage*(hit.component/hit.combined);
        if (projected>hit.cap)
        {
            damage-=projected-hit.cap;
            hit.combined=damage;
            hit.component=hit.cap;
        }
    }
    return damage;
}
inline void Commit(Shot* shot,const HitPlan& h,float amount,bool lethal)
{
    if (!(amount>0) || !h.target.ref || !Session(h.src.epoch)) return;
    auto& state=StateFor(h.target.ref);
    if (shot && h.direct)
    {
        auto& row=shot->contacts[h.target.ref.index];
        row.serial=h.src.serial; row.ref=h.target.ref; row.credited=true;
        if (shot->delayed)
            scene.arrivals[FinalIndex(h.src.actor,h.src.slot.slot)].Record(h.src.serial,h.target.ref);
    }
    if (lethal)
    {
        const bool premature=state.bomb.end>scene.now &&
            Rules().bomb.early[Lv(state.bomb.src)]>0 && Lv(state.bomb.src)>=2;
        state.death={h.src,h.direct,h.head,h.execute,h.gib || premature,h.charged,
            true,Reward(h.src,h.target)};
    }
    if (shot && h.direct && Matches(h.src)) HitEffects(*shot,h,amount,lethal);
    else if (h.stackOnly && Matches(h.src))
    {
        if (h.src.slot.id==Cryo && !lethal) Frost(h,Strength(h.src));
        else if (h.src.slot.id==Acid) Corrode(h.src,h.target,h.pellets);
    }
}
}
