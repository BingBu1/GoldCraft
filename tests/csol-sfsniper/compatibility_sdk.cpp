// SPDX-License-Identifier: GPL-3.0-or-later
#define main SfsniperStandaloneMain
#include "server_sdk.cpp"
#undef main
#include "../../native/csol/server/weapons/wpn_chainsaw.h"
namespace {
void Compatible(sdk_test::Engine& e)
{
 using namespace sfsniper_fixture;
 auto& player=*owner;auto* rail=player.m_pActiveItem;target=nullptr;g_pGameRules->m_bFreezePeriod=FALSE;player.m_bCanShoot=true;player.CSPlayer()->m_bCanShootOverride=true;
 g_engfuncs.pfnTraceTexture=[](edict_t*,const float*,const float*)->const char*{return nullptr;};
 g_engfuncs.pfnTraceHull=[](const float*,const float* end,int,int,edict_t*,TraceResult* hit){*hit={};hit->flFraction=1;hit->vecEndPos=Vector(end);};
 g_engfuncs.pfnFindEntityInSphere=[](edict_t*,const float*,float)->edict_t*{return nullptr;};
 g_engfuncs.pfnPlaybackEvent=[](int,const edict_t*,unsigned short,float,float*,float*,float,float,int,int,int,int){++sfsniper_fixture::shots;};
 const auto bind=[&](const char* name,int id){
  auto* ed=sdk_test::Engine::Create(sdk_test::Engine::String(name));
  auto* w=dynamic_cast<CBasePlayerWeapon*>(CBaseEntity::Instance(ed));sdk_test::Require(w,"actual compatibility weapon factory");
  w->m_iId=id;w->CBasePlayerWeapon::Spawn();ItemInfo info{};w->GetItemInfo(&info);
  if(id<32)CBasePlayerItem::m_ItemInfoArray[id]=info;else CSOL_RegisterItemInfo(info);w->m_pPlayer=&player;w->pev->owner=player.edict();
  player.m_pActiveItem=w;player.m_rgpPlayerItems[PRIMARY_WEAPON_SLOT]=w;w->m_iPrimaryAmmoType=1;
  w->m_iClip=30;w->m_flNextPrimaryAttack=w->m_flNextSecondaryAttack=0;w->m_flTimeWeaponIdle=99;
  player.m_rgAmmo[1]=90;player.m_flNextAttack=0;player.m_bResumeZoom=false;player.m_iFOV=90;player.pev->fov=90;return w;
 };
 auto* native=bind("weapon_m4a1",WEAPON_M4A1);Check(!CSOL_IsSfsniper(*native)&&!CSOL_Skull3CallWeapon(native),"ordinary M4 retains native empty guard");
 const auto before=shots;player.pev->button=IN_ATTACK;native->ItemPostFrame();
 if(native->m_iClip!=29||shots!=before+1)std::cerr<<"M4 clip="<<native->m_iClip<<" events="<<shots-before<<" active="<<(player.m_pActiveItem==native)<<'\n';
 Check(native->m_iClip==29&&player.m_pActiveItem==native&&shots==before+1,"ordinary primary fires after railgun precache and holster");
 auto* balrog=bind("weapon_balrog3",195);Check(!CSOL_IsSfsniper(*balrog)&&CSOL_Skull3CallWeapon(balrog)==balrog,"Balrog keeps its own guarded identity");
 player.pev->button=IN_ATTACK2;balrog->ItemPostFrame();Check(player.m_iFOV==65&&!(player.pev->button&IN_ATTACK2),"Balrog secondary still commits original zoom");
 player.m_pActiveItem=rail;player.m_rgpPlayerItems[PRIMARY_WEAPON_SLOT]=rail;player.pev->button=0;
 Check(CSOL_IsSfsniper(*static_cast<CBasePlayerWeapon*>(rail)),"switch back preserves exact railgun instance");
 auto* saw=bind("weapon_chainsaw",193);Check(CSOL_IsChainsaw(*saw)&&!CSOL_IsSfsniper(*saw)&&CSOL_Skull3CallWeapon(saw)==saw,"chainsaw identity and guard coexist");
 ItemInfo info{};saw->GetItemInfo(&info);CSOL_RegisterItemInfo(info);saw->Precache();
 saw->m_iClip=10;player.pev->button=IN_ATTACK;saw->ItemPostFrame();
 Check(saw->m_iClip==10&&player.m_pActiveItem==saw,"chainsaw startup retains fuel after railgun and stock switching");
 player.m_pActiveItem=rail;player.m_rgpPlayerItems[PRIMARY_WEAPON_SLOT]=rail;
 Check(CSOL_Skull3CallWeapon(static_cast<CBasePlayerWeapon*>(rail))==rail,"railgun guard survives mixed inventory use");
}
}
int main(){try{auto engine=std::make_unique<sdk_test::Engine>();sfsniper_fixture::Run(*engine);Compatible(*engine);
 std::cout<<"{\"checks\":"<<sfsniper_fixture::checks<<",\"failures\":"<<sfsniper_fixture::failures<<"}\n";return sfsniper_fixture::failures?1:0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 2;}}
