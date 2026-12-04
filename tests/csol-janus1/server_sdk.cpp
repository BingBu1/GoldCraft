// SPDX-License-Identifier: GPL-3.0-or-later
#include "../csol-scenario-rules-session/sdk_engine.hpp"
#include "../../native/csol/server/weapons/wpn_janus1.cpp"
namespace jf {
using sdk_test::Engine;
unsigned checks{},failures{},events{},rng{};int animation=-1;bool cancelAnim{},cancelEvent{};
CBasePlayer* player{};
void Check(bool v,const char* label){++checks;if(!v){++failures;std::cerr<<"FAIL "<<label<<'\n';}}
BOOL Deploy(IReGameHook_CBasePlayerWeapon_DefaultDeploy*,CBasePlayerWeapon*,char* v,char* p,int a,char* pose,int){Check(!std::strcmp(v,j::ViewModel)&&!std::strcmp(p,j::PlayerModel)&&a==1&&!std::strcmp(pose,"onehanded"),"original deploy fields");return TRUE;}
void Animate(IReGameHook_CBasePlayer_SetAnimation*,CBasePlayer*,PLAYER_ANIM a){Check(a==PLAYER_RELOAD||a==PLAYER_ATTACK1,"original player sequence");}
void Run(Engine& e){
 e.Prepare("0");g_pGameRules=InstallGameRules();Check(g_pGameRules&&!CSOL_RulesRejected(),"native rules");
 auto* pe=e.Reserve(1,"player");player=GetClassPtr<CCSPlayer>(reinterpret_cast<CBasePlayer*>(&pe->v));
 auto& p=*player;p.pev->flags=FL_CLIENT|FL_ONGROUND;p.pev->health=100;p.pev->deadflag=DEAD_NO;p.m_iNumSpawns=1;
 p.m_iTeam=CT;p.m_iJoiningState=JOINED;p.has_disconnected=false;p.m_bCanShoot=true;p.pev->view_ofs={0,0,28};p.pev->velocity={10,20,0};
 auto* we=e.Reserve(48,j::Classname);auto* w=GetClassPtr<CCSPlayerWeapon>(reinterpret_cast<CJanus1*>(&we->v));
 w->m_pPlayer=&p;w->pev->owner=pe;w->m_iId=j::Id;p.m_pActiveItem=w;p.m_rgpPlayerItems[PISTOL_SLOT]=w;w->m_iClip=5;w->m_iPrimaryAmmoType=1;
 g_engfuncs.pfnMessageBegin=[](int,int,const float*,edict_t*){animation=-1;};
 g_engfuncs.pfnWriteByte=[](int a){if(animation<0)animation=a;};g_engfuncs.pfnWriteShort=[](int){};g_engfuncs.pfnWriteCoord=[](float){};
 g_engfuncs.pfnMessageEnd=[](){if(cancelAnim)player->m_pActiveItem=nullptr;};
 g_engfuncs.pfnCanSkipPlayer=[](const edict_t*){return 0;};
 g_engfuncs.pfnMakeVectors=[](const float*){gpGlobals->v_forward={1,0,0};gpGlobals->v_right={0,1,0};gpGlobals->v_up={0,0,1};};
 g_engfuncs.pfnPlaybackEvent=[](int f,const edict_t*,unsigned short,float,float*,float*,float,float,int a,int,int,int){Check(f==FEV_NOTHOST&&a>=2&&a<=13,"original event payload");++events;if(cancelEvent)player->m_pActiveItem=nullptr;};
 g_engfuncs.pfnRandomLong=[](int,int){++rng;return 1;};g_engfuncs.pfnRandomFloat=[](float a,float b){return (a+b)*.5f;};
 g_engfuncs.pfnVecToAngles=[](const float*,float* v){v[0]=v[1]=v[2]=0;};
 e.onTrace=[](edict_t*,TraceResult&){};
 g_ReGameHookchains.m_CBasePlayerWeapon_DefaultDeploy.registerHook(Deploy,192);g_ReGameHookchains.m_CBasePlayer_SetAnimation.registerHook(Animate,192);
 w->Precache();Check(e.models.at("sprites/fexplo.spr")==blastModel&&e.models.at("sprites/eexplo.spr")==secondBlastModel,"original explosion sprite registration");ItemInfo info{};Check(w->GetItemInfo(&info)&&info.iId==228&&info.iMaxClip==5&&info.iMaxAmmo1==5&&info.iSlot==1&&info.iPosition==1&&info.iWeight==5,"original metadata");
 Check(CSOL_RegisterItemInfo(info),"register actual extended identity");janusPrecached=true;
 CBasePlayerWeapon foreign;foreign.pev=w->pev;foreign.m_iId=j::Id;Check(!CSOL_IsJanus1(foreign)&&CSOL_IsJanus1(*w),"exact instance identity");
 Check(CSOL_Skull3CallWeapon(w)==w,"native callback guard");
 Check(w->Deploy()&&w->DeploymentComplete()&&p.m_flNextAttack==.75f&&w->m_flTimeWeaponIdle==1.5f,"original deploy clocks");
 w->m_flNextPrimaryAttack=0;w->PrimaryAttack();
 Check(w->m_iClip==4&&w->m_flNextPrimaryAttack==2.83f&&events==1&&rng==0&&animation==2,"normal shot state and RNG ordering");
 Check(p.m_iWeaponVolume==600&&p.m_iExtraSoundTypes==32&&p.m_iWeaponFlash==512,"original fire sound/flash state");
 CJanus1Rocket* rocket{};for(int i=49;i<e.nextEntity;++i)if(auto* r=dynamic_cast<CJanus1Rocket*>(CBaseEntity::Instance(e.At(i))))rocket=r;
 Check(rocket&&rocket->pev->movetype==MOVETYPE_BOUNCE&&rocket->pev->solid==SOLID_BBOX&&rocket->pev->gravity==.5f,"native parabolic physics and touch");
 if(rocket){Check(rocket->pev->origin==Vector(16,0,28)&&rocket->pev->velocity==Vector(510,20,0)&&rocket->pev->mins==g_vecZero&&rocket->pev->maxs==g_vecZero,"approved producer position and velocity");
  p.m_pActiveItem=nullptr;rocket->Ignite();Check(rocket->pev->nextthink>gpGlobals->time&&!(rocket->pev->flags&FL_KILLME),"switch retains in-flight rocket");p.m_pActiveItem=w;
 }
 for(int n=0;n<5;++n)w->CountHit();w->m_flTimeWeaponIdle=0;w->WeaponIdle();Check(w->Read().mode==j::Mode::Signal&&w->Read().counter==0&&animation==11,"five hits signal");
 w->SecondaryAttack();Check(w->Read().mode==j::Mode::Crazy&&w->Read().special==255&&animation==5&&w->m_flNextPrimaryAttack==2.03f,"original secondary activation");
 std::srand(17);const int expectedCrazy=std::rand()%2?8:9;std::srand(17);
 w->m_iClip=0;w->m_flNextPrimaryAttack=0;w->PrimaryAttack();Check(w->m_iClip==0&&w->m_flNextPrimaryAttack==.33f&&rng==0&&animation==expectedCrazy&&events==2,"crazy infinite fast fire");
 auto s=w->Read();gpGlobals->time=s.deadline+.01f;w->m_flNextPrimaryAttack=0;w->PrimaryAttack();Check(w->Read().mode==j::Mode::Normal&&w->m_flNextPrimaryAttack==1.7f&&animation==10&&events==2&&rng==0,"strict crazy expiration");
 p.m_pActiveItem=w;w->m_iClip=1;w->m_flNextPrimaryAttack=0;cancelEvent=true;w->PrimaryAttack();cancelEvent=false;Check(!p.m_pActiveItem&&w->m_iClip==0&&w->m_flNextPrimaryAttack==0,"event switch prevents later clock writes");
 p.m_pActiveItem=w;w->m_iClip=1;w->m_flNextPrimaryAttack=0;cancelAnim=true;auto before=events;w->PrimaryAttack();cancelAnim=false;Check(!p.m_pActiveItem&&events==before,"animation switch stops old frame");
 p.m_pActiveItem=w;w->Holster();Check(w->Read().mode==j::Mode::Normal&&!w->DeploymentComplete(),"holster resets weapon not projectiles");
 g_ReGameHookchains.m_CBasePlayerWeapon_DefaultDeploy.unregisterHook(Deploy);g_ReGameHookchains.m_CBasePlayer_SetAnimation.unregisterHook(Animate);
}
}
int main(){try{auto e=std::make_unique<sdk_test::Engine>();jf::Run(*e);std::cout<<"{\"checks\":"<<jf::checks<<",\"failures\":"<<jf::failures<<"}\n";return jf::failures?1:0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}}
