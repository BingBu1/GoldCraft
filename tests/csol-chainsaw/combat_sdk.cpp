// SPDX-License-Identifier: GPL-3.0-or-later
// Real scenario owner, original weapon methods, pooled monster damage/death.
#include "../csol-human-kick-damage/world_fixture.hpp"
#include "../../native/csol/server/scenario/monsters/scenario_monster_factory.h"
#include "../../native/csol/server/weapons/wpn_chainsaw.cpp"
#include "bot_observer.hpp"
namespace {
using namespace kick_world_test;
unsigned combatChecks{},combatFailures{};
void CheckCombat(bool v,const char* text){++combatChecks;if(!v){++combatFailures;std::cerr<<"FAIL "<<text<<'\n';}}
std::vector<edict_t*> sphere;
CCSOLScenarioMonster* traced{};
bool obstructed{};
void PlayerAnimation(IReGameHook_CBasePlayer_SetAnimation*,CBasePlayer*,PLAYER_ANIM){}
void Resources(std::map<std::string,std::string>& files)
{files["resource/item.csv"]+="518,chainsaw,chainsaw,Equipment,8,193\r\n";}
CCSOLScenarioMonster* Spawn(WorldFixture& f)
{
    std::vector<CCSOLScenarioMonster*> previous;
    for(std::size_t i=0;i<CCSOLMonsterPool::Capacity;++i)
        if(auto* m=f.session->Monsters().At(i);m&&f.session->Monsters().Borrowed(*m))previous.push_back(m);
    Require(f.runtime->gameplay->Factory().Spawn(TERRORIST,1,1,1)==CSOLMonsterSpawnResult::Spawned,"actual chainsaw target factory");
    for(std::size_t i=0;i<CCSOLMonsterPool::Capacity;++i)
        if(auto* m=f.session->Monsters().At(i);m&&f.session->Monsters().Borrowed(*m)&&
            std::find(previous.begin(),previous.end(),m)==previous.end())return m;
    throw std::runtime_error("new actual pooled target");
}
void ReuseCase()
{
    WorldFixture f(Resources);auto& e=f.e;auto& p=f.Player();
    p.pev->flags=FL_CLIENT|FL_ONGROUND;p.pev->origin={1000,1000,128};p.pev->view_ofs={};
    auto* ed=e.Reserve(e.nextEntity++,saw::Classname);
    auto* w=GetClassPtr<CCSPlayerWeapon>(reinterpret_cast<CChainsaw*>(&ed->v));
    w->m_iId=193;w->m_pPlayer=&p;w->pev->owner=p.edict();p.m_pActiveItem=w;
    p.m_rgpPlayerItems[PRIMARY_WEAPON_SLOT]=w;w->m_iClip=200;w->Precache();
    stopMessage=REG_USER_MSG(saw::StopMessage,1);
    Require(f.session->Weapons()->SetItemIdentity(*w,518),"actual source identity before slot reuse");
    auto* target=Spawn(f);traced=target;obstructed=false;
    const auto position=p.pev->origin+Vector(40,0,0);
    target->pev->origin=position;target->pev->absmin=position+target->pev->mins;target->pev->absmax=position+target->pev->maxs;
    target->pev->health=2000;target->pev->armorvalue=0;
    sphere={p.edict(),target->edict()};
    std::sort(sphere.begin(),sphere.end(),[](auto* a,auto* b){return Engine::Index(a)<Engine::Index(b);});
    g_engfuncs.pfnFindEntityInSphere=[](edict_t* previous,const float*,float)->edict_t*{
        const int index=previous?Engine::Index(previous):0;
        for(auto* candidate:sphere)if(Engine::Index(candidate)>index)return candidate;return nullptr;};
    g_engfuncs.pfnMakeVectors=[](const float*){gpGlobals->v_forward={1,0,0};gpGlobals->v_right={0,-1,0};gpGlobals->v_up={0,0,1};};
    e.onTrace=[](edict_t*,TraceResult& hit){hit.flFraction=.4f;hit.pHit=traced->edict();hit.vecEndPos=traced->pev->origin;hit.iHitgroup=0;};
    g_engfuncs.pfnCanSkipPlayer=[](const edict_t*){return 0;};
    g_engfuncs.pfnPlaybackEvent=[](int,const edict_t*,unsigned short,float,float*,float*,float,float,int,int,int,int){};
    const auto oldLease=f.session->Monsters().Lease(*target);const auto oldSerial=target->edict()->serialnumber;
    bool called{},reused{};
    e.onSound=[&](auto*,const char* name){
        if(called||std::strcmp(name,saw::Sounds[12]))return;called=true;
        Require(f.session->Monsters().Free(*target),"actual callback returns the old monster slot");
        for(std::size_t count=0;count<CCSOLMonsterPool::Capacity*2;++count){
            f.session->Map().SpawnPoints().Points().ResetMonsterQuotas();
            Require(f.runtime->gameplay->Factory().Spawn(TERRORIST,1,1,1)==CSOLMonsterSpawnResult::Spawned,
                "real factory reacquires slots during callback");
            if(f.session->Monsters().Lease(*target)!=oldLease){reused=true;break;}
            // Rotate the actual idle FIFO without exceeding category0 cap39.
            for(std::size_t slot=0;slot<CCSOLMonsterPool::Capacity;++slot)
                if(auto* current=f.session->Monsters().At(slot);current&&f.session->Monsters().Borrowed(*current))
                    Require(f.session->Monsters().Free(*current),"return intermediate real borrow");}
        Require(reused&&f.session->Monsters().Borrowed(*target),"same pooled instance has a new borrow lease");
        target->pev->origin=position;target->pev->absmin=position+target->pev->mins;target->pev->absmax=position+target->pev->maxs;
        target->pev->health=777;target->pev->velocity={7,8,9};
    };
    g_ReGameHookchains.m_CBasePlayer_SetAnimation.registerHook(PlayerAnimation,192);
    w->SecondaryAttack();e.onSound={};
    g_ReGameHookchains.m_CBasePlayer_SetAnimation.unregisterHook(PlayerAnimation);
    CheckCombat(called&&reused&&target->edict()->serialnumber==oldSerial,"real pool reuses same edict without serial change");
    CheckCombat(!CSOL_RulesRejected(),"callback pool return/reacquire keeps map playable");
    CheckCombat(target->pev->health==777&&target->pev->velocity==Vector(7,8,9),"old swing cannot damage or push replacement lease");
    const auto state=f.players->Find(EHANDLE(&p));
    CheckCombat(state&&state->ordinaryMonsterDamage==0&&state->monsterDamageHits==0,"replacement is not credited as the stale contact");
}
void Run()
{
    // Controlled type-field changes isolate the skill gate after real Spawn;
    // they do not claim the ordinary factory implements skill999 or1000 AI.
    for(int group=0;group<9;++group)
    {
        WorldFixture f(Resources);auto& e=f.e;auto& p=f.Player();
        p.pev->flags=FL_CLIENT|FL_ONGROUND;p.pev->view_ofs={};p.pev->origin={1000,1000,128};
        auto* ed=e.Reserve(e.nextEntity++,saw::Classname);
        auto* w=GetClassPtr<CCSPlayerWeapon>(reinterpret_cast<CChainsaw*>(&ed->v));
        w->m_iId=saw::Id;w->m_pPlayer=&p;w->pev->owner=p.edict();p.m_pActiveItem=w;
        p.m_rgpPlayerItems[PRIMARY_WEAPON_SLOT]=w;w->m_iClip=200;w->Precache();
        stopMessage=REG_USER_MSG(saw::StopMessage,1);
        Require(f.session->Weapons()->SetItemIdentity(*w,saw::ItemId),"real chainsaw item518 binding");
        ChainsawBotObserver bot;auto* previousBots=TheBots;TheBots=&bot;w->m_iClip=0;w->PrimaryAttack();TheBots=previousBots;w->m_iClip=200;
        CheckCombat(bot.calls==0,"real scenario mode returns before empty Bot dispatch");
        auto* target=Spawn(f);traced=target;
        target->pev->health=target->pev->max_health=2000;target->pev->armorvalue=0;target->pev->waterlevel=0;
        target->pev->origin=p.pev->origin+Vector(40,0,0);target->HostState().lastHitgroup=HITGROUP_GENERIC;
        target->pev->velocity={10,20,30};
        const bool primary=group<2,lethal=group==1||group==3;
        if(lethal)target->pev->health=25;
        auto* type=const_cast<csol::scenario::MonsterType*>(target->Type());const int originalSkill=type->skill;
        if(group==4)type->skill=999;if(group==5)type->skill=1000;
        if(group==6)target->pev->team=CT;
        if(group==7)target->pev->origin=p.pev->origin+Vector(-40,0,0);
        // GoldSrc relinks these absolute bounds when moving an entity. This
        // controlled SDK edge stores origin only, so supply the matching hull.
        target->pev->absmin=target->pev->origin+target->pev->mins;
        target->pev->absmax=target->pev->origin+target->pev->maxs;
        obstructed=group==8;
        sphere={p.edict(),target->edict()};
        std::sort(sphere.begin(),sphere.end(),[](auto* a,auto* b){return Engine::Index(a)<Engine::Index(b);});
        g_engfuncs.pfnFindEntityInSphere=[](edict_t* previous,const float*,float radius)->edict_t*{
            CheckCombat(radius==125.f,"actual secondary radius125");
            const int index=previous?Engine::Index(previous):0;
            for(auto* candidate:sphere)if(Engine::Index(candidate)>index)return candidate;
            return nullptr;};
        g_engfuncs.pfnMakeVectors=[](const float*){
            gpGlobals->v_forward={1,0,0};gpGlobals->v_right={0,-1,0};gpGlobals->v_up={0,0,1};};
        e.onTrace=[](edict_t*,TraceResult& hit){
            hit.flFraction=.4f;hit.pHit=obstructed?&Engine::self->edicts[0]:traced->edict();
            hit.vecEndPos=traced->pev->origin;hit.iHitgroup=HITGROUP_GENERIC;};
        g_engfuncs.pfnTraceHull=[](const float*,const float* end,int,int,edict_t*,TraceResult* out){
            *out={};out->flFraction=1;out->vecEndPos=Vector(end);};
        g_engfuncs.pfnCanSkipPlayer=[](const edict_t*){return 0;};
        g_engfuncs.pfnPlaybackEvent=[](int,const edict_t*,unsigned short,float,float*,float*,float,float,int,int,int,int){};
        g_ReGameHookchains.m_CBasePlayer_SetAnimation.registerHook(PlayerAnimation,192);
        if(primary){w->PrimaryAttack();w->PrimaryAttack();}else w->SecondaryAttack();
        CheckCombat(!CSOL_RulesRejected(),"real chainsaw hit/death preserves playable scenario rules");
        const float expected=lethal?0:(group>=6?2000:primary?1892:500);
        CheckCombat(target->pev->health==expected,"actual scenario damage/skill/team/visibility result");
        if(!lethal){
            const Vector expectedVelocity=primary||group>=5?Vector(10,20,30):Vector(510,20,210);
            CheckCombat(target->pev->velocity==expectedVelocity,"scenario knockback is additive and follows skill/team/visibility");}
        const auto state=f.players->Find(EHANDLE(&p));Require(bool(state),"actual chainsaw attacker state");
        CheckCombat(state->ordinaryMonsterDamage==(lethal?25:group>=6?0:primary?108:1500),
            "real player statistics clamp lethal overkill and retain source");
        if(lethal){
            CheckCombat(state->weaponKills.contains(saw::ItemId)&&state->weaponKills.at(saw::ItemId)==1,
                "actual item518 receives one kill after current/source callbacks");
            CheckCombat(!f.players->KillPositions().empty(),"native death reaches notification tail");}
        CheckCombat(w->m_iClip==(primary?199:200),"real secondary is fuel free; primary spends one after startup");
        type->skill=static_cast<std::int16_t>(originalSkill);
        g_ReGameHookchains.m_CBasePlayer_SetAnimation.unregisterHook(PlayerAnimation);
        std::cout<<"group="<<group<<" health="<<target->pev->health<<" rejected="<<CSOL_RulesRejected()<<'\n';
    }
}
}
int main(){try{Run();ReuseCase();std::cout<<"{\"checks\":"<<combatChecks<<",\"failures\":"<<combatFailures<<"}\n";return combatFailures?1:0;}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}}
