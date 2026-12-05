// SPDX-License-Identifier: GPL-3.0-or-later
#include "../runtime.hpp"
#include "guest_cof_muzzle.hpp"
#include "guest_cof_effects.hpp"
#include "guest_cof_scene.hpp"
#include "../../../guest/cof/client/muzzle_flash.hpp"
#include "../../../guest/cof/resource_catalog.hpp"
#include "../../../guest/cof/client/resource_groups.hpp"
#include "../../../include/goldcraft/connection_api.h"
#include <event_args.h>
#include "../camera.hpp"
#include <event_api.h>
#include <cmath>
#include <cstring>
#include <limits>
namespace csol::client
{
namespace
{
using namespace guest::cof::client;
using namespace guest::cof::resources;
const GoldCraftConnectionAPI* connection{};
std::uint64_t generation{},preparedGeneration{},serial{1},effectResources{};
DWORD thread{};
cl_entity_t localFlash{},worldFlash{};
bool viewPassAvailable{};
cl_enginefunc_t localEngine{};
struct ViewFlash
{
    const cl_entity_t* entity{};
    model_t* model{};
    int frame{}, sequence{};
    bool queued{};
};
ViewFlash viewFlash{};
int StudioFrame() noexcept
{
    int frame{}; double now{}, old{};
    studio.GetTimes(&frame, &now, &old);
    return frame;
}
int SubmitViewFlash(int, cl_entity_t* entity)
{
    if (entity != &localFlash || !viewFlash.entity || !viewPassAvailable) return 0;
    viewFlash.queued = true;
    return 1;
}
MuzzleLatch latch;
struct Attachment {int bone{};std::array<float,3> origin{};};
struct PreparedWeapon
{
    model_t *view{},*player{};
    studiohdr_t* header{};
    int playerIndex{};
    std::array<Attachment,2> attachments{};
    unsigned attachmentCount{};
};
std::array<PreparedWeapon,guest::cof::Firearms.size()> weapons{};
cvar_t* cheapSmoke{};
bool eventInstalled{},prepared{};
void Clear() noexcept {
    if(serial)serial=serial==std::numeric_limits<std::uint64_t>::max()?0:serial+1;
    prepared=false;preparedGeneration=0;latch={};weapons={};effectResources=0;
    viewFlash = {};
    viewPassAvailable = false;
    // Visible entity storage remains stable until the host retires the frame.
    // Clearing readiness never overwrites an entity already borrowed by it.
}
bool Owner() noexcept {return thread&&thread==GetCurrentThreadId();}
bool Current() noexcept {
    if(!Owner()||!connection)return false;
    const auto now=connection->generation();
    if(now!=generation){Clear();generation=now;}
    return now!=0&&serial!=0;
}
struct Lifetime {std::uint64_t serial,generation,resources;};
bool Alive(void* p) noexcept {
    const auto call=*static_cast<Lifetime*>(p);
    return call.serial==serial&&prepared&&Current()&&call.serial==serial&&call.generation==generation&&
        preparedGeneration==call.generation&&call.resources==GuestCofEffectsResourceSerial();
}
MuzzleHost Host(Lifetime& lifetime) noexcept {
    return {GuestCofMuzzleEngine(),&localFlash,&worldFlash,&lifetime,
        [](void*) noexcept {return GuestCofPointLightsReady();},
        [](void* p,int key) noexcept {return Alive(p)?AllocateGuestCofPointLight(key):nullptr;},Alive};
}
bool Ready() noexcept {
    return prepared&&eventInstalled&&Current()&&preparedGeneration==generation&&
        effectResources&&effectResources==GuestCofEffectsResourceSerial()&&GuestCofPointLightsReady();
}
void Event(event_args_s* event) {
    if(!event||!Ready()||event->entindex<=0||event->entindex>32||
       event->iparam2<=0||event->iparam2>32767||!engine.GetEntityByIndex)return;
    const auto* definition=guest::cof::FindOriginalFirearm(event->iparam1);
    if(!definition)return;
    const auto& weapon=weapons[static_cast<unsigned>(definition->identity)];
    if(!weapon.view||!weapon.player||!weapon.header)return;
    const auto revision=serial;
    const auto* owner=engine.GetEntityByIndex(event->entindex);
    if(!Current()||serial!=revision)return;
    if(!owner||!owner->player||owner->curstate.weaponmodel!=weapon.playerIndex)return;
    // Renderer can also draw our own lower body. Its P-model socket is a
    // third-person position, even when visible below our first-person weapon.
    if (engine.GetLocalPlayer && owner == engine.GetLocalPlayer() && view.viewentity == owner->index &&
        !view.spectator && !CameraIsThirdPerson()) return;
    // Original weaponmodel-as-secondary-entity lookup cannot be copied to CS:
    // AttachToPlayer sets the weapon modelindex0, excluding it from networking.
    // The server authenticates iparam2; the current P model authenticates the
    // visible owner. Preserve the original single overwrite latch semantics.
    latch.pending=true;latch.type=event->iparam1;latch.owner=event->entindex;
    std::copy_n(event->angles,3,latch.eventVector.begin());
}
model_t* Model(const char* path,std::uint64_t revision,int* handle=nullptr) noexcept {
    const int index=engine.pEventAPI->EV_FindModelIndex(path);
    if(!Current()||serial!=revision)return nullptr;
    auto* result=index>0?studio.GetModelByIndex(index):nullptr;
    if(!Current()||serial!=revision)return nullptr;
    if(!result||result->type!=mod_studio||std::strncmp(result->name,path,sizeof(result->name)))return nullptr;
    if(handle)*handle=index;
    return result;
}
bool Finite(const std::array<float,3>& value) noexcept {
    return std::isfinite(value[0])&&std::isfinite(value[1])&&std::isfinite(value[2]);
}
bool PrepareWeapon(PreparedWeapon& output,const char* viewPath,const char* playerPath,
    std::uint64_t revision,unsigned attachments) noexcept
{
    auto* view=Model(viewPath,revision);
    if(!Current()||serial!=revision)return false;
    // Only an actually advertised family receives handles. Missing families
    // stay absent and cannot borrow another pistol's capability.
    if(!view)return true;
    int index{};auto* player=Model(playerPath,revision,&index);
    if(!Current()||serial!=revision)return false;
    auto* header=player?static_cast<studiohdr_t*>(studio.Mod_Extradata(player)):nullptr;
    if(!Current()||serial!=revision||!view||!header||header->id!=0x54534449||header->version!=10||
       header->numattachments<int(attachments)||header->numattachments>4||header->attachmentindex<int(sizeof(*header))||header->numbones<=0||
       header->numbones>MAXSTUDIOBONES||header->attachmentindex>header->length||
       sizeof(mstudioattachment_t)*unsigned(header->numattachments)>std::size_t(header->length-header->attachmentindex))return false;
    const auto* source=reinterpret_cast<const mstudioattachment_t*>(reinterpret_cast<const char*>(header)+header->attachmentindex);
    PreparedWeapon next{view,player,header,index,{},attachments};
    for(unsigned i=0;i<unsigned(header->numattachments);++i)
    {
        Attachment candidate;candidate.bone=source[i].bone;
        std::copy_n(source[i].org,3,candidate.origin.begin());
        if(candidate.bone<0||candidate.bone>=header->numbones||!Finite(candidate.origin))return false;
        if(i<attachments)next.attachments[i]=candidate;
    }
    output=next;return true;
}
}
void InitializeGuestCofMuzzle() {InitializeGuestCofMuzzle(GoldCraftConnectionInterface());}
void InitializeGuestCofMuzzle(const GoldCraftConnectionAPI* provider) {
    if(thread&&!Owner())return;
    Clear();thread=GetCurrentThreadId();connection=nullptr;eventInstalled=false;generation=0;
    if(!provider||provider->size<sizeof(*provider)||provider->version!=1||!provider->generation||
       !engine.pfnHookEvent||!engine.pfnGetCvarPointer||!engine.pfnRegisterVariable)return;
    connection=provider;generation=provider->generation();
    cheapSmoke=engine.pfnGetCvarPointer("cof_cheapweaponsmoke");
    if(!cheapSmoke)cheapSmoke=engine.pfnRegisterVariable("cof_cheapweaponsmoke","0",FCVAR_ARCHIVE);
    engine.pfnHookEvent(GlockEvents[0].host,Event);eventInstalled=true;
}
bool PrepareGuestCofMuzzle() noexcept {
    if(!Current())return false;
    Clear();const auto active=generation,revision=serial,resources=GuestCofEffectsResourceSerial();
    if(!eventInstalled||!resources||!cheapSmoke||!studio.Mod_Extradata||
       !studio.GetModelByIndex||!engine.pEventAPI||!engine.pEventAPI->EV_FindModelIndex)return false;
    decltype(weapons) cached{};
    bool anyWeapon{};
    viewPassAvailable = studio.GetTimes != nullptr;
    if (viewPassAvailable)
    {
        auto* effects = GuestCofMuzzleEngine();
        if (!effects) return false;
        localEngine = *effects;
        localEngine.CL_CreateVisibleEntity = SubmitViewFlash;
    }
    for(const auto& group:FirearmResourceGroups)
    {
        const auto* definition=guest::cof::FindFirearm(group.identity);
        auto& slot=cached[static_cast<unsigned>(group.identity)];
        const bool valid = PrepareWeapon(slot,definition->viewModel.data(),definition->playerModel.data(),revision,
            group.identity==guest::cof::Firearm::Glock?2u:1u);
        if(!Current()||generation!=active||serial!=revision||resources!=GuestCofEffectsResourceSerial())return false;
        if(!valid) continue;
        anyWeapon|=slot.view!=nullptr;
    }
    if(!anyWeapon)return false;
    weapons=cached;
    preparedGeneration=active;effectResources=resources;prepared=true;return true;
}
void InvalidateGuestCofMuzzle() noexcept {if(Owner())Clear();}
void ShutdownGuestCofMuzzle() noexcept {
    if(!Owner())return;Clear();connection=nullptr;generation=0;eventInstalled=false;thread=0;
}
bool GuestCofMuzzleReady() noexcept {return Ready();}
bool GuestCofMuzzleReady(unsigned originalWeapon) noexcept
{
    const auto* definition=guest::cof::FindOriginalFirearm(int(originalWeapon));
    if(!definition||!Ready()||!GuestCofMuzzleModelsReady(originalWeapon))return false;
    const auto& weapon=weapons[static_cast<unsigned>(definition->identity)];
    return weapon.view&&weapon.player&&weapon.header;
}
bool GuestCofMuzzleWorldPending() noexcept {return latch.pending&&Ready();}
bool GuestCofMuzzleStudioEvent(const mstudioevent_s* event,const cl_entity_s* entity) noexcept {
    if(!event||event->event!=5001||!entity||!entity->model)return false;
    const guest::cof::FirearmDefinition* definition{};
    for(const auto& group:FirearmResourceGroups)
    {
        const auto* candidate=guest::cof::FindFirearm(group.identity);
        if(!std::strncmp(entity->model->name,candidate->viewModel.data(),sizeof(entity->model->name)))
        {definition=candidate;break;}
    }
    if(!definition)return false;
    const auto index=static_cast<unsigned>(definition->identity);
    if(!engine.GetViewModel||entity!=engine.GetViewModel())return false;
    if(!GuestCofMuzzleReady(unsigned(definition->originalId))||!GuestCofEffectsOwnsWeapon(static_cast<Weapon>(definition->originalId))||
       !GuestCofMainStudioView()||entity->model!=weapons[index].view)return true;
    Lifetime lifetime{serial,generation,effectResources};auto host=Host(lifetime);
    if (viewPassAvailable && GuestCofHasViewFlashRenderer())
    {
        viewFlash = {entity, entity->model, StudioFrame(), entity->curstate.sequence, false};
        host.engine = &localEngine;
    }
    if(definition->identity==guest::cof::Firearm::Revolver)
        RevolverMuzzle(host).Local(*entity,0,1.0F,cheapSmoke->value);
    else if(definition->identity==guest::cof::Firearm::TMP)
        TMPMuzzle(host).Local(*entity,0,1.0F,cheapSmoke->value);
    else if(definition->identity==guest::cof::Firearm::MP5)
        MP5Muzzle(host).Local(*entity,0,1.0F,cheapSmoke->value);
    else if(definition->identity==guest::cof::Firearm::M16)
        M16Muzzle(host).Local(*entity,0,1.0F,cheapSmoke->value);
    else if(definition->identity==guest::cof::Firearm::Famas)
        FamasMuzzle(host).Local(*entity,0,1.0F,cheapSmoke->value);
    else if(definition->identity==guest::cof::Firearm::G43)
        G43Muzzle(host).Local(*entity,0,1.0F,cheapSmoke->value);
    else if(definition->identity==guest::cof::Firearm::Shotgun)
        ShotgunMuzzle(host).Local(*entity,0,1.0F,cheapSmoke->value);
    else if(definition->identity==guest::cof::Firearm::Glock||definition->identity==guest::cof::Firearm::P345||
            definition->identity==guest::cof::Firearm::VP70)
        P345Muzzle(host).Local(*entity,0,1.0F,cheapSmoke->value);
    else return false;
    return true;
}
bool GuestCofViewFlashPending() noexcept { return viewFlash.queued; }

void ObserveGuestCofViewMuzzle(cl_entity_t* entity, model_t* model, const void* header,
                               const float (*bones)[3][4]) noexcept
{
    if (!viewFlash.queued || entity != viewFlash.entity || model != viewFlash.model ||
        !header || !bones) return;
    const auto* h = static_cast<const studiohdr_t*>(header);
    if (h->numattachments < 1 || h->attachmentindex < int(sizeof(*h)) ||
        h->attachmentindex > h->length - int(sizeof(mstudioattachment_t))) return;
    const auto* a = reinterpret_cast<const mstudioattachment_t*>(static_cast<const char*>(header) + h->attachmentindex);
    if (a->bone < 0 || a->bone >= h->numbones || a->bone >= MAXSTUDIOBONES) return;
    for (int axis = 0; axis < 3; ++axis)
    {
        const auto& row = bones[a->bone][axis];
        entity->attachment[0][axis] = ((a->org[0]*row[0] + a->org[1]*row[1]) + a->org[2]*row[2]) + row[3];
    }
}

void DrawGuestCofViewFlash(cl_entity_t* viewModel, int flags, int drawn) noexcept
{
    if (!viewFlash.queued || !(flags & STUDIO_RENDER) || viewModel != viewFlash.entity) return;
    const auto pending = viewFlash;
    viewFlash = {};
    if (!drawn || !Ready() || !viewPassAvailable || !GuestCofMainStudioView() ||
        viewModel->model != pending.model || viewModel->curstate.sequence != pending.sequence ||
        StudioFrame() != pending.frame) return;

    // The preview pass emits event 5001. Render its visual with the actual
    // viewmodel projection and pose, after the weapon has written its depth.
    // The original event still places lights and smoke at the world attachment.
    std::copy_n(viewModel->attachment[0], 3, localFlash.origin);
    std::copy_n(localFlash.origin, 3, localFlash.curstate.origin);
    std::copy_n(localFlash.angles, 3, localFlash.curstate.angles);
    // A snapshot copied from the player must not interpolate a standalone flash
    // against the player's previous network position or merge its bones.
    localFlash.curstate.movetype = MOVETYPE_NONE;
    localFlash.curstate.aiment = 0;
    localFlash.index = 0;
    DrawGuestCofViewEntity(localFlash, *viewModel);
}

void GuestCofMuzzleWorldPoints(const cl_entity_s* entity,const model_s* model,const void* header,
                              const float (*bones)[3][4]) noexcept {
    // Native CS retains the player render model while merging the active P
    // header/bones (1004D177..1004D19C). Both current identities are required.
    if(!Ready()||!latch.pending)return;
    const auto* definition=guest::cof::FindOriginalFirearm(latch.type);
    if(!definition)return;
    const int type=latch.type;const auto& weapon=weapons[static_cast<unsigned>(definition->identity)];
    if(!weapon.header||!GuestCofMainStudioView()||!entity||!entity->player||!model||
       (model!=weapon.player&&model!=entity->model)||header!=weapon.header||!bones||
       entity->curstate.weaponmodel!=weapon.playerIndex||!P345Muzzle::Take(latch,entity->index))return;
    std::array<std::array<float,3>,2> world{};
    for(unsigned i=0;i<weapon.attachmentCount;++i)for(unsigned axis=0;axis<3;++axis) {
        const auto& a=weapon.attachments[i];const auto& m=bones[a.bone][axis];
        world[i][axis]=((a.origin[0]*m[0]+a.origin[1]*m[1])+a.origin[2]*m[2])+m[3];
    }
    Lifetime lifetime{serial,generation,effectResources};
    if(type==3)GlockMuzzle(Host(lifetime)).World(world[0],world[1],latch.eventVector,1.0F);
    else if(type==21)RevolverMuzzle(Host(lifetime)).World(world[0],1.0F);
    else if(type==14)TMPMuzzle(Host(lifetime)).World(world[0],1.0F);
    else if(type==27)MP5Muzzle(Host(lifetime)).World(world[0],1.0F);
    else if(type==9)M16Muzzle(Host(lifetime)).World(world[0],1.0F);
    else if(type==26)G43Muzzle(Host(lifetime)).World(world[0],1.0F);
    else if(type==4)ShotgunMuzzle(Host(lifetime)).World(world[0],1.0F);
    else if(type==7||type==19||type==23)P345Muzzle(Host(lifetime)).World(world[0],1.0F);
}
}
