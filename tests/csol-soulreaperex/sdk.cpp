// SPDX-License-Identifier: GPL-3.0-or-later
// Link to the server's actual x86 SDK objects. Only the clock, collision
// world, model sequence lookup and engine transport are controlled here.
#define main RebuyFixtureMain
#include "../csol-rebuy/sdk.cpp"
#undef main
#include "../../native/csol/server/weapons/wpn_soulreaperex.h"
#include "../../native/csol/server/weapons/primary_purchase.h"
#include "../../native/csol/weapons/soulreaperex_resources.hpp"
#include "../../native/csol/server/scenario/monsters/scenario_monster_factory.h"
#include "../../native/csol/scenario/monsters/monster_sequences.hpp"
#include "../../native/csol/server/characters.h"
#include "../../native/csol/server/scenario/monsters/scenario_elite_services.h"

namespace rebuy_test
{
namespace s = csol::soul;
namespace
{
struct MonsterModel
{
    studiohdr_t header{};
    std::array<mstudioseqdesc_t, csol::scenario::MonsterSequenceCount> animations{};
    MonsterModel()
    {
        header.length=sizeof(*this);
        header.numseq=int(animations.size());
        header.seqindex=static_cast<int>(reinterpret_cast<char*>(animations.data())-reinterpret_cast<char*>(this));
        const auto names=csol::scenario::MonsterSequenceNames();
        for (std::size_t i=0;i<names.size();++i)
        {
            auto& seq=animations[i];
            std::snprintf(seq.label,sizeof(seq.label),"%s",names[i].data());
            seq.fps=30; seq.numframes=43; seq.flags=STUDIO_LOOPING;
        }
    }
};
struct Battle
{
    Fixture& f;
    CBasePlayer& player;
    CBasePlayerWeapon& gun;
    static inline MonsterModel monsterModel;
    static inline Battle* current;
    static inline decltype(g_engfuncs.pfnWriteByte) writeByte;
    static inline decltype(g_engfuncs.pfnWriteShort) writeShort;
    std::vector<std::uint8_t> bytes;
    int message;
    Battle(Fixture& fixture,CBasePlayerWeapon& actual)
        :f(fixture),player(*fixture.player),gun(actual),message(f.engine.messages.at(s::Message))
    {
        current=this;
        g_engfuncs.pfnGetModelPtr=[](edict_t* e)->void*
        { return (e->v.flags&FL_CLIENT) ? nullptr : &monsterModel; };
        g_engfuncs.pfnTraceHull=[](const float*,const float* end,int,int,edict_t*,TraceResult* tr)
        { *tr={}; tr->flFraction=1; tr->vecEndPos=Vector(end); };
        g_engfuncs.pfnTraceTexture=[](edict_t*,const float*,const float*)->const char* {return "CONCRETE";};
        writeByte=g_engfuncs.pfnWriteByte;
        writeShort=g_engfuncs.pfnWriteShort;
        g_engfuncs.pfnWriteByte=[](int value){
            if (current && current->f.message==current->message) current->bytes.push_back(std::uint8_t(value));
            writeByte(value);
        };
        g_engfuncs.pfnWriteShort=[](int value){
            if (current && current->f.message==current->message)
            {
                current->bytes.push_back(std::uint8_t(value));
                current->bytes.push_back(std::uint8_t(static_cast<unsigned>(value)>>8));
            }
            writeShort(value);
        };
        g_pGameRules->m_bFreezePeriod=FALSE;
        player.m_bCanShoot=true;
        player.pev->origin=g_vecZero;
        player.pev->view_ofs=Vector(0,0,28);
        player.pev->v_angle=g_vecZero;
        player.pev->punchangle=g_vecZero;
        player.pev->flags|=FL_ONGROUND;
        auto rt=f.runtime;
        Require(rt->gameplay->BeginRound(0,gpGlobals->time,0,*rt->waveEvents),"begin actual scenario round");
        csol::scenario::ConfigError error;
        Require(rt->eliteManager && rt->eliteManager->ResetRound(gpGlobals->time,
                CCSOLScenarioEliteManager::OriginalSpawnInterval,error),"real elite round reset");
        Require(rt->eliteServices && rt->eliteServices->BeginRound(gpGlobals->time,error),"actual elite services begin");
        rt->ctCounts={1,1,true};
        player.pev->flags|=FL_FAKECLIENT;
        Require(CSOL_EnsureScenarioBotCharacter(&player,rt->session->Map().EntityAccess()),"character class selected");
        player.pev->flags&=~FL_FAKECLIENT;
        player.pev->modelindex=Engine::Model("models/player/fixture/fixture.mdl");
        f.Profile();
        if (!rt->players->Prepare(player)) throw std::runtime_error("prepare: "+rt->players->Error().message);
        player.m_bCanShoot=true;
    }
    ~Battle()
    {
        current=nullptr;
        g_engfuncs.pfnWriteByte=writeByte;
        g_engfuncs.pfnWriteShort=writeShort;
    }
    int Count(s::Event what,int flags=-1) const
    {
        Require(bytes.size()%s::EventBytes==0,"whole 16-byte messages");
        int n=0;
        for (std::size_t p=0;p<bytes.size();p+=s::EventBytes)
        {
            Require(bytes[p]==player.entindex() && bytes[p+2]<=s::MaxJade && bytes[p+3]<=s::AllowedFlags(static_cast<s::Event>(bytes[p+1])),
                    "authoritative owner, jade and flags");
            n+=bytes[p+1]==int(what) && (flags<0 || bytes[p+3]==flags);
        }
        return n;
    }
    s::State ReadGun() const
    {
        weapon_data_t wire{};
        CSOL_PackBeamWeapon(&gun,&wire);
        return s::Read(wire);
    }
    void Input(int buttons)
    {
        player.m_afButtonPressed=(player.pev->button^buttons)&buttons;
        player.pev->button=buttons;
        player.ItemPostFrame();
    }
    void Tick(float dt)
    {
        // PlayerPostThink applies the normal GoldSrc timers before the tail.
        auto& g=f.engine.globals;
        g.time+=dt; g.frametime=dt;
        gun.m_flNextPrimaryAttack=std::max(-1.f,gun.m_flNextPrimaryAttack-dt);
        gun.m_flNextSecondaryAttack=std::max(-.001f,gun.m_flNextSecondaryAttack-dt);
        gun.m_flTimeWeaponIdle=std::max(-.001f,gun.m_flTimeWeaponIdle-dt);
        player.m_flNextAttack=std::max(-.001f,player.m_flNextAttack-dt);
        Require(CSOL_ScenarioPlayerPostThink(player),"actual player tail executes after inventory timers");
    }
    void Wait(int milliseconds)
    {
        while (milliseconds>0)
        {
            const auto step=std::min(milliseconds,10);
            Tick(step*.001f);
            milliseconds-=step;
        }
    }
    CCSOLScenarioMonster& Spawn()
    {
        auto& spawn=f.runtime->gameplay->Factory();
        const auto origin=player.pev->origin;
        player.pev->origin=Vector(1024,1024,128);
        const auto result=spawn.Spawn(TERRORIST,1,1,1);
        player.pev->origin=origin;
        if (result!=CSOLMonsterSpawnResult::Spawned) std::cerr<<"spawn error "<<spawn.Error().message<<'\n';
        Require(result==CSOLMonsterSpawnResult::Spawned,"ordinary factory creates a live monster");
        auto& pool=f.runtime->session->Monsters();
        for (std::size_t i=0;i<CCSOLMonsterPool::CombatCapacity;++i)
        {
            auto* target=pool.At(i);
            if (!target || !pool.Borrowed(*target) || !target->Behavior()) continue;
            auto& v=*target->pev;
            Require(v.deadflag==DEAD_NO && v.takedamage!=DAMAGE_NO,"monster can take damage");
            v.origin=Vector(100,0,16);
            v.absmin=v.origin+v.mins;
            v.absmax=v.origin+v.maxs;
            v.armorvalue=0; v.health=v.max_health=1000000;
            return *target;
        }
        throw std::runtime_error("missing live monster");
    }
};
void Switching(Battle& b)
{
    auto& p=b.player;
    auto& w=b.gun;
    auto* pistol=b.f.Own("weapon_usp",PISTOL_SLOT,WEAPON_USP);
    pistol->m_iClip=12;
    b.f.Ammo(*pistol)=52;
    const auto close=[](float x,float y){return std::abs(x-y)<.002f;};
    b.Wait(101);
    Check(b.ReadGun().energy==0 && !b.ReadGun().jade,"new purchase has no free charge");
    for (int i=0;i<9;++i) {b.Input(IN_ATTACK); b.Wait(190);}
    Check(b.ReadGun().clip==71 && b.ReadGun().jade==9 && b.Count(s::Event::Fire)==9,
          "actual nine A shots create one jade");
    b.Input(IN_ATTACK2);
    Check(b.Count(s::Event::Launch,0)==1 && b.ReadGun().jade==0 &&
          close(b.ReadGun().primary,.2f) && close(b.ReadGun().secondary,.6f),
          "manual B consumes the orb and uses distinct locks");
    b.Wait(400);
    b.Input(IN_ATTACK2);
    Check(b.Count(s::Event::Launch)==1,"no second launch without jade");
    b.Wait(12000);
    b.Input(IN_ATTACK);
    b.Wait(70);
    auto v=b.ReadGun();
    Require(v.energy>=30 && v.primary>0,"energy ready within A recovery");
    b.Input(IN_ATTACK|IN_ATTACK2);
    Check(b.ReadGun().striking && b.ReadGun().energy==v.energy-20 && b.ReadGun().clip==v.clip &&
        b.Count(s::Event::Activate)==1 && b.Count(s::Event::Strike,1)==1,"overlap starts C during A");
    b.Wait(90);
    const auto cast=b.ReadGun();
    Require(p.SwitchWeapon(pistol) && p.m_pActiveItem==pistol,"switch to real USP");
    b.Wait(230);
    const auto away=b.ReadGun();
    Check(!away.striking && away.energy==cast.energy+2 && away.clip==cast.clip &&
          close(away.primary,.83f) && close(away.secondary,.83f),"unequip ends drain and preserves strike lock");
    Require(p.SwitchWeapon(&w) && p.m_pActiveItem==&w,"switch back to the same weapon");
    Check(close(p.m_flNextAttack,.1f) && close(b.ReadGun().primary,.83f) && b.Count(s::Event::Holster)==1 &&
          b.Count(s::Event::Draw)==1,"draw and remaining weapon cooldown stay independent");
    b.Wait(110);
    b.Input(IN_ATTACK);
    Check(w.m_iClip==cast.clip,"cannot fire through a surviving C lock");
    b.Wait(730);
    b.Input(IN_ATTACK);
    Check(w.m_iClip==cast.clip-1 && b.Count(s::Event::Fire)==11,"fires once when both deadlines pass");
    b.Wait(200);
    b.Input(IN_RELOAD);
    Check(w.m_fInReload && close(p.m_flNextAttack,2),"real reload starts");
    b.Wait(2010);
    b.Input(0);
    Check(!w.m_fInReload && w.m_iClip==80 && CSOL_AmmoCount(p,w.m_iPrimaryAmmoType)==200,
          "reload keeps scenario reserve and energy separate");
    b.Wait(12000);
    b.Input(IN_ATTACK2);
    b.Wait(15);
    b.Input(IN_ATTACK2|IN_ATTACK);
    Check(b.ReadGun().striking && b.Count(s::Event::Activate)==2,"right first then left starts C without jade");
    b.Wait(1160);
    b.Input(IN_ATTACK);
    Check(b.Count(s::Event::Strike,0)==1 && b.Count(s::Event::Activate)==2,"continued C is not a second ring");
    b.Wait(6000);
    Check(!b.ReadGun().striking && b.Count(s::Event::State)>0,"energy exhaustion returns to normal fire");
}
void Combat(Battle& b)
{
    auto& m=b.Spawn();
    auto& p=b.player;
    b.Wait(101);
    const float original=m.pev->health;
    b.Input(IN_ATTACK);
    Require(m.pev->health<original,"forward A cone commits damage through the monster service");
    std::cout<<"fan="<<original-m.pev->health<<'\n';
    const float after=m.pev->health;
    b.Wait(190);
    p.pev->v_angle.y=180;
    b.Input(IN_ATTACK);
    Check(m.pev->health==after,"a target behind the cone is not hit");
    p.pev->v_angle.y=0;
    b.Wait(190);
    for (int i=0;i<7;++i) {b.Input(IN_ATTACK); b.Wait(190);}
    Check(b.Count(s::Event::Launch,1)==1 && !b.ReadGun().jade && b.Count(s::Event::Explode)==1,
          "automatic orb tracks, consumes and explodes once on a nearby target");
    Check(m.HostState().soulControl.Active(),"explosion gives ordinary monsters a timed impulse");
    b.Wait(10000);
    const float beforeCast=m.pev->health;
    b.Input(IN_ATTACK|IN_ATTACK2);
    const float struck=m.pev->health;
    Check(b.Count(s::Event::Activate)==1 && b.Count(s::Event::Strike)==1 && m.pev->gravity==2 &&
          struck<beforeCast,"ring and beam actually affect the monster");
    b.Wait(6000);
    Require(!b.ReadGun().striking,"strike drained before charge test");
    for (int i=0;i<12;++i) { b.Input(IN_ATTACK); b.Wait(190); }
    Check(!CSOL_SoulGuardBlocks(p,p.pev->health),"twenty hits before cooldown are insufficient");
    b.Wait(43000);
    Check(b.Count(s::Event::ShieldReady)==1,"ready shield produces one notification");
    const float health=p.pev->health, before=m.pev->health;
    Check(!CSOL_SoulGuardBlocks(p,health-1) && CSOL_SoulGuardBlocks(p,health),"only a lethal hit triggers protection");
    Check(b.Count(s::Event::Protect)==1 && m.pev->health<before,"counter commits damage against nearby monsters");
    Check(CSOL_SoulGuardBlocks(p,1),"follow-up damage blocked");
    b.Wait(2010);
    Check(!CSOL_SoulGuardBlocks(p,health) && b.Count(s::Event::Protect)==1,"protection expires once");
    CSOL_ResetBeamGuard(&p);
    Check(!b.ReadGun().energy && !b.ReadGun().jade && !b.ReadGun().striking,
          "life reset clears owned ability state");
}
void Boss(Battle& b)
{
    // A controlled receiver verifies the actual pool, weapon filtering, trace,
    // inflictor and per-cast dispatch. Boss armor/AI are checked in game.
    struct Receiver final : CCSOLMonsterBehavior
    {
        std::vector<float> hits;
        void Think(CCSOLScenarioMonster&) override {}
        void Killed(CCSOLScenarioMonster&,entvars_t*,int) override {}
        BOOL TakeDamage(CCSOLScenarioMonster& m, entvars_t* weapon, entvars_t* who, float damage, int bits) override
        {
            Require(weapon==Battle::current->gun.pev && who==Battle::current->player.pev && bits==DMG_GENERIC,
                    "the original owner and weapon reach TakeDamage");
            hits.push_back(damage);
            m.pev->health-=damage;
            s::OnHit(Battle::current->player,m,&Battle::current->gun);
            return TRUE;
        }
    };
    static csol::scenario::MonsterType boss;
    boss.id=30200; boss.skill=1002; boss.priority=2; boss.propensity=2;
    csol::scenario::SpawnPoints points;
    auto& pool=b.f.runtime->session->Monsters();
    auto* m=pool.Acquire(boss,1,points);
    Require(m && m->InstallBehavior(std::make_unique<Receiver>()),"install a measured boss dispatch target");
    auto& hits=static_cast<Receiver*>(m->Behavior())->hits;
    auto& v=*m->pev;
    v.takedamage=DAMAGE_YES; v.gravity=1; v.health=1000000; v.mins=v.maxs=g_vecZero;
    v.origin=Vector(100,0,28);
    b.Wait(38000);
    const float start=v.health;
    b.Input(IN_ATTACK|IN_ATTACK2);
    Check(hits==std::vector<float>{s::RingDamage,s::StrikeDamage} &&
          v.health==start-s::RingDamage-s::StrikeDamage, "large boss receives the ring and first ray");
    const auto cast=[&]{b.Wait(1160);b.Input(IN_ATTACK);};
    cast();
    Check(hits.size()==3 && hits.back()==s::StrikeDamage && v.health==start-s::RingDamage-2*s::StrikeDamage,
          "continuation has one distinct impact and no second ring");
    v.takedamage=DAMAGE_NO;cast();
    v.takedamage=DAMAGE_YES;v.team=CT;cast();
    v.team=TERRORIST;
    b.f.engine.onTrace=[](edict_t*,TraceResult& tr){if(tr.vecEndPos.x<150) tr.flFraction=.3f;};
    cast();
    Check(b.Count(s::Event::Strike)==5 && hits.size()==3 && !m->HostState().soulControl.Active() && v.gravity==1,
          "invulnerability, team and brush occlusion are respected and bosses stay immune to control");
    std::cout<<"bossDispatch="<<hits.size()<<" delta="<<start-v.health<<std::endl;
}
void Stage(Battle& b)
{
    auto& p=b.player;
    auto& rt=*b.f.runtime;
    b.Wait(22000);
    for (int i=0;i<9;++i) {b.Input(IN_ATTACK); b.Wait(190);}
    b.Input(IN_ATTACK|IN_ATTACK2);
    b.Wait(210);
    const auto prior=b.ReadGun();
    Require(prior.energy>30 && prior.jade==9 && prior.striking,"carry a partially spent active charge");
    const auto generation=rt.session->Map().RoundGeneration();
    Require(rt.gameplay->BeginRound(0,gpGlobals->time,20,*rt.waveEvents) &&
            rt.session->Map().RoundGeneration()==generation+1,"advance the real round owner");
    // ScenarioRestartRound zeros spawns before RoundRespawn. Native Spawn
    // resets the guard before incrementing the spawn count.
    const int priorDraws=b.Count(s::Event::Draw);
    p.m_bNotKilled=true;
    p.m_iNumSpawns=0;
    CSOL_ResetBeamGuard(&p);
    ++p.m_iNumSpawns;
    s::OnPostThink(p,.01f,generation+1);
    const auto carried=b.ReadGun();
    std::cout<<"stageEnergy="<<prior.energy<<"->"<<carried.energy<<std::endl;
    Check(carried.energy==prior.energy && CSOL_AmmoCount(p,b.gun.m_iSecondaryAmmoType)==prior.energy &&
          !carried.striking && !carried.jade && carried.strikeLock<=0,
          "only stored special energy crosses the spawn, mirrored to secondary ammo");
    s::OnPostThink(p,.67f,generation+1);
    Check(b.ReadGun().energy==prior.energy+2,"normal regeneration resumes after the transition");
    Check(b.Count(s::Event::Draw)==priorDraws+1 && b.Count(s::Event::Activate)==1,
          "survivor clears remote orbs and C once without activating again");
    CSOL_ResetBeamGuard(&p);
    Check(!b.ReadGun().energy,"ordinary life change cannot inherit a stage charge");
}
void Rollback(Battle& b)
{
    auto& p=b.player;
    auto& f=b.f;
    auto& w=b.gun;
    b.Wait(11000);
    for (int i=0;i<10;++i) { b.Input(IN_ATTACK); b.Wait(190); }
    b.Input(IN_ATTACK2);
    b.Wait(1005);
    b.Input(IN_ATTACK|IN_ATTACK2);
    const auto before=b.ReadGun();
    const auto saved=p.m_rebuyStruct;
    const int removed=f.removes;
    const int debits=Charges(f);
    const EHANDLE old(&w);
    Require(before.striking && before.clip==70 && before.jade==1 && before.primary>1.f &&
            b.Count(s::Event::Launch)==1,"real strike with a manual orb in flight");
    // A normal shop rifle uses the shared displacement transaction.
    // K3 uses its own acquisition-only grant and would not test this path.
    Require(CSOL_CanDeliverScenarioStockGun(p,WEAPON_M4A1),"M4A1 ready for a normal stock purchase");
    const int deploys=f.deploys;
    const int adds=f.adds;
    f.rejectDeployId=WEAPON_M4A1;
    const bool delivered=CSOL_DeliverScenarioStockGun(p,WEAPON_M4A1);
    f.rejectDeployId=0;
    Require(!delivered && f.removes>removed && f.deploys>deploys && f.adds>adds,"reject M4A1 deployment after the old weapon left the inventory");
    Require(old.Get<CBaseEntity>()==&w && p.m_pActiveItem==&w && p.m_rgpPlayerItems[PRIMARY_WEAPON_SLOT]==&w &&
            w.pev->owner==p.edict() && w.pev->aiment==p.edict(),"the original primary is reattached");
    const auto after=b.ReadGun();
    Check(after.clip==before.clip && after.energy==before.energy && after.jade==before.jade &&
          after.striking && after.primary==before.primary && after.secondary==before.secondary &&
          after.strikeLock==before.strikeLock && after.tick==before.tick,"rollback restores ammo, jade and all running deadlines");
    Check(Equal(saved,p.m_rebuyStruct) && Charges(f)==debits,"restore does not alter replay or billing");
    b.Wait(20);
    Check(b.Count(s::Event::Draw,s::DrawStrike)==1 && b.Count(s::Event::Activate)==1 &&
          b.Count(s::Event::Strike)==1,"rollback corrects the presentation without a second strike");
    f.engine.onTrace=[](edict_t*,TraceResult& tr) {tr.flFraction=.5f; tr.vecPlaneNormal=Vector(0,0,1);};
    b.Wait(20);
    Check(b.Count(s::Event::Explode)==1,"the original flight survives rollback exactly once");
    f.engine.onTrace=[](edict_t*,TraceResult&){};
    b.Wait(120);
    Check(b.ReadGun().energy<after.energy && b.ReadGun().striking,"restored drain resumes");
    Check(CSOL_DeliverScenarioStockGun(p,WEAPON_M4A1) && p.m_pActiveItem &&
        p.m_pActiveItem->m_iId==WEAPON_M4A1 && !CSOL_HasWeapon(&p,s::Id),
        "normal deployment after a rejected swap replaces the restored gun");
    const auto recovered = b.ReadGun().energy;
    b.Wait(100);
    Check(b.ReadGun().energy==recovered && b.Count(s::Event::Explode)==1,
          "dropped gun cannot keep firing under the old owner");
}
void Impact(Battle& b)
{
    auto& m=b.Spawn();
    auto& f=b.f;
    b.Wait(120);
    const auto health=m.pev->health;
    // A wall between the eye and the monster blocks the fan. Keep the
    // host's independent long bullet clear of all mocked entities.
    f.engine.onTrace=[](edict_t*,TraceResult& tr) {if (tr.vecEndPos.x<150) tr.flFraction=.5f;};
    b.Input(IN_ATTACK);
    Check(m.pev->health==health,"a concealed target gets no fan damage");
    b.Wait(190);
    bool traced{};
    f.engine.onTrace=[&](edict_t* skip,TraceResult& tr)
    {
        if (traced || skip!=b.player.edict() || tr.vecEndPos.x<8100) return;
        traced=true;
        tr.pHit=m.edict();
        tr.flFraction=100.f/8192.f;
        tr.vecEndPos=Vector(100,0,28);
        tr.iHitgroup=HITGROUP_CHEST;
    };
    b.Input(IN_ATTACK);
    const float damage=health-m.pev->health;
    std::cout<<"total="<<damage<<" traced="<<int(traced)<<'\n';
    Check(traced && damage>s::FanDamage && (m.HostState().soulContributors & 1u),
          "a direct chest hit and fan both commit, with one contributor");
    b.Wait(190);
    f.engine.onTrace=[](edict_t*,TraceResult&){};
    m.pev->health=5;
    const auto energy=b.ReadGun().energy;
    b.Input(IN_ATTACK);
    Check(m.pev->deadflag==DEAD_DEAD && b.ReadGun().energy==energy+1,
          "actual scenario kill awards one point, never double-counted as an assist");
}
void Assist(Battle& b)
{
    auto& m=b.Spawn();
    b.Wait(110);
    b.Input(IN_ATTACK);
    Require((m.HostState().soulContributors&1u)!=0,"the damage service recorded this contributor");
    auto* pistol=b.f.Own("weapon_usp",PISTOL_SLOT,WEAPON_USP);
    pistol->m_iClip=12;
    b.f.Ammo(*pistol)=52;
    Require(b.player.SwitchWeapon(pistol),"hold a secondary when the teammate earns the kill");
    auto* ed=b.f.engine.Reserve(2,"player");
    auto* ally=GetClassPtr<CCSPlayer>(reinterpret_cast<CBasePlayer*>(&ed->v));
    ed->v.flags=FL_CLIENT; ed->v.health=100; ed->v.deadflag=DEAD_NO;
    ally->m_iTeam=CT; ally->m_iNumSpawns=1; ally->has_disconnected=false;
    const auto energy=b.ReadGun().energy;
    Require(s::OnKill,"actual weapon reward observer");
    // Only the teammate's kill notification is controlled in this case.
    s::OnKill(*ally,m,WEAPON_USP);
    Check(b.ReadGun().energy==energy+1 && m.HostState().soulContributors==0,
          "a validated contributor receives a single assist while the primary is holstered");
    s::OnKill(*ally,m,WEAPON_USP);
    Check(b.ReadGun().energy==energy+1,"a duplicate assist notification cannot pay twice");
    Require(b.player.SwitchWeapon(&b.gun),"return after assist");
    b.Wait(230);
    b.Input(IN_ATTACK);
    Require(m.HostState().soulContributors&1u,"new hit recorded");
    CSOL_ResetBeamGuard(&b.player);
    s::OnKill(*ally,m,WEAPON_USP);
    Check(b.ReadGun().energy==0,"a new life cannot collect a previous life's assist");
}
void Run(const std::filesystem::path& resources, const std::string& group)
{
    const int difficulty=group=="low" ? 3 : 4;
    Fixture f(resources,false,false,difficulty,false,true,{},{},g_vecZero,true);
    auto& p=*f.player;
    Require(CSOL_SoulReady() && CSOL_CanDeliverScenarioWeapon(&p,s::Id),"692 cold resources and delivery ready");
    const auto* item=Find(s::Id);
    Require(item && item->itemGrade==6 && item->scenarioGrade==6 && item->extendedPrice==6100,"legendary shop entry");
    OwnedKnife(f);
    p.m_iAccount=6099;
    f.debits.clear();
    f.Buy(101,s::Id);
    Check(f.Last().result==(difficulty==3?Result::Unavailable:Result::Insufficient) &&
          p.m_iAccount==6099 && Charges(f)==0,"locked or unaffordable purchase leaves balance untouched");
    p.m_iAccount=6100;
    f.Buy(102,s::Id);
    if (difficulty==3)
    {
        Check(f.Last().result==Result::Unavailable && p.m_iAccount==6100 && Charges(f)==0,
             "legendary weapon locked at difficulty three");
        return;
    }
    auto* gun=dynamic_cast<CBasePlayerWeapon*>(p.m_rgpPlayerItems[PRIMARY_WEAPON_SLOT]);
    Require(gun && f.Last().result==Result::Success && CSOL_IsSoul(*gun),"the purchase creates the real equipped primary");
    Check(p.m_iAccount==0 && Charges(f)==1 && p.m_rebuyStruct.m_primaryWeapon==s::Id &&
          gun->m_iClip==80 && gun->m_iPrimaryAmmoType!=gun->m_iSecondaryAmmoType,
          "one debit for 80 rounds and two distinct ammo pools");
    if (p.m_pActiveItem!=gun) Require(p.SwitchWeapon(gun),"equip purchased weapon");
    if (group=="rebuy")
    {
        p.m_iAccount=6100;
        p.pev->armorvalue=CSOL_PlayerArmorCapacity(&p);
        p.m_iKevlar=ARMOR_KEVLAR;
        gun->m_iClip=73; gun->m_flNextPrimaryAttack=.74f;
        f.Replay();
        Check(p.m_iAccount==6100 && Charges(f)==1 && p.m_rgpPlayerItems[PRIMARY_WEAPON_SLOT]==gun &&
              gun->m_iClip==73 && gun->m_flNextPrimaryAttack==.74f,
              "F2 keeps the gun and never bills an infinite reserve");
        f.Buy(103,s::Id);
        Check(f.Last().result==Result::Failed && p.m_iAccount==6100 && Charges(f)==1,"duplicate blocked");
        return;
    }
    Battle b(f,*gun);
    if (group=="boss") Boss(b);
    else if (group=="stage") Stage(b);
    else if (group=="switch") Switching(b);
    else if (group=="combat") Combat(b);
    else if (group=="rollback") Rollback(b);
    else if (group=="impact") Impact(b);
    else if (group=="assist") Assist(b);
    else throw std::runtime_error("unknown group");
}
}
}
int main(int argc,char** argv)
{
    try
    {
        sdk_test::Require(argc==3,"explicit group and resource inputs");
        const auto resources=std::filesystem::absolute(argv[2]);
        const std::string group(argv[1]);
        rebuy_test::PreparePurchaseSettings(std::filesystem::absolute(argv[0]).parent_path()/(group+"-game"),false,false,group);
        rebuy_test::Run(resources,group);
    }
    catch (const std::exception& e) {sdk_test::Check(false,e.what());}
    std::cout<<"behaviorChecks="<<rebuy_test::behaviorChecks<<" checks="<<sdk_test::checks
             <<" failures="<<sdk_test::failures<<'\n';
    return sdk_test::failures?1:0;
}
