// SPDX-License-Identifier: GPL-3.0-or-later
// Real scenario session, pooled target and production railbeam damage path.
#include "../csol-human-kick-damage/world_fixture.hpp"
#include "../../native/csol/server/scenario/monsters/scenario_monster_factory.h"
#include "../../native/csol/server/weapons/wpn_sfsniper.cpp"
namespace {
using namespace kick_world_test;
unsigned combatChecks{},combatFailures{},rays{},events{};
void Check(bool v,const char* text){++combatChecks;if(!v){++combatFailures;std::cerr<<"FAIL "<<text<<'\n';}}
void Resources(std::map<std::string,std::string>& files)
{files["resource/item.csv"]+="495,sfsniper,sfsniper,Equipment,4,181\r\n";}
void Animation(IReGameHook_CBasePlayer_SetAnimation*,CBasePlayer*,PLAYER_ANIM){}
void Run()
{
 for(bool lethal:{false,true}) {
    WorldFixture f(Resources);auto& p=f.Player();auto& e=f.e;
    p.pev->flags=FL_CLIENT|FL_ONGROUND;p.pev->origin={1000,1000,128};p.pev->view_ofs={};
    p.m_iFOV=90;p.pev->fov=90;
    auto* ed=e.Reserve(e.nextEntity++,sf::Classname);
    auto* w=GetClassPtr<CCSPlayerWeapon>(reinterpret_cast<CSfsniper*>(&ed->v));
    w->m_iId=sf::Id;w->m_pPlayer=&p;w->pev->owner=p.edict();p.m_pActiveItem=w;
    p.m_rgpPlayerItems[PRIMARY_WEAPON_SLOT]=w;w->m_iClip=20;w->Precache();
    ItemInfo info{};w->GetItemInfo(&info);Require(CSOL_RegisterItemInfo(info),"actual railbeam registration");
    Require(f.session->Weapons()->SetItemIdentity(*w,sf::ItemId),"actual item495 binding");
    Require(f.runtime->gameplay->Factory().Spawn(TERRORIST,1,1,1)==CSOLMonsterSpawnResult::Spawned,"actual target factory");
    CCSOLScenarioMonster* target{};
    for(std::size_t i=0;i<CCSOLMonsterPool::Capacity;++i)
        if(auto* m=f.session->Monsters().At(i);m&&f.session->Monsters().Borrowed(*m)){target=m;break;}
    Require(target!=nullptr,"actual pooled target");
    target->pev->origin=p.pev->origin+Vector(40,0,0);
    target->pev->absmin=target->pev->origin+target->pev->mins;target->pev->absmax=target->pev->origin+target->pev->maxs;
    target->pev->health=target->pev->max_health=lethal?100:5000;
    target->pev->armorvalue=0;target->pev->waterlevel=0;target->pev->velocity={10,20,30};
    target->HostState().lastHitgroup=HITGROUP_GENERIC;
    bool hit{};
    e.onTrace=[&](edict_t* skip,TraceResult& tr){
        if(skip==p.edict()&&!hit){hit=true;++rays;tr.flFraction=40.f/8192;tr.pHit=target->edict();
            tr.vecEndPos=target->pev->origin;tr.iHitgroup=HITGROUP_GENERIC;}
        else tr.flFraction=1;};
    g_engfuncs.pfnMakeVectors=[](const float*){gpGlobals->v_forward={1,0,0};gpGlobals->v_right={0,-1,0};gpGlobals->v_up={0,0,1};};
    g_engfuncs.pfnCanSkipPlayer=[](const edict_t*){return 0;};
    g_engfuncs.pfnPlaybackEvent=[](int,const edict_t*,unsigned short,float,float*,float*,float,float,int a,int b,int,int){++events;Check(a==b,"original event repeats pitch");};
    g_ReGameHookchains.m_CBasePlayer_SetAnimation.registerHook(Animation,192);
    w->m_flNextPrimaryAttack=0;w->PrimaryAttack();
    g_ReGameHookchains.m_CBasePlayer_SetAnimation.unregisterHook(Animation);
    Check(hit&&!CSOL_RulesRejected(),"actual railbeam hit/death leaves map playable");
    Check(target->pev->health==(lethal?0:3300),"actual scenario damage1700 and clamped lethal");
    if(!lethal)Check(target->pev->velocity==Vector(10,20,30),"false original ordinary knockback predicate");
    const auto state=f.players->Find(EHANDLE(&p));Require(bool(state),"actual attacker state");
    Check(state->ordinaryMonsterDamage==(lethal?100:1700),"source attribution and lethal overkill statistics");
    if(lethal){Check(state->weaponKills.contains(sf::ItemId)&&state->weaponKills.at(sf::ItemId)==1,"actual item495 kill credit");
        Check(!f.players->KillPositions().empty(),"death reaches original notification tail");}
    Check(w->m_iClip==19,"one railbeam shot spends one chamber round");
 }
 Check(rays==2&&events==2,"one trace hit and event per original shot");
}
}
int main(){try{Run();std::cout<<"{\"checks\":"<<combatChecks<<",\"failures\":"<<combatFailures<<"}\n";return combatFailures?1:0;}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}}
