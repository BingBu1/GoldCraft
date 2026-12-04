// SPDX-License-Identifier: GPL-3.0-or-later
#include "weapon_module.hpp"
#include "weapon_inventory.hpp"
#include "../scenario/core/human_kick.hpp"
#include "mastery_prediction.hpp"
#include "../shared_random.hpp"
#include "../../weapons/janus1.hpp"
#include <event_api.h>
#include <event_args.h>
#include <pm_defs.h>
#include <algorithm>
#include <cstring>
#include <ostream>
namespace csol::client {namespace {
namespace j=csol::janus1;
int janusClip=-1,janusModel{},janusAnimation=-1,reticle{};bool janusPresented{},reticleSet{},janusEmptyReady=true;
std::uint64_t janusPredictions{},janusEvents{};
void ClearReticle(){if(reticleSet&&engine.pfnSetCrosshair)engine.pfnSetCrosshair(0,{},0,0,0);reticleSet=false;}
void Reticle(){if(!reticle&&engine.pfnSPR_Load)reticle=engine.pfnSPR_Load("sprites/scope_vip_grenade.spr");
 if(!reticleSet&&reticle&&engine.pfnSetCrosshair){engine.pfnSetCrosshair(reticle,{0,256,0,256},255,255,255);reticleSet=true;}}
void JanusEvent(event_args_t* args){
 if(!args||args->entindex<1||args->entindex>32||args->iparam1<0||args->iparam1>13||!engine.pEventAPI)return;
 auto* ev=engine.pEventAPI;const bool local=ev->EV_IsLocal&&ev->EV_IsLocal(args->entindex-1);
 if(local&&WeaponPresentationAllowed(j::Id)){
  if(auto* vm=engine.GetViewModel?engine.GetViewModel():nullptr)vm->curstate.effects|=EF_MUZZLEFLASH;
  ReconcileWeaponAnimation(j::Id,janusModel,args->iparam1,0,true);
 }
 // Audio is part of the explicitly approved producer adapter. The original
 // event itself only supplied local muzzle flash and the requested sequence.
 if(ev->EV_PlaySound)ev->EV_PlaySound(args->entindex,args->origin,CHAN_WEAPON,j::FireSounds[args->iparam1==8||args->iparam1==9],1,.8f,0,100);
 ++janusEvents;
}
void ResetJanus(){ClearReticle();janusClip=-1;janusModel=0;janusAnimation=-1;janusPresented=false;janusEmptyReady=true;}
void InitJanus(){if(engine.pfnHookEvent)engine.pfnHookEvent(j::Event,JanusEvent);ResetJanus();}
void ReceiveJanus(const WeaponCurrent& current){if(current.id!=j::Id||!current.state)ResetJanus();else{janusClip=-1;Reticle();}}
bool PredictJanus(local_state_t* from,local_state_t* to,usercmd_t* cmd,int run,double time,unsigned seed){
 const auto* def=FindWeaponDefinition(from->client.m_iId);
 if(from->client.m_iId!=j::Id||from->weapondata[ActiveWeaponSlot].m_iId!=j::Id||!def||def->name!=j::Classname){if(run)ResetJanus();return false;}
 ++janusPredictions;const auto source=from->client;auto w=from->weapondata[ActiveWeaponSlot];
 from->client.m_iId=0;downstream.HUD_PostRunCmd(from,to,cmd,run,time,seed);from->client.m_iId=to->client.m_iId=j::Id;
 to->client.viewmodel=source.viewmodel;to->client.weaponanim=source.weaponanim;to->client.m_flNextAttack=source.m_flNextAttack;
 to->client.iuser3=source.iuser3;to->client.fov=source.fov;std::copy_n(source.vuser4,3,to->client.vuser4);to->playerstate.oldbuttons=cmd->buttons;
 const bool alive=source.health>0&&!source.deadflag,predict=w.iuser1==j::Id&&(!engine.pfnGetCvarFloat||engine.pfnGetCvarFloat("cl_lw")!=0);
 j::Effects fx;bool fire{};
 if(alive&&predict&&source.m_flNextAttack<=0){
  j::State state{j::Mode(w.m_iWeaponState),w.m_iClip,0,w.fuser1,w.m_flNextPrimaryAttack,w.m_flNextSecondaryAttack,w.m_flTimeWeaponIdle,w.m_fInZoom};
  if(cmd->buttons&IN_ATTACK2){/* Original client SecondaryAttack is an empty leaf; await the server state. */}
  else if((cmd->buttons&IN_ATTACK)&&w.m_flNextPrimaryAttack<=0&&(source.iuser3&1)&&!(source.iuser3&2)){
   if(state.mode!=j::Mode::Crazy&&state.clip<=0){fx.empty=true;state.primary=.4f;}
   else{j::Fire(state,state.mode==j::Mode::Crazy?(ClientCRTRandom()%2?1:-1):1,fx);fire=true;
    state.primary=state.secondary=MasteryShotTime(w,state.primary);}
  }else if(!(cmd->buttons&(IN_ATTACK|IN_ATTACK2))&&state.idle<=0){state.idle=20.f;fx.animation=state.mode==j::Mode::Normal?0:state.mode==j::Mode::Crazy?6:11;}
  w.m_iClip=state.clip;w.m_flNextPrimaryAttack=state.primary;w.m_flNextSecondaryAttack=state.secondary;w.m_flTimeWeaponIdle=state.idle;
 }
 if(fx.animation>=0)to->client.weaponanim=fx.animation;
 if(run&&alive){janusModel=source.viewmodel;Reticle();
  if(fire){event_args_t args{};const auto* local=engine.GetLocalPlayer?engine.GetLocalPlayer():nullptr;if(local&&WeaponPresentationAllowed(j::Id)){
    args.entindex=local->index;args.iparam1=fx.playbackAnimation;args.ducking=(source.flags&FL_DUCKING)!=0;
    std::copy_n(to->client.origin,3,args.origin);std::copy_n(cmd->viewangles,3,args.angles);std::copy_n(to->client.velocity,3,args.velocity);JanusEvent(&args);}}
  else if(fx.animation>=0||!janusPresented||janusAnimation!=source.weaponanim)
   ReconcileWeaponAnimation(j::Id,source.viewmodel,to->client.weaponanim,0,fx.animation>=0);
  if(fx.empty&&janusEmptyReady){const auto* local=engine.GetLocalPlayer?engine.GetLocalPlayer():nullptr;
   if(local&&engine.pEventAPI&&engine.pEventAPI->EV_PlaySound)engine.pEventAPI->EV_PlaySound(local->index,to->client.origin,CHAN_WEAPON,"weapons/dryfire_pistol.wav",.8f,.8f,0,100);
   janusEmptyReady=false;}
  if(!(cmd->buttons&IN_ATTACK))janusEmptyReady=true;janusPresented=true;janusAnimation=source.weaponanim;
 }else if(run)ResetJanus();
 const float dt=cmd->msec/1000.f;w.m_flNextPrimaryAttack=std::max(-.001f,w.m_flNextPrimaryAttack-dt);
 w.m_flNextSecondaryAttack=std::max(-.001f,w.m_flNextSecondaryAttack-dt);w.m_flTimeWeaponIdle=std::max(-.001f,w.m_flTimeWeaponIdle-dt);
 w.fuser1=std::max(0.f,w.fuser1-dt);to->client.m_flNextAttack=std::max(-.001f,to->client.m_flNextAttack-dt);
 to->weapondata[ActiveWeaponSlot]=w;if(run&&predict)janusClip=w.m_iClip;return true;
}
void JanusDiagnostic(std::ostream& out){out<<",\"janus1\":{\"predictions\":"<<janusPredictions<<",\"events\":"<<janusEvents<<'}';}
constexpr int JanusIds[]{j::Id};
constinit const WeaponModule JanusModule{.ids=JanusIds,.order=84,.initialize=InitJanus,.reset=ResetJanus,
 // VidInit also runs before FastDL mounts the map. Acquire the native sprite on first equip.
 .videoInit=+[]{reticle=0;ResetJanus();},
 .nativeWeaponChanged=+[](int id){if(id!=j::Id)ResetJanus();},.receive=ReceiveJanus,.predict=PredictJanus,.diagnostics=JanusDiagnostic,
 .ammoKind=hud_style::AmmoKind::Total,.ammoSprite="sprites/csol/640hud7.spr",.ammoRect={192,216,124,148},
 .ammoColor={114,197,255},.dynamicCrosshair=false,.predictedClip=+[]{return janusClip;}};
const WeaponModuleRegistration JanusRegistration{JanusModule};
}}
