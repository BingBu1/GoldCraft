// SPDX-License-Identifier: GPL-3.0-or-later
#include "../csol-human-kick-damage/world_fixture.hpp"
#include "../../native/csol/server/weapons/wpn_sfsniper.cpp"
#include "client.h"
#include "wire_sample.hpp"
#include <cstdlib>
namespace {
using namespace sfsniper_wire;
void Emit(sdk_test::Engine& e,CBasePlayer& p,std::ostream& out,unsigned phase,unsigned serial)
{
    Sample s{};s.phase=phase;s.serial=serial;
    if(!serial){auto* ed=p.edict();auto* item=p.m_pActiveItem;ItemInfo info{};
        std::cerr<<"owner="<<&p<<" ed="<<ed<<" private="<<ed->pvPrivateData<<" instance="<<CBasePlayer::Instance(ed)
            <<" active="<<item<<" primary="<<p.m_rgpPlayerItems[PRIMARY_WEAPON_SLOT]<<" ptr="<<(item?item->GetWeaponPtr():nullptr)
            <<" info="<<(item?item->CSPlayerItem()->GetItemInfo(&info):0)<<" id="<<info.iId<<'\n';}
    e.api.pfnUpdateClientData(p.edict(),1,&s.client);
    Require(GetWeaponData(p.edict(),s.weapons.data())==1,"actual GetWeaponData");
    if(s.client.m_iId!=181||s.weapons[0].m_iId!=181||s.weapons[0].iuser1!=181)std::cerr<<"packet cd="<<s.client.m_iId<<" wd="<<s.weapons[0].m_iId<<" iuser1="<<s.weapons[0].iuser1<<" rejected="<<CSOL_RulesRejected()<<" phase="<<phase<<'\n';
    Require(s.client.m_iId==181&&s.weapons[0].m_iId==181&&s.weapons[0].iuser1==181,"real active railgun packet");
    Write(out,s);
}
void Run()
{
    kick_world_test::WorldFixture world;
    auto& p=world.Player();auto* e=&world.e;
    auto* ed=sdk_test::Engine::Create(sdk_test::Engine::String(sf::Classname));
    auto* weapon=dynamic_cast<CSfsniper*>(CBaseEntity::Instance(ed));Require(weapon,"real railgun factory");auto& w=*weapon;w.CBasePlayerWeapon::Spawn();
    w.m_iId=181;w.m_pPlayer=&p;w.pev->owner=p.edict();w.m_iPrimaryAmmoType=1;
    p.m_pActiveItem=&w;p.m_rgpPlayerItems[PRIMARY_WEAPON_SLOT]=&w;
    g_pGameRules->m_bFreezePeriod=FALSE;
    g_engfuncs.pfnGetPhysicsInfoString=[](const edict_t*){return "";};
    g_engfuncs.pfnInfoKeyValue=[](char*,const char* key)->char*{return const_cast<char*>(std::strcmp(key,"csol_protocol")==0?"1":"");};
    const char* path=std::getenv("CSOL_SFSNIPER_WIRE_OUT");Require(path&&*path,"snapshot output path");
    std::ofstream out(path,std::ios::binary);Require(bool(out),"open snapshot stream");
    unsigned serial{};
    for(int fov:{90,35,15})for(int clip:{0,1,20})for(bool resume:{false,true}){
        w.m_iClip=clip;w.m_flNextPrimaryAttack=w.m_flNextSecondaryAttack=-.001f;w.m_flTimeWeaponIdle=5;
        p.pev->health=100;p.pev->deadflag=DEAD_NO;p.pev->flags=FL_CLIENT|FL_ONGROUND;
        p.pev->viewmodel=sdk_test::Engine::String(sf::ViewModel);p.pev->weaponanim=sf::DrawAnimation;
        p.pev->fov=float(fov);p.m_iFOV=fov;p.m_flNextAttack=0;p.m_bResumeZoom=resume;p.m_iLastZoom=35;
        p.m_bCanShoot=true;p.m_rgAmmo[w.m_iPrimaryAmmoType]=7;
        Emit(*e,p,out,0,serial++);Emit(*e,p,out,1,serial++);
        p.pev->health=0;p.pev->deadflag=DEAD_DEAD;Emit(*e,p,out,2,serial++);
        p.pev->health=100;p.pev->deadflag=DEAD_NO;++p.m_iNumSpawns;Emit(*e,p,out,3,serial++);
    }
    std::cout<<"{\"checks\":"<<serial<<",\"failures\":"<<0<<",\"snapshots\":"<<serial<<"}\n";
}
}
int main(){try{Run();return 0;}catch(const std::exception& ex){std::cerr<<ex.what()<<'\n';return 2;}}
