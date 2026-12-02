// SPDX-License-Identifier: GPL-3.0-or-later
#include "mastery_prediction.hpp"
#include "weapon_module.hpp"
#include "weapon_inventory.hpp"
#include "original_gun_effects.hpp"
#include "../scenario/core/human_kick.hpp"
#include "../shared_random.hpp"
#include "../../weapons/balrog1_state.hpp"
#include "../../weapons/balrog1_clock.hpp"
#include "../../weapons/balrog_prediction.hpp"
#include <event_api.h>
#include <event_args.h>
#include <pm_defs.h>
#include <algorithm>
#include <cmath>
#include <ostream>

namespace csol::client {
namespace {
namespace gun=balrog::gun1;
int clip=-1,reserve=-1,model{},previousSequence=-1;
bool presented{},crosshairShot{};
std::uint64_t predictions{},events{};
void FireEvent(event_args_t* args){if(PlayBalrog1FireEvent(args))crosshairShot=true;++events;}
void Reset(){clip=reserve=-1;model=0;previousSequence=-1;presented=crosshairShot=false;}
void Initialize(){if(engine.pfnHookEvent)engine.pfnHookEvent(gun::Event,FireEvent);Reset();}
void Receive(const WeaponCurrent& current)
{clip=reserve=-1;if(!current.state||!gun::Find(current.id))Reset();}
bool Predict(local_state_t* from,local_state_t* to,usercmd_t* cmd,int runFunctions,double time,unsigned seed)
{
    const auto* identity=gun::Find(from->client.m_iId);
    const auto* definition=identity?FindWeaponDefinition(identity->id):nullptr;
    if(!identity||from->weapondata[ActiveWeaponSlot].m_iId!=identity->id||
        !definition||definition->name!=identity->classname)
    {if(runFunctions)Reset();return false;}
    ++predictions;
    const auto source=from->client;
    auto weapon=from->weapondata[ActiveWeaponSlot];
    const auto anchor=gun::clock::Read(from->weapondata[gun::clock::Slot],identity->id);
    const auto commandEnd=anchor?gun::clock::Advance(*anchor,cmd->msec):std::nullopt;
    const auto count=balrog::UnpackCount({weapon.fuser2,weapon.fuser3});
    const auto accuracy=balrog::UnpackAccuracy({weapon.m_flPumpTime,weapon.m_fNextAimBonus});
    const auto lastFire=balrog::UnpackAccuracy({weapon.fuser1,weapon.m_flNextReload});
    const auto conditions=balrog::UnpackConditions(weapon.iuser1);
    from->client.m_iId=0;
    downstream.HUD_PostRunCmd(from,to,cmd,runFunctions,time,seed);
    from->client.m_iId=to->client.m_iId=identity->id;
    to->client.viewmodel=source.viewmodel;to->client.weaponanim=source.weaponanim;
    to->client.m_flNextAttack=source.m_flNextAttack;to->client.iuser3=source.iuser3;to->client.fov=source.fov;
    std::copy_n(source.vuser4,3,to->client.vuser4);to->playerstate.oldbuttons=cmd->buttons;
    const bool alive=source.health>0&&!source.deadflag;
    const bool valid=commandEnd&&count&&accuracy&&lastFire&&conditions;
    const bool predict=valid&&(!engine.pfnGetCvarFloat||engine.pfnGetCvarFloat("cl_lw")!=0);
    gun::State state{count.value_or(0),lastFire.value_or(0),accuracy.value_or(balrog::Balrog1Base.accuracyMax),
        (weapon.m_iWeaponState&2)!=0};
    int animation=-1;bool fired{},eventBcs{};float spread{};
    const auto reload=[&] {
        if(weapon.m_iClip>=gun::Clip||to->client.vuser4[1]<=0)return;
        weapon.m_fInReload=1;to->client.m_flNextAttack=MasteryReloadTime(weapon,balrog::Balrog1Base.reloadTime);
        weapon.m_flTimeWeaponIdle=to->client.m_flNextAttack+.5f;
        animation=state.bcs?8:4;state.bcs=false;state.accuracy=balrog::Balrog1Base.accuracyMax;
    };
    if(predict&&alive&&source.m_flNextAttack<=0)
    {
        if(weapon.m_fInReload)
        {
            const int amount=std::max(0,std::min(gun::Clip-weapon.m_iClip,int(to->client.vuser4[1])));
            weapon.m_iClip+=amount;to->client.vuser4[1]-=amount;weapon.m_fInReload=0;
        }
        const int buttons=cmd->buttons;
        if((buttons&IN_ATTACK2)&&weapon.m_flNextSecondaryAttack<=0)
        {
            if(weapon.m_iClip>0)
            {
                const float duration=state.ToggleBcs();animation=state.bcs?6:7;
                weapon.m_flNextPrimaryAttack=weapon.m_flNextSecondaryAttack=weapon.m_flTimeWeaponIdle=duration;
            }
            else weapon.m_flNextSecondaryAttack=.2f;
        }
        else if((buttons&IN_ATTACK)&&weapon.m_flNextPrimaryAttack<=0&&(source.iuser3&1)&&!(source.iuser3&2))
        {
            const float speed=float(std::sqrt(double(source.velocity[0]*source.velocity[0]+source.velocity[1]*source.velocity[1])));
            const auto primary=gun::Primary(balrog::Balrog1Base,{state.accuracy,source.fov,speed,
                conditions->deadline,conditions->forceStand,(source.flags&FL_ONGROUND)!=0,(source.flags&FL_DUCKING)!=0});
            spread=primary.spread;
            if(state.BeginTrigger(static_cast<float>(*commandEnd)))
            {
                if(weapon.m_iClip>0)
                {
                    --weapon.m_iClip;fired=true;eventBcs=state.bcs;
                    weapon.m_flNextPrimaryAttack=weapon.m_flNextSecondaryAttack=MasteryShotTime(weapon,state.bcs?2.5f:primary.interval);
                    weapon.m_flTimeWeaponIdle=state.bcs?3.f:1.f;
                }
                else weapon.m_flNextPrimaryAttack=.2f;
            }
        }
        else if((buttons&IN_RELOAD)&&!weapon.m_fInReload&&weapon.m_flNextPrimaryAttack<0)reload();
        else if(!(buttons&(IN_ATTACK|IN_ATTACK2)))
        {
            // Client025D2005, metadata flags0x413: v204 false, v200 true.
            state.shots=0;
            if(!weapon.m_iClip&&to->client.vuser4[1]>0&&weapon.m_flNextPrimaryAttack<0)reload();
            else if(weapon.m_flTimeWeaponIdle<=0&&weapon.m_iClip>0)
            {animation=state.bcs?1:0;weapon.m_flTimeWeaponIdle=1.6f;}
        }
    }
    if(animation>=0)to->client.weaponanim=animation;
    if(runFunctions&&alive)
    {
        const int sequence=to->client.weaponanim;
        const bool reconcile=predict?animation>=0:source.weaponanim!=previousSequence;
        if(!fired&&sequence>=0&&sequence<=8&&(reconcile||!presented||model!=source.viewmodel))
        {
            const auto* vm=engine.GetViewModel?engine.GetViewModel():nullptr;
            ReconcileWeaponAnimation(identity->id,source.viewmodel,sequence,vm?vm->curstate.body:0,animation>=0);
        }
        presented=true;model=source.viewmodel;previousSequence=source.weaponanim;
        if(fired&&WeaponPresentationAllowed(identity->id))
            if(const auto* local=engine.GetLocalPlayer?engine.GetLocalPlayer():nullptr)
            {
                event_args_t args{};args.entindex=local->index;args.ducking=(source.flags&FL_DUCKING)!=0;
                std::copy_n(to->client.origin,3,args.origin);std::copy_n(cmd->viewangles,3,args.angles);
                std::copy_n(to->client.velocity,3,args.velocity);
                args.iparam1=int(source.punchangle[0]*100);args.iparam2=int(source.punchangle[1]*100);
                args.fparam1=(SharedSpread(seed)+SharedSpread(seed+1))*spread;
                args.fparam2=(SharedSpread(seed+2)+SharedSpread(seed+3))*spread;args.bparam1=eventBcs;
                FireEvent(&args);
            }
    }
    else if(runFunctions)presented=false;
    if(fired)
    {
        // Client026169C8..02616A21: event observes the old punch and BCS;
        // punch/BCS then become prediction state, also on replay.
        to->client.punchangle[0]=source.punchangle[0]-balrog::Balrog1Base.kickBack[0];
        state.ShotCompleted();
    }
    const float dt=cmd->msec/1000.f;
    weapon.m_flNextPrimaryAttack=std::max(-.001f,weapon.m_flNextPrimaryAttack-dt);
    weapon.m_flNextSecondaryAttack=std::max(-.001f,weapon.m_flNextSecondaryAttack-dt);
    weapon.m_flTimeWeaponIdle=std::max(-.001f,weapon.m_flTimeWeaponIdle-dt);
    to->client.m_flNextAttack=std::max(-.001f,to->client.m_flNextAttack-dt);
    if(valid)
    {
        weapon.m_iWeaponState=(weapon.m_iWeaponState&~2)|(state.bcs?2:0);
        const auto countWire=balrog::PackCount(state.shots);weapon.fuser2=countWire.low;weapon.fuser3=countWire.high;
        const auto accuracyWire=balrog::PackAccuracy(state.accuracy);weapon.m_flPumpTime=accuracyWire.low;weapon.m_fNextAimBonus=accuracyWire.high;
        const auto lastWire=balrog::PackAccuracy(state.lastFire);weapon.fuser1=lastWire.low;weapon.m_flNextReload=lastWire.high;
    }
    if(commandEnd&&alive)gun::clock::Write(to->weapondata[gun::clock::Slot],identity->id,*commandEnd);
    else to->weapondata[gun::clock::Slot]={};
    to->weapondata[ActiveWeaponSlot]=weapon;
    if(runFunctions&&predict){clip=weapon.m_iClip;reserve=int(to->client.vuser4[1]);}
    return true;
}
void Diagnostics(std::ostream& out)
{out<<",\"balrog1\":{\"predictions\":"<<predictions<<",\"events\":"<<events<<",\"clip\":"<<clip<<",\"reserve\":"<<reserve<<'}';}
constexpr int Ids[]{gun::Id,gun::BId};
constinit const WeaponModule Module{
    .ids=Ids,.order=64,.initialize=Initialize,.reset=Reset,.videoInit=Reset,.receive=Receive,
    .predict=Predict,.diagnostics=Diagnostics,.ammoKind=hud_style::AmmoKind::Magazine,
    .crosshairShot=+[]{const bool value=crosshairShot;crosshairShot=false;return value;},
    .predictedClip=+[]{return clip;},.predictedReserve=+[]{return reserve;}};
const WeaponModuleRegistration Registration{Module};
}
}
