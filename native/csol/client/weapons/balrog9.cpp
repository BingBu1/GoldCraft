// SPDX-License-Identifier: GPL-3.0-or-later
#include "weapon_module.hpp"
#include "weapon_inventory.hpp"
#include "../scenario/core/human_kick.hpp"
#include "../../weapons/balrog9_state.hpp"
#include <event_api.h>
#include <r_efx.h>
#include <pm_defs.h>
#include <algorithm>
#include <cmath>
#include <ostream>

namespace csol::client {
namespace {
namespace knife=balrog::knife9;
int model{},previousSequence=-1;bool presented{};
std::uint64_t predictions{},swings{},releases{};
void Reset(){model=0;previousSequence=-1;presented=false;}
void Receive(const WeaponCurrent& state){if(!state.state||!knife::Find(state.id))Reset();}
void FullChargeLight(const clientdata_t& source)
{
    if(!engine.pEfxAPI||!engine.pEfxAPI->CL_AllocDlight||!engine.GetClientTime)return;
    if(auto* light=engine.pEfxAPI->CL_AllocDlight(0))
    {
        for(int i=0;i<3;++i)light->origin[i]=source.origin[i]+source.view_ofs[i];
        light->radius=light->minlight=50;light->color={225,60,60};
        light->die=static_cast<float>(engine.GetClientTime()+.1);
    }
}
bool Predict(local_state_t* from,local_state_t* to,usercmd_t* cmd,int run,double time,unsigned seed)
{
    const auto* identity=knife::Find(from->client.m_iId);
    const auto* definition=identity?FindWeaponDefinition(identity->hostId):nullptr;
    if(!identity||!definition||definition->name!=identity->classname||from->weapondata[0].m_iId!=identity->hostId)
    {if(run)Reset();return false;}
    const auto source=from->client;auto weapon=from->weapondata[ActiveWeaponSlot];
    const unsigned packed=static_cast<unsigned>(weapon.m_iWeaponState);
    int phase=packed&7,kind=packed>>3,ordinal=weapon.m_fInZoom;
    const bool valid=packed<32&&phase<=4&&kind<=2&&ordinal>=0&&ordinal<256;
    from->client.m_iId=0;downstream.HUD_PostRunCmd(from,to,cmd,run,time,seed);
    from->client.m_iId=to->client.m_iId=identity->hostId;
    to->client.viewmodel=source.viewmodel;to->client.weaponanim=source.weaponanim;
    to->client.m_flNextAttack=source.m_flNextAttack;to->client.iuser3=source.iuser3;to->client.fov=source.fov;
    std::copy_n(source.vuser4,3,to->client.vuser4);to->playerstate.oldbuttons=cmd->buttons;
    ++predictions;int animation=-1;bool fullRelease{};
    const bool alive=source.health>0&&!source.deadflag;
    const bool predict=valid&&(!engine.pfnGetCvarFloat||engine.pfnGetCvarFloat("cl_lw")!=0);
    const auto swing=[&] {
        ++ordinal;
        const bool odd=(ordinal&1)!=0;
        constexpr int oddAnimations[]{2,4,5},evenAnimations[]{1,3};
        const int value=engine.pfnRandomLong?engine.pfnRandomLong(0,odd?2:1):0;
        animation=odd?oddAnimations[value]:evenAnimations[value];
        // Client026BB5B0 has no trace/hit/recoil/sound. Its AL result is0.
        weapon.m_flNextPrimaryAttack=weapon.m_flNextSecondaryAttack=weapon.m_flTimeWeaponIdle=.5f;
    };
    if(predict&&alive&&source.m_flNextAttack<=0)
    {
        const int buttons=cmd->buttons;
        if((buttons&IN_ATTACK2)&&weapon.m_flNextSecondaryAttack<=0)
        {
            kind=2;knife::State state;state.phase=phase;const auto step=state.BeginSecondary();phase=state.phase;
            if(step.animation>=0)
            {
                animation=step.animation;const float duration=knife::State::SecondaryDuration(step,1.35f);
                if(step.clockMask&1)weapon.m_flNextPrimaryAttack=duration;
                if(step.clockMask&2)weapon.m_flNextSecondaryAttack=duration;
                if(step.clockMask&4)weapon.m_flTimeWeaponIdle=duration;
            }
            ordinal%=256;
        }
        else if((buttons&IN_ATTACK)&&weapon.m_flNextPrimaryAttack<=0&&(source.iuser3&1)&&!(source.iuser3&2))
        {kind=1;if(!phase){swing();if(run)++swings;}ordinal%=256;}
        else if(!(buttons&(IN_ATTACK|IN_ATTACK2))&&weapon.m_flTimeWeaponIdle<=0)
        {
            if(phase>=1&&phase<=4)
            {
                fullRelease=phase>=3;swing();animation=fullRelease?12:11;
                weapon.m_flNextPrimaryAttack=weapon.m_flNextSecondaryAttack=1.f;
                weapon.m_flTimeWeaponIdle=1.64f;if(run)++releases;
            }
            else{animation=0;weapon.m_flTimeWeaponIdle=67.f;}
            phase=0;
        }
    }
    if(animation>=0)to->client.weaponanim=animation;
    if(run&&alive)
    {
        const int sequence=to->client.weaponanim;
        if(sequence>=0&&sequence<=12&&((predict?animation>=0:source.weaponanim!=previousSequence)||!presented||model!=source.viewmodel))
            ReconcileWeaponAnimation(identity->hostId,source.viewmodel,sequence,0,animation>=0);
        if(fullRelease&&WeaponPresentationAllowed(identity->hostId))FullChargeLight(source);
        presented=true;model=source.viewmodel;previousSequence=source.weaponanim;
    }
    else if(run)presented=false;
    const float dt=cmd->msec/1000.f;
    weapon.m_flNextPrimaryAttack=std::max(-.001f,weapon.m_flNextPrimaryAttack-dt);
    weapon.m_flNextSecondaryAttack=std::max(-.001f,weapon.m_flNextSecondaryAttack-dt);
    weapon.m_flTimeWeaponIdle=std::max(-.001f,weapon.m_flTimeWeaponIdle-dt);
    to->client.m_flNextAttack=std::max(-.001f,to->client.m_flNextAttack-dt);
    // The host transmits8 bits; this preserves native swing parity.
    if(valid){weapon.m_iWeaponState=phase|(kind<<3);weapon.m_fInZoom=ordinal&255;}
    to->weapondata[ActiveWeaponSlot]=weapon;return true;
}
void Diagnostics(std::ostream& out)
{out<<",\"balrog9\":{\"predictions\":"<<predictions<<",\"swings\":"<<swings<<",\"releases\":"<<releases<<'}';}
constexpr int Ids[]{1020,1021};
constinit const WeaponModule Module{.ids=Ids,.order=76,.reset=Reset,.videoInit=Reset,.receive=Receive,
    .predict=Predict,.diagnostics=Diagnostics,
    // Original CKnife29 HUD metadata, shared by selectors17/30.
    .crosshair={7,3,0,0}};
const WeaponModuleRegistration Registration{Module};
}
}
