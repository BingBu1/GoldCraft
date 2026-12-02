// SPDX-License-Identifier: GPL-3.0-or-later
// Actual ready scenario, ordinary knife slot delivery and rollback hooks.
#include "../csol-human-kick-damage/world_fixture.hpp"
#include "../../native/csol/server/weapons/wpn_balrog9.cpp"
#include "../../native/csol/server/weapons/melee_purchase.h"
#include "../../native/csol/server/weapons/wpn_melee.h"
#include "../../native/csol/server/weapons/knife_selection.h"
#include <fstream>
namespace {
using namespace kick_world_test;
unsigned purchaseChecks{},purchaseFailures{},deployCalls{};bool rejectDeploy{};
void AssertPurchase(bool value,const char* text){++purchaseChecks;if(!value){++purchaseFailures;std::cerr<<"FAIL "<<text<<'\n';}}
BOOL Deployment(IReGameHook_CBasePlayerWeapon_DefaultDeploy* chain,CBasePlayerWeapon* weapon,char* view,char* player,int sequence,char* extension,int skip)
{++deployCalls;return rejectDeploy?FALSE:chain->callNext(weapon,view,player,sequence,extension,skip);}
void Resources(std::map<std::string,std::string>& files)
{
 files["resource/item.csv"]+="504,balrog9,balrog9,Equipment,11,4017\r\n689,balrog9b,balrog9b,Equipment,11,4029\r\n";
}
CBasePlayerWeapon* Held(CBasePlayer& player){return dynamic_cast<CBasePlayerWeapon*>(player.m_rgpPlayerItems[KNIFE_SLOT]);}
void Run()
{
 WorldFixture f(Resources);auto& e=f.e;auto& p=f.Player();
 p.pev->flags=FL_CLIENT|FL_ONGROUND;p.m_iAccount=16000;p.m_iAutoWepSwitch=1;
 g_engfuncs.pfnInfoKeyValue=[](char*,const char* name)->char*{return const_cast<char*>(!std::strcmp(name,"csol_protocol")?"1":"");};
 g_engfuncs.pfnCanSkipPlayer=[](const edict_t*){return 0;};
 g_engfuncs.pfnGetModelPtr=[](edict_t*)->void*{return nullptr;};
 CSOL_InitWeapons();e.Set("csol_weapons","1");CSOL_ResetWeaponRegistry();CSOL_PrecacheWeapons();
 UTIL_PrecacheOtherWeapon("weapon_knife");
 Require(CSOL_WeaponsReady()&&CSOL_Balrog9Ready(1020)&&CSOL_Balrog9Ready(1021),"actual general and B9 weapon resource readiness");
 Require(CSOL_ScenarioCanBuy(),"actual ready scenario allows current buy phase");
 g_ReGameHookchains.m_CBasePlayerWeapon_DefaultDeploy.registerHook(Deployment,192);
 Require(CSOL_DeliverMeleeWeapon(p,1020),"actual B9 first delivery");
 auto* base=Held(p);Require(base&&base->m_iId==1020,"base blade acquired in native knife slot");
 AssertPurchase(p.m_pActiveItem==base&&CSOL_Balrog9DeploymentComplete(*base),"first blade deploys through actual native ownership");
 auto* b=dynamic_cast<CBalrog9*>(base);Require(b!=nullptr,"exact compiled blade type");b->State({3,17,2,true});
 b->m_flNextPrimaryAttack=.4f;b->m_flNextSecondaryAttack=.5f;b->m_flTimeWeaponIdle=.6f;
 const auto entity=EHANDLE(base);const auto beforeDeploy=deployCalls;
 Require(CSOL_DeliverMeleeWeapon(p,1020),"same blade reselects via actual metadata tail");
 AssertPurchase(entity.Get<CBaseEntity>()==Held(p)&&deployCalls==beforeDeploy&&b->State().phase==3&&b->State().ordinal==17,"same blade retains exact in-flight charge, entity and deploy count");
 AssertPurchase(b->m_flNextPrimaryAttack==.4f&&b->m_flNextSecondaryAttack==.5f&&b->m_flTimeWeaponIdle==.6f,"same blade selection does not restart attack clocks");
 rejectDeploy=true;AssertPurchase(!CSOL_DeliverMeleeWeapon(p,1021),"new blade refused Deploy rejects the transaction");rejectDeploy=false;
 AssertPurchase(Held(p)==base&&p.m_pActiveItem==base&&entity.Get<CBaseEntity>()==base&&b->State().phase==3&&b->State().ordinal==17,"failed replacement restores exact original blade and charge");
 Require(CSOL_DeliverMeleeWeapon(p,1021),"base-to-blue delivery commits");
 auto* blue=Held(p);AssertPurchase(blue&&blue->m_iId==1021&&!blue->m_pNext&&CSOL_Balrog9ItemId(*blue)==689&&p.m_pActiveItem==blue,"blue blade owns its original item689 and sole native knife slot");
 Require(CSOL_DeliverMeleeWeapon(p,29),"default native knife can replace B9");
 AssertPurchase(Held(p)&&Held(p)->m_iId==29&&CSOL_MeleeSelectionItem(*Held(p))==161,"native knife remains independent default item161");
 Require(CSOL_DeliverMeleeWeapon(p,1020),"native-to-base delivery commits again");
 AssertPurchase(Held(p)&&Held(p)->m_iId==1020&&!Held(p)->m_pNext&&p.m_iAccount==16000&&!CSOL_RulesRejected(),"delivery preserves balance and playable map with one exact blade");
 g_ReGameHookchains.m_CBasePlayerWeapon_DefaultDeploy.unregisterHook(Deployment);
}
}
int main(){try{Run();std::cout<<"{\"checks\":"<<purchaseChecks<<",\"failures\":"<<purchaseFailures<<"}\n";return purchaseFailures?1:0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}}
