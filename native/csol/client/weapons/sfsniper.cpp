// SPDX-License-Identifier: GPL-3.0-or-later
#include "weapon_module.hpp"
#include "sfsniper_scope.hpp"
#include "../resource_refresh.hpp"
#include "weapon_inventory.hpp"
#include "../scenario/core/human_kick.hpp"
#include "mastery_prediction.hpp"
#include "original_gun_effects.hpp"
#include "../user_message_chain.hpp"
#include "../shared_random.hpp"
#include "../../weapons/sfsniper.hpp"
#include <event_api.h>
#include <event_args.h>
#include <pm_defs.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <ostream>
#include <string_view>

namespace csol::client {
namespace {
namespace sf=csol::sfsniper;
int clip=-1,reserve=-1,presentedModel{},previousAnimation=-1;
bool presented{},emptyReady=true,targetHint{};
pfnUserMsgHook previousMessage{};
std::uint64_t predictions{},events{},rejected{},scopeDraws{};
bool scopeReady{},scopeAttempted{};
void PrepareEquippedScope()
{
    if (scopeReady || scopeAttempted || !ResourceReadsAllowed()) return;
    scopeAttempted = true;
    scopeReady = PrepareSfsniperScope();
}
void StopSounds()
{
    auto* ev=engine.pEventAPI;
    const auto* local=engine.GetLocalPlayer?engine.GetLocalPlayer():nullptr;
    if(!local||!ev||!ev->EV_StopSound)return;
    ev->EV_StopSound(local->index,0,sf::IdleSound);
    ev->EV_StopSound(local->index,1,sf::InsightSound);
}
int Message(const char* name,int size,void* data)
{
    const auto* p=static_cast<const unsigned char*>(data);
    if(!p||size<1)return previousMessage?previousMessage(name,size,data):1;
    if(p[0]==85) {
        if(size==2&&p[1]<=1)targetHint=p[1]!=0;else ++rejected;
        return 1;
    }
    if(p[0]==79&&size>=6&&p[size-1]==0) {
        const std::string_view sample(reinterpret_cast<const char*>(p+5),size-6);
        if(sample==sf::IdleSound||sample==sf::InsightSound) {
            const unsigned owner=p[1]|(p[2]<<8),channel=p[3]|(p[4]<<8);
            if(owner>=1&&owner<=32&&channel<=7&&engine.pEventAPI&&engine.pEventAPI->EV_StopSound)
                engine.pEventAPI->EV_StopSound(int(owner),int(channel),reinterpret_cast<const char*>(p+5));
            else ++rejected;
            return 1;
        }
    }
    return previousMessage?previousMessage(name,size,data):1;
}
void FireEvent(event_args_t* args){if(PlaySfsniperFireEvent(args))++events;}
void Reset()
{
    if(presented)StopSounds();
    scopeAttempted = false;
    clip=reserve=-1;presentedModel=0;previousAnimation=-1;presented=false;emptyReady=true;
}
void Initialize()
{
    if(engine.pfnHookEvent)engine.pfnHookEvent(sf::Event,FireEvent);
    InstallChainedUserMessage("MPToCL",Message,previousMessage);
    targetHint=false;Reset();
}
void Receive(const WeaponCurrent& current)
{
    clip=reserve=-1;
    if(current.id!=sf::Id||!current.state)Reset();
    else PrepareEquippedScope();
}
bool Predict(local_state_t* from,local_state_t* to,usercmd_t* cmd,int runFunctions,double time,unsigned seed)
{
    const auto* definition=FindWeaponDefinition(from->client.m_iId);
    if(from->client.m_iId!=sf::Id||from->weapondata[ActiveWeaponSlot].m_iId!=sf::Id||
        !definition||definition->name!=sf::Classname) {if(runFunctions)Reset();return false;}
    ++predictions;const auto source=from->client;auto weapon=from->weapondata[ActiveWeaponSlot];
    from->client.m_iId=0;downstream.HUD_PostRunCmd(from,to,cmd,runFunctions,time,seed);
    from->client.m_iId=to->client.m_iId=sf::Id;
    to->client.viewmodel=source.viewmodel;to->client.weaponanim=source.weaponanim;
    to->client.m_flNextAttack=source.m_flNextAttack;to->client.iuser3=source.iuser3;to->client.fov=source.fov;
    std::copy_n(source.vuser4,3,to->client.vuser4);to->playerstate.oldbuttons=cmd->buttons;
    const bool alive=source.health>0&&!source.deadflag;
    const bool prediction=weapon.iuser1==sf::Id&&(!engine.pfnGetCvarFloat||engine.pfnGetCvarFloat("cl_lw")!=0);
    int animation=-1;bool fired{},empty{},zoom{};float spread{};
    if(prediction&&alive&&source.m_flNextAttack<=0) {
        // Native base ItemPostFrame restores the original zoom before choosing
        // the next input branch. The host packs that player state explicitly.
        if(weapon.m_flNextPrimaryAttack<=0&&weapon.m_fInZoom) {
            to->client.fov=float(weapon.m_iWeaponState);weapon.m_fInZoom=0;
        }
        const bool canShoot=(source.iuser3&1)&&!(source.iuser3&2);
        if((cmd->buttons&IN_ATTACK2)&&weapon.m_flNextSecondaryAttack<=0) {
            to->client.fov=float(sf::NextFov(int(to->client.fov)));
            weapon.m_flNextSecondaryAttack=float(.3);zoom=true;
        } else if((cmd->buttons&IN_ATTACK)&&weapon.m_flNextPrimaryAttack<=0&&canShoot) {
            const bool scoped=to->client.fov!=90;
            spread=sf::ShotSpread(sf::Spread((source.flags&FL_ONGROUND)!=0,
                sf::HorizontalSpeed(source.velocity[0],source.velocity[1]),(source.flags&FL_DUCKING)!=0),scoped);
            if(scoped) {weapon.m_fInZoom=1;weapon.m_iWeaponState=int(to->client.fov);to->client.fov=90;}
            if(weapon.m_iClip<=0) {empty=true;weapon.m_flNextPrimaryAttack=float(.4);}
            else {
                --weapon.m_iClip;fired=true;animation=sf::FireAnimation;
                weapon.m_flTimeWeaponIdle=sf::Defaults.cycleTime;
                weapon.m_flNextPrimaryAttack=weapon.m_flNextSecondaryAttack=MasteryShotTime(weapon,sf::Defaults.cycleTime);
            }
        } else if(!(cmd->buttons&(IN_ATTACK|IN_ATTACK2))) {
            if(runFunctions)emptyReady=true;
            if(weapon.m_flTimeWeaponIdle<=0) {animation=sf::IdleAnimation;weapon.m_flTimeWeaponIdle=sf::IdleTime;}
        }
        // Original Reload is an empty leaf. This weapon buys directly into
        // its clip and never starts a reserve-transfer animation.
    }
    if(animation>=0)to->client.weaponanim=animation;
    if(runFunctions&&alive) {
        const int sequence=to->client.weaponanim;
        if(sequence>=0&&sequence<=sf::DrawAnimation&&
            (animation>=0||!presented||presentedModel!=source.viewmodel||(!prediction&&source.weaponanim!=previousAnimation))) {
            const auto* vm=engine.GetViewModel?engine.GetViewModel():nullptr;
            ReconcileWeaponAnimation(sf::Id,source.viewmodel,sequence,vm?vm->curstate.body:0,animation>=0);
        }
        presented=true;presentedModel=source.viewmodel;previousAnimation=source.weaponanim;
        const auto* local=engine.GetLocalPlayer?engine.GetLocalPlayer():nullptr;
        if(fired&&local&&WeaponPresentationAllowed(sf::Id)) {
            event_args_t args{};args.entindex=local->index;args.ducking=(source.flags&FL_DUCKING)!=0;
            std::copy_n(to->client.origin,3,args.origin);std::copy_n(cmd->viewangles,3,args.angles);
            std::copy_n(to->client.velocity,3,args.velocity);
            args.iparam1=args.iparam2=int(source.punchangle[0]*100);
            args.fparam1=(SharedSpread(seed)+SharedSpread(seed+1))*spread;
            args.fparam2=(SharedSpread(seed+2)+SharedSpread(seed+3))*spread;
            args.bparam1=weapon.m_iClip==0;FireEvent(&args);
        }
        if(zoom&&local&&engine.pEventAPI&&engine.pEventAPI->EV_PlaySound)
            engine.pEventAPI->EV_PlaySound(local->index,to->client.origin,CHAN_ITEM,sf::ZoomSound,.2f,2.4f,0,100);
        if(empty&&emptyReady&&local&&engine.pEventAPI&&engine.pEventAPI->EV_PlaySound) {
            engine.pEventAPI->EV_PlaySound(local->index,to->client.origin,CHAN_WEAPON,"weapons/dryfire_rifle.wav",.8f,.8f,0,100);
            emptyReady=false;
        }
    } else if(runFunctions)presented=false;
    if(fired)to->client.punchangle[0]=source.punchangle[0]-sf::Defaults.kickBack;
    const float dt=cmd->msec/1000.f;
    weapon.m_flNextPrimaryAttack=std::max(-.001f,weapon.m_flNextPrimaryAttack-dt);
    weapon.m_flNextSecondaryAttack=std::max(-.001f,weapon.m_flNextSecondaryAttack-dt);
    weapon.m_flTimeWeaponIdle=std::max(-.001f,weapon.m_flTimeWeaponIdle-dt);
    to->client.m_flNextAttack=std::max(-.001f,to->client.m_flNextAttack-dt);
    to->weapondata[ActiveWeaponSlot]=weapon;
    if(runFunctions&&prediction){clip=weapon.m_iClip;reserve=int(to->client.vuser4[1]);}
    return true;
}
void DrawScope(int hidden,int intermission,bool)
{
    const float realTime=float(engine.GetAbsoluteTime?engine.GetAbsoluteTime():engine.GetClientTime?engine.GetClientTime():0);
    AdvanceSfsniperScope(realTime);
    if(ActiveWeaponHudId()!=sf::Id||intermission||(hidden&69)||view.health<=0||view.spectator||
        WeaponFieldOfView()>=90||(engine.pfnGetCvarFloat&&engine.pfnGetCvarFloat("hud_draw")==0))
    {HideSfsniperScope();return;}
    SCREENINFO screen{};screen.iSize=sizeof(screen);
    if(engine.pfnGetScreenInfo && engine.pfnGetScreenInfo(&screen) &&
       DrawSfsniperScope(screen.iWidth,screen.iHeight,targetHint,float(engine.GetClientTime?engine.GetClientTime():0)))
        ++scopeDraws;
}
void Diagnostics(std::ostream& out)
{out<<",\"sfsniper\":{\"predictions\":"<<predictions<<",\"events\":"<<events<<",\"rejected\":"<<rejected<<",\"target\":"<<targetHint<<",\"scopeReady\":"<<scopeReady<<",\"scopeDraws\":"<<scopeDraws<<'}';}
constexpr int Ids[]{sf::Id};
constinit const WeaponModule Module{
    .ids=Ids,.order=82,.initialize=Initialize,.reset=Reset,
    .videoInit=+[]{
        Reset();
        ResetSfsniperScope();
        scopeReady = false;
        if (ActiveWeaponHudId() == sf::Id) PrepareEquippedScope();
    },
    .shutdown=+[]{Reset();ResetSfsniperScope();scopeReady=false;},
    .nativeWeaponChanged=+[](int id){if(id!=sf::Id)Reset();},.receive=Receive,.predict=Predict,.diagnostics=Diagnostics,
    .ammoKind=hud_style::AmmoKind::Total,.ammoSprite="sprites/csol/640hud2.spr",.ammoRect={221,245,72,96},
    .ammoColor={114,197,255},.dynamicCrosshair=false,.hideViewmodelWhenZoomed=true,.ownsSniperScope=true,
    .predictedClip=+[]{return clip;},.predictedReserve=+[]{return reserve;},.drawHud=DrawScope};
const WeaponModuleRegistration Registration{Module};
}
}
