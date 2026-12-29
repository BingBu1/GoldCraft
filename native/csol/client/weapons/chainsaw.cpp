// SPDX-License-Identifier: GPL-3.0-or-later
#include "weapon_module.hpp"
#include "weapon_inventory.hpp"
#include "mastery_prediction.hpp"
#include "original_gun_effects.hpp"
#include "../scenario/core/human_kick.hpp"
#include "../shared_random.hpp"
#include "../../weapons/chainsaw.hpp"
#include "../../weapons/balrog_prediction.hpp"
#include <event_api.h>
#include <event_args.h>
#include <pm_defs.h>
#include <algorithm>
#include <cmath>
#include <ostream>

namespace csol::client {
namespace {
namespace saw=csol::chainsaw;
int clip=-1,reserve=-1,modelId{},previousSequence=-1;
bool presented{},crosshairShot{};
std::uint64_t predictions{},events{},stops{},rejected{};
void StopLoops()
{
    auto* ev=engine.pEventAPI;
    const auto* local=engine.GetLocalPlayer?engine.GetLocalPlayer():nullptr;
    if(!ev||!ev->EV_StopSound||!local)return;
    // Original client0255F820 explicitly uses channel zero for both.
    ev->EV_StopSound(local->index,CHAN_AUTO,saw::Sounds[0]);
    ev->EV_StopSound(local->index,CHAN_AUTO,saw::Sounds[4]);
    ++stops;
}
int StopMessage(const char*,int bytes,void* data)
{
    if(bytes!=1||!data||*static_cast<const unsigned char*>(data)!=saw::StopVersion)
    {++rejected;return 1;}
    StopLoops();return 1;
}
void FireEvent(event_args_t* args)
{
    auto* ev=engine.pEventAPI;
    if(!args||!ev||!ev->EV_IsLocal||args->entindex<1||args->entindex>32)return;
    for(int i=0;i<3;++i)
        if(!std::isfinite(args->origin[i])||!std::isfinite(args->angles[i])||!std::isfinite(args->velocity[i]))
        {++rejected;return;}
    ++events;
    const bool local=ev->EV_IsLocal(args->entindex-1)!=0;
    if(!local) {
        if(!ev->EV_PlaySound||!engine.pfnRandomLong)return;
        const int pitch=94+engine.pfnRandomLong(0,15);
        const char* sound=args->bparam1==1?saw::Sounds[12]:args->bparam2?saw::Sounds[4]:saw::Sounds[3];
        ev->EV_PlaySound(args->entindex,args->origin,CHAN_WEAPON,sound,1,.4f,0,pitch);
        if(args->bparam1!=1&&!args->bparam2)return; // Original remote startup returns before the trace.
    }
    // Local sounds are model5004 events, not a second copy here. The shared
    // wrapper owns only the original type41 smoke/short impact trace.
    if(PlayChainsawTrace(args))crosshairShot=true;
}
void Reset()
{
    if(presented)StopLoops();
    clip=reserve=-1;modelId=0;previousSequence=-1;
    presented=crosshairShot=false;
}
void Initialize()
{
    if(engine.pfnHookEvent)engine.pfnHookEvent(saw::Event,FireEvent);
    if(engine.pfnHookUserMsg)engine.pfnHookUserMsg(saw::StopMessage,StopMessage);
    Reset();
}
void Receive(const WeaponCurrent& current)
{
    clip=reserve=-1;
    if(current.id!=saw::Id||!current.state)Reset();
}
bool Predict(local_state_t* from,local_state_t* to,usercmd_t* cmd,
    int runFunctions,double time,unsigned seed)
{
    const auto* definition=FindWeaponDefinition(from->client.m_iId);
    if(from->client.m_iId!=saw::Id||from->weapondata[ActiveWeaponSlot].m_iId!=saw::Id||
        !definition||definition->name!=saw::Classname) {
        if(runFunctions)Reset();return false;
    }
    ++predictions;
    const auto source=from->client;
    auto weapon=from->weapondata[ActiveWeaponSlot];
    const auto shots=balrog::UnpackCount({weapon.fuser2,weapon.fuser3});
    const auto decay=balrog::UnpackAccuracy({weapon.m_flPumpTime,weapon.m_fNextAimBonus});
    saw::State state{weapon.m_iClip,weapon.m_iWeaponState&3,shots.value_or(0),
        (weapon.m_iWeaponState&4)!=0,weapon.m_flNextPrimaryAttack,
        weapon.m_flNextSecondaryAttack,weapon.m_flTimeWeaponIdle};
    float decrease=decay.value_or(0.f);
    from->client.m_iId=0;
    downstream.HUD_PostRunCmd(from,to,cmd,runFunctions,time,seed);
    from->client.m_iId=to->client.m_iId=saw::Id;
    to->client.viewmodel=source.viewmodel;to->client.weaponanim=source.weaponanim;
    to->client.m_flNextAttack=source.m_flNextAttack;to->client.iuser3=source.iuser3;
    to->client.fov=source.fov;std::copy_n(source.vuser4,3,to->client.vuser4);
    to->playerstate.oldbuttons=cmd->buttons;
    const PredictedMagazine magazine{to->client.vuser4[1], enchantPrediction.FreeReload(weapon.m_iId)};
    const bool alive=source.health>0&&!source.deadflag;
    const bool prediction=shots&&decay&&weapon.iuser1==saw::PredictionTag&&
        (!engine.pfnGetCvarFloat||engine.pfnGetCvarFloat("cl_lw")!=0);
    saw::Effects effect;
    bool recoil{};
    const auto reload=[&] {
        const int ammunition=magazine.free ? saw::Clip : int(to->client.vuser4[1]);
        if(ammunition<=0||state.clip>=saw::Clip)return;
        weapon.m_fInReload=1;
        to->client.m_flNextAttack=MasteryReloadTime(weapon,saw::ReloadTime);
        effect=saw::Reload(state,0,ammunition,true);
        effect.animation=6; // Native DefaultReload owns this model sequence.
        // Original chainsaw Reload overrides idle with its exact 3s value;
        // the existing mastery base callback owns actual transfer time.
    };
    if(prediction&&alive&&source.m_flNextAttack<=0) {
        if(weapon.m_fInReload) {
            magazine.Load(state.clip, saw::Clip);
            weapon.m_fInReload=0;
        }
        const bool canShoot=(source.iuser3&1)&&!(source.iuser3&2);
        if((cmd->buttons&IN_ATTACK2)&&state.secondary<=0) {
            effect=saw::Secondary(state,0,saw::SwingBit(seed));
        } else if((cmd->buttons&IN_ATTACK)&&state.primary<=0&&canShoot) {
            const float previousPrimary=state.primary;
            effect=saw::Primary(state,0,0,false);
            recoil=(effect.flags&saw::PrimaryTrace)!=0;
            if(recoil&&state.primary>0&&state.primary!=previousPrimary) {
                const float deadline=state.primary;
                state.primary=MasteryShotTime(weapon,deadline);
                if(state.secondary==deadline)state.secondary=state.primary;
            }
        } else if((cmd->buttons&IN_RELOAD)&&!weapon.m_fInReload&&state.primary<0)reload();
        else if(!(cmd->buttons&(IN_ATTACK|IN_ATTACK2))) {
            // Native ReGameDLL ItemPostFrame owns this inherited shot-count
            // decay. Carry its precise remaining clock in the two non-time
            // wire fields already used by the other compiled gun modules.
            if(state.delayFire){state.delayFire=false;state.shots=std::min(state.shots,15);decrease=.4f;}
            if(state.shots>0&&decrease<0){decrease=.0225f;--state.shots;}
            if(!state.clip&&magazine.Available()&&state.primary<0)reload();
            else effect=saw::Idle(state,0);
        }
    }
    if(effect.animation>=0)to->client.weaponanim=effect.animation;
    if(runFunctions&&alive) {
        if(effect.flags&saw::StopLoops)StopLoops();
        const int sequence=to->client.weaponanim;
        if(sequence>=0&&sequence<12&&(effect.animation>=0||!presented||modelId!=source.viewmodel||
            (!prediction&&source.weaponanim!=previousSequence))) {
            const auto* vm=engine.GetViewModel?engine.GetViewModel():nullptr;
            ReconcileWeaponAnimation(saw::Id,source.viewmodel,sequence,vm?vm->curstate.body:0,effect.animation>=0);
        }
        presented=true;modelId=source.viewmodel;previousSequence=source.weaponanim;
        if(effect.event1>=0&&WeaponPresentationAllowed(saw::Id))
            if(const auto* local=engine.GetLocalPlayer?engine.GetLocalPlayer():nullptr) {
                event_args_t args{};args.entindex=local->index;args.ducking=(source.flags&FL_DUCKING)!=0;
                std::copy_n(to->client.origin,3,args.origin);std::copy_n(cmd->viewangles,3,args.angles);
                std::copy_n(to->client.velocity,3,args.velocity);
                args.iparam1=int(source.punchangle[0]*100);args.iparam2=int(source.punchangle[1]*100);
                args.bparam1=effect.event1;args.bparam2=effect.event2;FireEvent(&args);
            }
    } else if(runFunctions)presented=false;
    if(recoil) {
        const float speed2=source.velocity[0]*source.velocity[0]+source.velocity[1]*source.velocity[1];
        const auto& kick=saw::RecoilParameters((source.flags&FL_ONGROUND)!=0,speed2>0,(source.flags&FL_DUCKING)!=0);
        const auto punch=saw::Recoil({source.punchangle[0],source.punchangle[1]},state.shots,kick,[]{return ClientCRTRandom();});
        to->client.punchangle[0]=punch[0];to->client.punchangle[1]=punch[1];
    }
    const float dt=cmd->msec/1000.f;
    weapon.m_iClip=state.clip;weapon.m_iWeaponState=state.phase|(state.delayFire?4:0);
    weapon.m_flNextPrimaryAttack=std::max(-.001f,state.primary-dt);
    weapon.m_flNextSecondaryAttack=std::max(-.001f,state.secondary-dt);
    weapon.m_flTimeWeaponIdle=std::max(-.001f,state.idle-dt);
    to->client.m_flNextAttack=std::max(-.001f,to->client.m_flNextAttack-dt);
    const auto count=balrog::PackCount(state.shots);weapon.fuser2=count.low;weapon.fuser3=count.high;
    const auto clock=balrog::PackAccuracy(decrease-dt);weapon.m_flPumpTime=clock.low;weapon.m_fNextAimBonus=clock.high;
    to->weapondata[ActiveWeaponSlot]=weapon;
    if(runFunctions&&prediction){clip=weapon.m_iClip;reserve=int(to->client.vuser4[1]);}
    return true;
}
void Diagnostics(std::ostream& out)
{
    out<<",\"chainsaw\":{\"predictions\":"<<predictions<<",\"events\":"<<events
        <<",\"stops\":"<<stops<<",\"rejected\":"<<rejected<<",\"clip\":"<<clip<<",\"reserve\":"<<reserve<<'}';
}
constexpr int Ids[]{saw::Id};
constinit const WeaponModule Module{
    .ids=Ids,.order=81,.initialize=Initialize,.reset=Reset,.videoInit=Reset,.shutdown=Reset,
    .nativeWeaponChanged=+[](int id){if(id!=saw::Id)Reset();},.receive=Receive,.predict=Predict,.diagnostics=Diagnostics,
    .ammoKind=hud_style::AmmoKind::Magazine,.ammoSprite=saw::AmmoAtlas,.ammoRect={0,24,226,250},
    .crosshair={6,3,140,3},
    .crosshairShot=+[]{const bool value=crosshairShot;crosshairShot=false;return value;},
    .predictedClip=+[]{return clip;},.predictedReserve=+[]{return reserve;}};
const WeaponModuleRegistration Registration{Module};
}
}
