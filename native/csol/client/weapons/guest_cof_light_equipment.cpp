// SPDX-License-Identifier: GPL-3.0-or-later
#include "../runtime.hpp"
#include "guest_cof_light_equipment.hpp"
#include "guest_cof_scene.hpp"
#include "weapon_inventory.hpp"
#include "../../../guest/cof/light_equipment.hpp"
#include "../../../guest/cof/client/muzzle_flash.hpp"
#include <event_api.h>
#include <r_efx.h>
#include <dlight.h>
#include <IMetaRendererScene.h>
#include <pmtrace.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace csol::client
{
namespace
{
namespace gear = guest::cof::light;
using Position = std::array<float,3>;
struct HeldModel
{
    const model_t* model{};
    const studiohdr_t* header{};
    const mstudioattachment_t* attachments{};
    int index{}, count{};
};
struct LightPose
{
    const HeldModel* source{};
    unsigned frame{};
    Position first{}, second{};
};
HeldModel lanternView, lanternPlayer, flareView, flarePlayer;
int lanternWorld{}, flareWorld{};
bool prepared{}, rendererChecked{};
double modelRetryAt{}, lastModelCheck{};
unsigned frame{};
LightPose localPose;
struct LanternSnapshot
{
    int viewModel{}, stateBits{};
};
LanternSnapshot localLantern;
std::array<LightPose,33> playerPoses;

struct EquipmentLight
{
    int entity{};
    unsigned lastFrame{};
    dlight_t* light{};
    bool groundShadow{};
};
// GoldSrc has 32 engine dlight slots. Track only active equipment sources.
std::array<EquipmentLight,32> equipmentLights{};
unsigned lightCount{};
constexpr float NativeRefreshWindow=.12f;
constexpr int FlareBaseRadius=220;
IMetaRendererScene* shadowScene{};

int LightKey(int entity) { return -0x4c00-entity; }

Position FlareColor()
{
    const float red=engine.pfnRandomFloat(-.5f,.5f);
    const float other=engine.pfnRandomFloat(-.05f,.05f);
    return {red+1.15f,other+.2f,other+.1f};
}

color24 NativeLightColor(const Position& color)
{
    // GoldSrc dlights store one byte per channel.
    const auto channel=[](float x){return static_cast<byte>(std::clamp(x,0.f,1.f)*255.f+.5f);};
    return {channel(color[0]),channel(color[1]),channel(color[2])};
}

void ReleaseEquipmentLight(unsigned slot)
{
    const auto& entry=equipmentLights[slot];
    const int key=LightKey(entry.entity);
    if(entry.light->key==key)entry.light->radius=0;
    if(entry.groundShadow && shadowScene)shadowScene->SetDynamicLightShadowSize(key,0);
    equipmentLights[slot]=equipmentLights[--lightCount];
}

dlight_t* RefreshNativeLight(int entity,bool groundShadow)
{
    if(!engine.pEfxAPI || !engine.pEfxAPI->CL_AllocDlight)return nullptr;
    const int key=LightKey(entity);
    unsigned slot=0;
    while(slot<lightCount && equipmentLights[slot].entity!=entity)++slot;
    if(slot==equipmentLights.size())return nullptr;
    auto* light=engine.pEfxAPI->CL_AllocDlight(key);
    if(!light)return nullptr;
    const bool hadShadow=slot<lightCount && equipmentLights[slot].groundShadow;
    if(slot==lightCount)++lightCount;
    if(hadShadow!=groundShadow && shadowScene)
        shadowScene->SetDynamicLightShadowSize(key,groundShadow?256:0);
    equipmentLights[slot]={entity,frame,light,groundShadow};
    // The Renderer collects engine lights before the next view submits its poses.
    // Keep the light across that boundary, then retire it when submissions stop.
    light->die=engine.GetClientTime()+NativeRefreshWindow;
    return light;
}

void GroundLight(const cl_entity_s& entity)
{
    auto* light=RefreshNativeLight(entity.index,true);
    if(!light)return;
    std::copy_n(&entity.origin[0],3,&light->origin[0]);
    light->origin[2]+=5.f;
    // The renderer accumulates engine lights before multiplying by the
    // material albedo. Keep the radius stable to reuse its BSP shadow map.
    light->radius=FlareBaseRadius;
    light->color=NativeLightColor(FlareColor());
}


int ModelIndex(const char* path)
{
    return engine.pEventAPI->EV_FindModelIndex(path);
}

HeldModel Held(const char* path, int count)
{
    const int index=ModelIndex(path);
    auto* model=index>0 ? studio.GetModelByIndex(index) : nullptr;
    if(!model || model->type!=mod_studio || std::strncmp(model->name,path,sizeof(model->name)))return {};
    const auto* header=static_cast<studiohdr_t*>(studio.Mod_Extradata(model));
    if(!header || header->length<int(sizeof(*header)) || header->numbones<=0 || header->numbones>MAXSTUDIOBONES ||
       header->numattachments<count || header->attachmentindex<int(sizeof(*header)) ||
       header->attachmentindex>header->length-int(sizeof(mstudioattachment_t))*count)return {};
    const auto* attachments=reinterpret_cast<const mstudioattachment_t*>(
        reinterpret_cast<const char*>(header)+header->attachmentindex);
    for(int i=0;i<count;++i)if(attachments[i].bone<0 || attachments[i].bone>=header->numbones)return {};
    return {model,header,attachments,index,count};
}

void Illuminate(int entity, const Position& origin, bool flare)
{
    if(!std::all_of(origin.begin(),origin.end(),[](float x){return std::isfinite(x);}))return;
    // Isolate these lights from the engine's player-keyed flashlight.
    const int key=LightKey(entity);
    // Native material lighting reaches Studio players, held models and the world.
    // The guest fallback draws only BSP and brush surfaces.
    auto* native=RefreshNativeLight(entity,false);
    auto* brushLight=native ? nullptr : AllocateGuestCofPointLight(key);
    if(!native && !brushLight)return;
    const Position color=flare ? FlareColor() : Position{.4f,.4f,.4f};
    // The scenario doubles the lantern's reach and keeps the CoF radius variation.
    constexpr int lanternRadius=440;
    const int flicker=flare?15:5;
    const float radius=float((flare?FlareBaseRadius:lanternRadius)+engine.pfnRandomLong(-flicker,flicker));
    if(native){
        std::copy(origin.begin(),origin.end(),&native->origin[0]);
        native->color=NativeLightColor(color);
        native->radius=radius;
    }else{
        brushLight->origin=origin; brushLight->color=color;
        brushLight->radius=radius; brushLight->die=float(double(engine.GetClientTime())+.01);
    }
}

bool HeldLight(int index, LightPose& pose, const HeldModel& expected, bool flare)
{
    // Pose matrices belong to the last main Studio pass, after animation and
    // bone merging. Refdef and AddEntity run before this frame's Studio pass.
    if(!expected.header || pose.source!=&expected || frame-pose.frame>1)return false;
    if(flare){Illuminate(index,pose.first,true);return true;}
    const auto* hit=engine.PM_TraceLine(pose.first.data(),pose.second.data(),0,1,-1);
    if(!hit)return false;
    Illuminate(index,{hit->endpos[0],hit->endpos[1],hit->endpos[2]},false);
    return true;
}
}

void ReadLocalCofLightEquipment(const clientdata_s* client) noexcept
{
    // Both fields arrive in the same owner snapshot, before prediction.
    localLantern = client && client->health > 0 && !client->deadflag && !client->iuser1
        ? LanternSnapshot{client->viewmodel, client->iuser4 & gear::LanternStateBit} : LanternSnapshot{};
}

void ResetCofLightEquipment()
{
    while(lightCount)ReleaseEquipmentLight(lightCount-1);
    shadowScene=nullptr;
    prepared=rendererChecked=false; lanternWorld=flareWorld=0;
    modelRetryAt=lastModelCheck=0;
    lanternView={};lanternPlayer={};flareView={};flarePlayer={};
    localPose={};playerPoses={};localLantern={};frame=0;
}

void PrepareCofLightEquipment()
{
    // Definitions can arrive before the engine publishes the corresponding
    // model slots. Keep lantern and flare independent on servers that offer
    // only one of them, and never replace successful entries during a retry.
    const bool lanternPending=!(lanternView.index && lanternPlayer.index && lanternWorld);
    const bool flarePending=!(flareView.index && flarePlayer.index && flareWorld);
    if((!lanternPending && !flarePending) || !engine.pEventAPI ||
       !engine.pEventAPI->EV_FindModelIndex || !studio.GetModelByIndex ||
       !studio.Mod_Extradata || !engine.GetViewModel || !engine.GetLocalPlayer || !engine.PM_TraceLine ||
       !engine.GetClientTime || !engine.pfnRandomLong || !engine.pfnRandomFloat)return;
    const bool lantern=lanternPending && FindWeaponDefinition(gear::Lantern.id);
    const bool flare=flarePending && FindWeaponDefinition(gear::Flare.id);
    if(!lantern && !flare)return;
    constexpr double ModelRetryInterval=.25;
    const double now=engine.GetClientTime();
    if(!std::isfinite(now) || (now>=lastModelCheck && now<modelRetryAt))return;
    lastModelCheck=now;
    modelRetryAt=now+ModelRetryInterval;
    if(!rendererChecked){
        rendererChecked=true;
        if(api && api->GetPluginModuleHandleByBaseFileName){
            auto module=api->GetPluginModuleHandleByBaseFileName("Renderer");
            if(!module)module=api->GetPluginModuleHandleByBaseFileName("Renderer_AVX2");
            auto factory=module?reinterpret_cast<CreateInterfaceFn>(GetProcAddress(HMODULE(module),"CreateInterface")):nullptr;
            if(factory)shadowScene=static_cast<IMetaRendererScene*>(factory(METARENDERER_SCENE_INTERFACE_VERSION,nullptr));
        }
    }
    if(lantern){
        if(!lanternView.index)lanternView=Held(gear::Lantern.view,2);
        if(!lanternPlayer.index)lanternPlayer=Held(gear::Lantern.player,2);
        if(!lanternWorld)lanternWorld=std::max(0,ModelIndex(gear::Lantern.world));
    }
    if(flare){
        if(!flareView.index)flareView=Held(gear::Flare.view,1);
        if(!flarePlayer.index)flarePlayer=Held(gear::FlareLitPlayer,1);
        if(!flareWorld)flareWorld=std::max(0,ModelIndex(gear::Flare.world));
    }
    prepared=lanternView.index || lanternPlayer.index || lanternWorld ||
             flareView.index || flarePlayer.index || flareWorld;
}

void CofLightEquipmentPose(const cl_entity_s* entity,const model_s* model,const void* header)
{
    if(!prepared || !entity || !header)return;
    const HeldModel* source{};
    LightPose* pose{};
    if(model && (model==lanternView.model || model==flareView.model) && entity==engine.GetViewModel()){
        source=model==lanternView.model?&lanternView:&flareView;
        pose=&localPose;
    }else if(entity->player && entity->index>0 && entity->index<int(playerPoses.size())){
        if(header==lanternPlayer.header && entity->curstate.weaponmodel==lanternPlayer.index)source=&lanternPlayer;
        else if(header==flarePlayer.header && entity->curstate.weaponmodel==flarePlayer.index)source=&flarePlayer;
        if(source)pose=&playerPoses[entity->index];
    }
    if(!source || source->header!=header || !studio.StudioGetLightTransform ||
       (pose->source==source && pose->frame==frame))return;
    const auto* bones=reinterpret_cast<const float (*)[3][4]>(studio.StudioGetLightTransform());
    if(!bones)return;
    for(int i=0;i<source->count;++i){
        const auto& attachment=source->attachments[i];
        auto& point=i?pose->second:pose->first;
        for(int j=0;j<3;++j){
            const auto& m=bones[attachment.bone][j];
            point[j]=((attachment.org[0]*m[0]+attachment.org[1]*m[1])+attachment.org[2]*m[2])+m[3];
        }
    }
    pose->source=source;pose->frame=frame;
}

void CofLightEquipmentView(const ref_params_s& params)
{
    if(!prepared || params.nextView)return;
    const auto* local=engine.GetLocalPlayer ? engine.GetLocalPlayer() : nullptr;
    const auto* item=engine.GetViewModel ? engine.GetViewModel() : nullptr;
    const bool firstPerson=local && item && item->model && !params.spectator && !params.intermission &&
        params.health>0 && params.viewentity==local->index;
    ++frame;
    for(unsigned i=lightCount;i>0;--i)
        if(frame-equipmentLights[i-1].lastFrame>1)ReleaseEquipmentLight(i-1);
    if(!firstPerson){localPose={};return;}
    if(lanternView.index>0 && gear::LanternLit(localLantern.viewModel==lanternView.index,
        localLantern.stateBits)){
        if(item->model!=lanternView.model || !HeldLight(local->index,localPose,lanternView,false)){
            Position origin;
            for(unsigned i=0;i<3;++i)origin[i]=params.simorg[i]+.5f*params.viewheight[i];
            Illuminate(local->index,origin,false);
        }
    }
    if(item->model==flareView.model && flarePlayer.index>0 && local->curstate.weaponmodel==flarePlayer.index)
        HeldLight(2048+local->index,localPose,flareView,true);
    if(item->model!=flareView.model && item->model!=lanternView.model)localPose={};
}

void CofLightEquipmentEntity(const cl_entity_s& entity)
{
    if(!prepared || entity.index<=0 || (entity.curstate.effects&EF_NODRAW))return;
    if(entity.player){
        if(entity.index>=int(playerPoses.size()) || &entity==engine.GetLocalPlayer() ||
           entity.curstate.spectator || entity.curstate.solid==SOLID_NOT)return;
        const bool held = entity.curstate.weaponmodel==lanternPlayer.index;
        if(lanternPlayer.index>0 && gear::LanternLit(held,entity.curstate.iuser4) &&
           (!held || !HeldLight(entity.index,playerPoses[entity.index],lanternPlayer,false))){
            // GoldSrc standing/duck eye height is 17/12 units above the hull origin.
            const float halfEyeHeight=entity.curstate.usehull ? 6.f : 8.5f;
            Illuminate(entity.index,{entity.origin[0],entity.origin[1],entity.origin[2]+halfEyeHeight},false);
        }
        // A burning flare and a carried lantern can belong to the same player.
        if(flarePlayer.index>0 && entity.curstate.weaponmodel==flarePlayer.index)
            HeldLight(2048+entity.index,playerPoses[entity.index],flarePlayer,true);
        return;
    }
    const int index=entity.curstate.modelindex;
    if(index<=0)return;
    const bool flare=index==flareWorld && entity.curstate.body==1;
    if(index==flareWorld && entity.curstate.solid==SOLID_TRIGGER){
        if(flare)GroundLight(entity);
        else for(unsigned i=0;i<lightCount;++i)
            if(equipmentLights[i].entity==entity.index){ReleaseEquipmentLight(i);break;}
        return;
    }
    if(!flare && index!=lanternWorld)return;
    Illuminate(entity.index,{entity.origin[0],entity.origin[1],entity.origin[2]+(flare?5.f:6.f)},flare);
}

bool CofLightEquipmentEvent(const mstudioevent_s* event,const cl_entity_s* entity)
{
    if(!prepared || !event || !entity || !flareView.model || entity->model!=flareView.model ||
       entity!=engine.GetViewModel())return false;
    if(event->event==5051){
        if(engine.pfnServerCmd)engine.pfnServerCmd(gear::ThrowCommand);
        return true;
    }
    if(event->event!=5050)return false;
    if(engine.pEventAPI->EV_PlaySound){
        const auto* player=engine.GetLocalPlayer();
        if(player)engine.pEventAPI->EV_PlaySound(player->index,const_cast<float*>(&entity->origin[0]),CHAN_WEAPON,
            engine.pfnRandomLong(0,1)?"guest/cof/flare/flare_strike1.wav":"guest/cof/flare/flare_strike2.wav",
            1.f,.8f,0,100);
    }
    return true;
}
}
