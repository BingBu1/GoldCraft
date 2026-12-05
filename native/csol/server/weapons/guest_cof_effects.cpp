// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "ammo_registry.h"
#include "guest_cof_effects.hpp"
#include "guest_cof_recoil.hpp"
#include "weapons.h"
#include "native/guest/cof/catalog.hpp"
#include "native/guest/cof/particle_protocol.hpp"
#include "native/guest/cof/server/control_dispatch.hpp"
#include "native/guest/cof/server/effects_dispatch.hpp"
#include "native/guest/cof/server/engine_message.hpp"
#include "native/guest/cof/server/screen_shake.hpp"
#include "native/guest/cof/server/crosshair_dispatch.hpp"
#include <cmath>
#include <limits>
#include <bit>
#include <algorithm>

namespace csol::server::cof
{
using namespace guest::cof;
using namespace guest::cof::server;
namespace
{
constexpr std::uint32_t Bit(GlockEffect kind) noexcept { return 1u << static_cast<unsigned>(kind); }
unsigned Slot(CBasePlayer& player) noexcept
{
    if (!g_engfuncs.pfnIndexOfEdict || !player.pev) return 0;
    const int index = ENTINDEX(player.edict());
    return index > 0 && index < static_cast<int>(GlockOwnerRuntime::SlotCount) ? unsigned(index) : 0;
}
bool Sent(WeaponEffectStatus status) noexcept { return status == WeaponEffectStatus::Issued; }
bool MessageId(int id) noexcept { return id >= 64 && id <= 255; }
unsigned OriginalWeapon(const CBasePlayerWeapon& item) noexcept
{
    if(item.m_iId==Pistols[0].hostId&&dynamic_cast<const GlockWeapon*>(&item))return 3;
    if(item.m_iId==Pistols[1].hostId&&dynamic_cast<const P345Weapon*>(&item))return 7;
    if(item.m_iId==Pistols[2].hostId&&dynamic_cast<const RevolverWeapon*>(&item))return 21;
    if(item.m_iId==Pistols[3].hostId&&dynamic_cast<const VP70Weapon*>(&item))return 19;
    if(item.m_iId==TMPHostId&&dynamic_cast<const TMPWeapon*>(&item))return 14;
    if(item.m_iId==MP5HostId&&dynamic_cast<const MP5Weapon*>(&item))return 27;
    if(item.m_iId==M16HostId&&dynamic_cast<const M16Weapon*>(&item))return 9;
    if(item.m_iId==G43HostId&&dynamic_cast<const G43Weapon*>(&item))return 26;
    if(item.m_iId==FamasHostId&&dynamic_cast<const FamasWeapon*>(&item))return 23;
    if(item.m_iId==ShotgunHostId&&dynamic_cast<const ShotgunWeapon*>(&item))return 4;
    return 0;
}
float Spread(const CBasePlayerWeapon& item) noexcept
{
    if(item.m_iId==M16HostId)
    {
        if(auto* weapon=dynamic_cast<const M16Weapon*>(&item))return weapon->Spread().scalar;
        return -1;
    }
    if(item.m_iId==FamasHostId)
    {
        if(auto* weapon=dynamic_cast<const FamasWeapon*>(&item))return weapon->Spread().scalar;
        return -1;
    }
    if(item.m_iId==G43HostId)
    {
        if(auto* weapon=dynamic_cast<const G43Weapon*>(&item))return weapon->Spread().scalar;
        return -1;
    }
    if(auto* weapon=dynamic_cast<const GlockWeapon*>(&item))return weapon->Spread().scalar;
    if(auto* weapon=dynamic_cast<const P345Weapon*>(&item))return weapon->Spread().scalar;
    if(auto* weapon=dynamic_cast<const RevolverWeapon*>(&item))return weapon->Spread().scalar;
    if(auto* weapon=dynamic_cast<const VP70Weapon*>(&item))return weapon->Spread().scalar;
    if(auto* weapon=dynamic_cast<const TMPWeapon*>(&item))return weapon->Spread().scalar;
    if(auto* weapon=dynamic_cast<const MP5Weapon*>(&item))return weapon->Spread().scalar;
    if(auto* weapon=dynamic_cast<const ShotgunWeapon*>(&item))return weapon->Spread().scalar;
    return -1;
}
}

struct GlockEffects::Lease
{
    GlockEffects& effects;
    const OwnerBinding binding;
    CBasePlayer& player;
    CBasePlayerWeapon& weapon;
    edict_t *owner, *item;
    const int ownerSerial, itemSerial;
    std::optional<float> revolverAngle{};
    std::optional<bool> m16Burst{};
};
bool GlockEffects::Active(void* context) noexcept
{
    auto& call = *static_cast<Lease*>(context);
    return call.effects.Current() && call.binding.runtime && call.binding.runtime->Current(call.binding) &&
        call.owner && !call.owner->free && call.owner->serialnumber == call.ownerSerial &&
        call.owner->pvPrivateData == &call.player && call.player.pev == &call.owner->v &&
        call.item && !call.item->free && call.item->serialnumber == call.itemSerial &&
        call.item->pvPrivateData == &call.weapon && call.weapon.pev == &call.item->v &&
        call.weapon.m_pPlayer == &call.player && call.effects.Current();
}
bool GlockEffects::Current() const noexcept
{
    const auto call = authority_;
    return call.current && call.generation && call.current(call.context) &&
        authority_.context == call.context && authority_.current == call.current &&
        authority_.generation == call.generation;
}
void GlockEffects::EndMap() noexcept
{
    // Do not clear storage while a synchronous sender holds this map object.
    // Revocation alone makes every existing stack lease fail its next check.
    authority_ = {};
}
bool GlockEffects::Prepare(ResourceAuthority authority, const GlockResources& resources,
    GlockEffectPolicy policy) noexcept
{
    if (Current() && authority_.generation == authority.generation) return false;
    EndMap();
    if (!authority.current || !authority.generation || resources.generation != authority.generation ||
        !policy.nativeMultiplayer || !policy.noCustomClothing || !g_engfuncs.pfnRegUserMsg ||
        !authority.current(authority.context)) return false;
    authority_ = authority; policy_ = policy; resources_ = resources; clients_ = {};
    const PlaySfxCall call{this, [](void* p) noexcept { return static_cast<GlockEffects*>(p)->Current(); }};
    presentation_ = RegisterPresentationMessage(call);
    if (!Current() || !MessageId(presentation_)) return false;
    sound_ = RegisterPlaySfxMessage(call);
    if (!Current() || !MessageId(sound_)) return false;
    control_ = RegisterControlMessage({call.context, call.current});
    if (!Current() || !MessageId(control_)) return false;
    particle_ = REG_USER_MSG(ParticleMessage, -1);
    if (!Current() || !MessageId(particle_)) return false;
    decal_ = REG_USER_MSG(guest::cof::resources::CustomDecalMessage, 18);
    if (!Current() || !MessageId(decal_)) return false;
    shake_ = REG_USER_MSG("ScreenShake", 6);
    if(!Current()||!MessageId(shake_))return false;
    crosshair_=REG_USER_MSG(CrosshairMessage,CrosshairBytes);
    if(!Current()||!MessageId(crosshair_))return false;
    ammoX_=REG_USER_MSG("AmmoX",2);
    return Current()&&MessageId(ammoX_);
}
std::uint32_t GlockEffects::Capabilities() const noexcept
{
    if (!Current()) return 0;
    std::uint32_t result = Bit(GlockEffect::Recoil) | Bit(GlockEffect::Shake) | Bit(GlockEffect::ShotState);
    if (policy_.nativeMultiplayer && policy_.noCustomClothing)
        result |= Bit(GlockEffect::DeployPrelude) | Bit(GlockEffect::FirstDraw) | Bit(GlockEffect::Tutorial);
    if (g_engfuncs.pfnMessageBegin && g_engfuncs.pfnMessageEnd && g_engfuncs.pfnWriteByte &&
        g_engfuncs.pfnGetPlayerUserId && g_engfuncs.pfnInfoKeyValue && g_engfuncs.pfnGetInfoKeyBuffer)
        result |= Bit(GlockEffect::InventoryChanged) | Bit(GlockEffect::ReserveHud) | Bit(GlockEffect::ViewAnimation);
    if (MessageId(presentation_)) result |= Bit(GlockEffect::Aim);
    if (MessageId(control_))
        result |= Bit(GlockEffect::DeployReset) | Bit(GlockEffect::Body);
    if (MessageId(particle_)) result |= Bit(GlockEffect::Gunsmoke);
    if (MessageId(sound_)) result |= Bit(GlockEffect::FireSound);
    if (resources_.events[0] && g_engfuncs.pfnPlaybackEvent && g_engfuncs.pfnIndexOfEdict)
        result |= Bit(GlockEffect::FireEvent);
    return result;
}
bool GlockEffects::FillPrepared(const GlockResources& resources, GlockPrepared& prepared) noexcept
{
    if (!Current() || resources.generation != authority_.generation ||
        resources.events != resources_.events) return false;
    prepared.ballistics.customDecalMessage = decal_;
    prepared.melee.shakeMessage = shake_;
    prepared.melee.recoil = MeleeRecoil;
    prepared.melee.context = this;
    prepared.world = MeleeWorld::Multiplayer;
    prepared.particleReady = MessageId(particle_);
    prepared.deployPreludeReady = policy_.nativeMultiplayer && policy_.noCustomClothing;
    return Current();
}
std::uint32_t GlockEffects::P345Capabilities() const noexcept
{
    constexpr auto mask=(1u<<static_cast<unsigned>(P345Effect::Count))-1;
    auto result=Capabilities()&mask;
    if(Current()&&g_engfuncs.pfnMessageBegin&&g_engfuncs.pfnMessageEnd&&g_engfuncs.pfnWriteByte&&
        g_engfuncs.pfnWriteCoord&&g_engfuncs.pfnWriteAngle&&g_engfuncs.pfnWriteShort)
        result|=1u<<static_cast<unsigned>(P345Effect::Shell);
    return result;
}
bool GlockEffects::FillPrepared(const P345Resources& resources,P345Prepared& prepared) noexcept
{
    if(!Current()||resources.generation!=authority_.generation||resources.events!=resources_.events)return false;
    prepared.ballistics.customDecalMessage=decal_;
    prepared.melee.shakeMessage = shake_;
    prepared.melee.recoil = MeleeRecoil;
    prepared.melee.context = this;
    prepared.world=MeleeWorld::Multiplayer;prepared.particleReady=MessageId(particle_);
    prepared.deployPreludeReady=policy_.nativeMultiplayer&&policy_.noCustomClothing;
    return Current();
}
std::uint32_t GlockEffects::VP70Capabilities() const noexcept
{
    if(!Current())return 0;
    auto result=P345Capabilities()&~(1u<<unsigned(VP70Effect::FireSound));
    if(policy_.nativeMultiplayer&&policy_.noCustomClothing)
        result|=1u<<unsigned(VP70Effect::FirstDraw);
    return Current()?result:0;
}
bool GlockEffects::FillPrepared(const VP70Resources& resources,VP70Prepared& prepared) noexcept
{
    if(!Current()||resources.generation!=authority_.generation||resources.events!=resources_.events)return false;
    prepared.ballistics.customDecalMessage=decal_;
    prepared.melee.shakeMessage = shake_;
    prepared.melee.recoil = MeleeRecoil;
    prepared.melee.context = this;
    prepared.world=MeleeWorld::Multiplayer;prepared.particleReady=MessageId(particle_);
    prepared.deployPreludeReady=policy_.nativeMultiplayer&&policy_.noCustomClothing;
    return Current();
}
std::uint32_t GlockEffects::TMPCapabilities() const noexcept
{
    if(!Current())return 0;
    constexpr auto common=(1u<<unsigned(TMPEffect::FirstDraw))-1u;
    auto result=P345Capabilities()&common&~(1u<<unsigned(TMPEffect::FireSound));
    if(policy_.nativeMultiplayer&&policy_.noCustomClothing)result|=1u<<unsigned(TMPEffect::FirstDraw);
    if(MessageId(particle_))result|=1u<<unsigned(TMPEffect::KillLocalParticles);
    return Current()?result:0;
}
bool GlockEffects::FillPrepared(const TMPResources& resources,TMPPrepared& prepared) noexcept
{
    if(!Current()||resources.generation!=authority_.generation||resources.events!=resources_.events)return false;
    prepared.ballistics.customDecalMessage=decal_;
    prepared.melee.shakeMessage = shake_;
    prepared.melee.recoil = MeleeRecoil;
    prepared.melee.context = this;
    prepared.world=MeleeWorld::Multiplayer;prepared.particleReady=MessageId(particle_);
    prepared.deployPreludeReady=policy_.nativeMultiplayer&&policy_.noCustomClothing;
    return Current();
}
std::uint32_t GlockEffects::MP5Capabilities() const noexcept
{
    return TMPCapabilities()&~(1u<<unsigned(TMPEffect::FirstDraw));
}
bool GlockEffects::FillPrepared(const MP5Resources& resources,TMPPrepared& prepared) noexcept
{
    if(!Current()||resources.generation!=authority_.generation||resources.events!=resources_.events)return false;
    prepared.ballistics.customDecalMessage=decal_;
    prepared.melee.shakeMessage = shake_;
    prepared.melee.recoil = MeleeRecoil;
    prepared.melee.context = this;
    prepared.world=MeleeWorld::Multiplayer;prepared.particleReady=MessageId(particle_);
    prepared.deployPreludeReady=policy_.nativeMultiplayer&&policy_.noCustomClothing;
    return Current();
}
std::uint32_t GlockEffects::M16Capabilities() const noexcept
{
    constexpr auto common=(1u<<unsigned(M16Effect::Count))-1u;
    return P345Capabilities()&common&~(1u<<unsigned(M16Effect::FireSound));
}
bool GlockEffects::FillPrepared(const M16Resources& resources,M16Prepared& prepared) noexcept
{
    if(!Current()||resources.generation!=authority_.generation||resources.events!=resources_.events)return false;
    prepared.ballistics.customDecalMessage=decal_;
    prepared.world=MeleeWorld::Multiplayer;prepared.particleReady=MessageId(particle_);
    prepared.deployPreludeReady=policy_.nativeMultiplayer&&policy_.noCustomClothing;
    // Original long-gun pushback belongs to its independent player-life owner.
    return Current();
}
std::uint32_t GlockEffects::G43Capabilities() const noexcept
{
    if(!Current())return 0;
    constexpr auto common=(1u<<unsigned(G43Effect::CameraZoom))-1u;
    auto result=P345Capabilities()&common&~(1u<<unsigned(G43Effect::FireSound));
    if(MessageId(presentation_))result|=1u<<unsigned(G43Effect::CameraZoom);
    return Current()?result:0;
}
bool GlockEffects::FillPrepared(const G43Resources& resources,G43Prepared& prepared) noexcept
{
    if(!Current()||resources.generation!=authority_.generation||resources.events!=resources_.events)return false;
    prepared.ballistics.customDecalMessage=decal_;
    prepared.world=MeleeWorld::Multiplayer;prepared.particleReady=MessageId(particle_);
    prepared.deployPreludeReady=policy_.nativeMultiplayer&&policy_.noCustomClothing;
    return Current();
}
std::uint32_t GlockEffects::ShotgunCapabilities() const noexcept
{
    if(!Current())return 0;
    const auto common=P345Capabilities();
    auto result=common&((1u<<unsigned(ShotgunEffect::PickupSound))-1u)&~Bit(GlockEffect::FireSound);
    // 870 has no ShotLatch: its remaining common effect indices shift by one.
    result|=(common&(Bit(GlockEffect::PickupSound)|Bit(GlockEffect::DeployReset)|
        Bit(GlockEffect::Sleeve)|Bit(GlockEffect::AmmoPickupSound)))>>1u;
    if(MessageId(presentation_))result|=1u<<unsigned(ShotgunEffect::CameraZoom);
    return Current()?result:0;
}
bool GlockEffects::FillPrepared(const ShotgunResources& resources,ShotgunPrepared& prepared) noexcept
{
    if(!Current()||resources.generation!=authority_.generation||resources.events!=resources_.events)return false;
    prepared.ballistics.customDecalMessage=decal_;
    prepared.world=MeleeWorld::Multiplayer;prepared.particleReady=MessageId(particle_);
    prepared.deployPreludeReady=policy_.nativeMultiplayer&&policy_.noCustomClothing;
    return Current();
}
std::uint32_t GlockEffects::RevolverCapabilities(const RevolverResources& resources) const noexcept
{
    if(!Current()||resources.generation!=authority_.generation||
        resources.events[0]!=resources_.events[0]||resources.events[1]!=resources_.events[1])return 0;
    auto result=Capabilities()&((1u<<static_cast<unsigned>(RevolverEffect::ReloadStage))-1u);
    if(resources.events[2]&&g_engfuncs.pfnPlaybackEvent)
        result|=1u<<static_cast<unsigned>(RevolverEffect::EjectEvent);
    if(MessageId(ammoX_)&&g_engfuncs.pfnMessageBegin&&g_engfuncs.pfnMessageEnd&&g_engfuncs.pfnWriteByte)
        result|=1u<<static_cast<unsigned>(RevolverEffect::AmmoX);
    if(MessageId(presentation_))result|=1u<<static_cast<unsigned>(RevolverEffect::Cylinder);
    if(policy_.nativeRevolverReload)result|=1u<<static_cast<unsigned>(RevolverEffect::ReloadStage);
    return result;
}
bool GlockEffects::FillPrepared(const RevolverResources& resources,RevolverPrepared& prepared) noexcept
{
    const auto capabilities=RevolverCapabilities(resources);
    if(!capabilities)return false;
    prepared.ballistics.customDecalMessage=decal_;
    prepared.melee.shakeMessage = shake_;
    prepared.melee.recoil = MeleeRecoil;
    prepared.melee.context = this;
    prepared.world=MeleeWorld::Multiplayer;prepared.particleReady=MessageId(particle_);
    prepared.deployPreludeReady=policy_.nativeMultiplayer&&policy_.noCustomClothing;
    prepared.cylinderReady=(capabilities&(1u<<unsigned(RevolverEffect::Cylinder)))!=0;
    prepared.ejectEventReady=(capabilities&(1u<<unsigned(RevolverEffect::EjectEvent)))!=0;
    prepared.ammoXReady=(capabilities&(1u<<unsigned(RevolverEffect::AmmoX)))!=0;
    prepared.reloadStagesReady=(capabilities&(1u<<unsigned(RevolverEffect::ReloadStage)))!=0;
    return Current();
}
void GlockEffects::MeleeRecoil(void* context, CBasePlayer& player, const Vector& impulse) noexcept
{
    auto& self = *static_cast<GlockEffects*>(context);
    if (!self.Current() || !player.pev || !player.m_pActiveItem) return;
    auto* weapon = dynamic_cast<CBasePlayerWeapon*>(player.m_pActiveItem);
    if (!weapon || !OriginalWeapon(*weapon) || weapon->m_pPlayer != &player) return;
    const EHANDLE owner(&player), item(weapon);
    struct Call { GlockEffects& map; const EHANDLE& owner; const EHANDLE& item; CBasePlayer& player; CBasePlayerWeapon& weapon; };
    Call state{self, owner, item, player, *weapon};
    const PlaySfxCall call{&state, [](void* p) noexcept {
        auto& c = *static_cast<Call*>(p);
        return c.map.Current() && c.owner.Get<CBasePlayer>() == &c.player &&
            c.item.Get<CBasePlayerWeapon>() == &c.weapon && c.player.m_pActiveItem == &c.weapon &&
            c.weapon.m_pPlayer == &c.player && c.player.IsAlive();
    }};
    CooperativeViewRecoil(player, impulse, self.resources_.events[1], call);
}
bool GlockEffects::Presentation(Lease& lease, bool enabled, int fov, float speed,bool skipIdentical) noexcept
{
    if(!Active(&lease))return false;
    const auto original=OriginalWeapon(lease.weapon);
    if (!std::isfinite(speed) || speed < 0 || speed > 4095 ||
        !original || (original==21)!=lease.revolverAngle.has_value() ||
        (original==9)!=lease.m16Burst.has_value() ||
        (enabled && (fov < 1 || fov > 179))) return false;
    const auto slot = Slot(lease.player);
    if (!slot || lease.binding.map > UINT32_MAX || lease.binding.life > UINT32_MAX) return false;
    auto& client = clients_[slot];
    const bool instance = !client.active || client.key.sessionEpoch != lease.binding.map ||
        client.key.lifeEpoch != lease.binding.life || client.weapon.Get<CBasePlayerWeapon>() != &lease.weapon ||
        client.ownerSerial != lease.ownerSerial || client.model != lease.binding.model;
    if ((instance && client.nextInstance == UINT32_MAX) || client.revision == UINT32_MAX) return false;
    const AuthorityKey key{static_cast<std::uint32_t>(lease.binding.map),
        static_cast<std::uint32_t>(lease.binding.life), instance ? client.nextInstance + 1 : client.key.generation};
    const auto fovMode=static_cast<std::uint16_t>(enabled?fov:0);
    const auto zoomSpeed=static_cast<std::int16_t>(speed*8.0F);
    const bool sameAngle=client.revolverAngle.has_value()==lease.revolverAngle.has_value()&&
        (!client.revolverAngle||std::bit_cast<std::uint32_t>(*client.revolverAngle)==
            std::bit_cast<std::uint32_t>(*lease.revolverAngle));
    if(skipIdentical&&!instance&&client.delivered&&client.aimEnabled==enabled&&client.fovMode==fovMode&&
        client.zoomSpeedEighths==zoomSpeed&&sameAngle&&client.m16Burst==lease.m16Burst)
        return Active(&lease);
    const PresentationState state{key, client.revision + 1, static_cast<std::uint8_t>(original), enabled,
        fovMode,zoomSpeed,lease.revolverAngle,lease.m16Burst};
    // Commit counters before the engine call so reentrant sends cannot reuse a
    // revision. A retired scope never publishes this row into another map.
    client.key = key; client.revision = state.revision; client.nextInstance = key.generation;
    client.weapon = &lease.weapon; client.ownerSerial = lease.ownerSerial; client.active = true;
    client.model = lease.binding.model;
    client.aimEnabled=enabled;client.fovMode=fovMode;client.zoomSpeedEighths=zoomSpeed;
    client.revolverAngle=lease.revolverAngle;client.m16Burst=lease.m16Burst;client.binding=lease.binding;
    client.delivered=client.releasePending=false;
    const bool sent=Sent(SendPresentationState(lease.player,state,presentation_,{&lease,Active}))&&Active(&lease);
    if(sent&&client.active&&client.key==state.key&&client.revision==state.revision)client.delivered=true;
    return sent;
}
bool GlockEffects::Release(CBasePlayer& player, const PlaySfxCall& call) noexcept
{
    const auto slot = Slot(player);
    if (!slot || !call.current || !call.current(call.context)) return false;
    auto& client = clients_[slot];
    if (!client.active&&!client.releasePending) return true;
    if (client.ownerSerial != player.edict()->serialnumber || client.revision == UINT32_MAX) return false;
    const PresentationState state{client.key, client.revision + 1, 0, false, 0, 0};
    client.revision = state.revision; client.active = false; client.weapon = nullptr;client.revolverAngle.reset();
    client.m16Burst.reset();client.binding={};client.delivered=false;client.releasePending=true;
    const bool sent=Sent(SendPresentationState(player,state,presentation_,call));
    if(sent&&!client.active&&client.key==state.key&&client.revision==state.revision)
    {client.releasePending=false;client.delivered=true;}
    return sent;
}
bool GlockEffects::SynchronizeSelection(CBasePlayer& player) noexcept
{
    if (!Current() || !player.pev) return false;
    const EHANDLE owner(&player);
    struct Call { GlockEffects& map; CBasePlayer& player; const EHANDLE& entity; } state{*this, player, owner};
    const PlaySfxCall call{&state, [](void* p) noexcept {
        auto& c = *static_cast<Call*>(p);
        return c.map.Current() && c.entity.Get<CBasePlayer>() == &c.player;
    }};
    if (!call.current(call.context)) return false;
    auto* item = player.IsAlive() ? dynamic_cast<CBasePlayerWeapon*>(player.m_pActiveItem) : nullptr;
    const auto original=item?OriginalWeapon(*item):0;
    if(!original)return Release(player,call);
    if(item->m_pPlayer!=&player)return false;
    RecoverFirearmRecoil(*item, player.pev->button, gpGlobals->time);
    if(original!=9)return true;
    const auto slot=Slot(player);if(!slot)return false;
    auto& client=clients_[slot];
    if(!client.active||client.weapon.Get<CBasePlayerWeapon>()!=item||client.ownerSerial!=player.edict()->serialnumber)
        return false;
    auto* m16=static_cast<M16Weapon*>(item);
    auto* entity=item->edict();if(!entity)return false;
    Lease lease{*this,client.binding,player,*item,player.edict(),entity,
        player.edict()->serialnumber,entity->serialnumber,{},m16->BurstMode()};
    return Presentation(lease,client.aimEnabled,client.fovMode,client.zoomSpeedEighths*.125F,true);
}
bool GlockEffects::RetirePlayer(CBasePlayer& player) noexcept
{
    if (!Current() || !player.pev) return false;
    const EHANDLE entity(&player);
    struct Call { GlockEffects& map; CBasePlayer& player; const EHANDLE& entity; } state{*this, player, entity};
    return Release(player, {&state, [](void* p) noexcept {
        auto& c = *static_cast<Call*>(p);
        return c.map.Current() && c.entity.Get<CBasePlayer>() == &c.player;
    }});
}
bool GlockEffects::CrosshairSnapshot(CBasePlayer& player,const PlaySfxCall& authority) noexcept
{
    const auto source=authority;
    if(!source.current||!source.current(source.context)||!Current())return false;
    const auto slot=Slot(player);
    if(!slot||!source.current(source.context)||!Current())return false;
    auto& client=clients_[slot];
    auto* item=client.weapon.Get<CBasePlayerWeapon>();
    if(!client.active||!item||!OriginalWeapon(*item)||player.m_pActiveItem!=item||item->m_pPlayer!=&player||
       client.ownerSerial!=player.edict()->serialnumber||client.snapshotSequence==UINT32_MAX)return false;
    const EHANDLE owner(&player),weapon(item);
    const auto key=client.key;const auto revision=client.revision;
    struct Call
    {
        GlockEffects& effects;const PlaySfxCall source;const EHANDLE& owner;const EHANDLE& weapon;
        CBasePlayer& player;CBasePlayerWeapon& item;Client& client;AuthorityKey key;std::uint32_t revision;
    } state{*this,source,owner,weapon,player,*item,client,key,revision};
    const auto current=[](void* value) noexcept {
        auto& c=*static_cast<Call*>(value);
        return c.source.current(c.source.context)&&c.effects.Current()&&c.client.active&&
            c.client.key==c.key&&c.client.revision==c.revision&&c.owner.Get<CBasePlayer>()==&c.player&&
            c.weapon.Get<CBasePlayerWeapon>()==&c.item&&c.player.m_pActiveItem==&c.item&&c.item.m_pPlayer==&c.player;
    };
    if(!current(&state))return false;
    std::uint8_t scalar{};
    if(!QuantizeCrosshair(Spread(*item),scalar)||!current(&state))return false;
    const guest::cof::CrosshairSnapshot snapshot{key,revision,++client.snapshotSequence,scalar};
    return SendCrosshairSnapshot(player,snapshot,crosshair_,{&state,current})==CrosshairSend::Sent;
}
bool GlockEffects::Dispatch(const GlockResources& resources, const OwnerBinding& binding,
    CBasePlayer& player, CBasePlayerWeapon& weapon, const GlockEvent& event) noexcept
{
    return DispatchWeapon({resources.generation,resources.viewModelString,resources.events,resources.models[unsigned(GlockModel::Shell)]},binding,player,weapon,
        event,3,GlockLocalWaves[6].original,Capabilities());
}
bool GlockEffects::Dispatch(const P345Resources& resources,const OwnerBinding& binding,
    CBasePlayer& player,CBasePlayerWeapon& weapon,const P345Event& event) noexcept
{
    constexpr std::array mapping{GlockEffect::DeployPrelude,GlockEffect::ReserveHud,GlockEffect::InventoryChanged,
        GlockEffect::ViewAnimation,GlockEffect::EmptyClick,GlockEffect::Shell,GlockEffect::Gunsmoke,
        GlockEffect::FireEvent,GlockEffect::Recoil,GlockEffect::Shake,GlockEffect::Aim,GlockEffect::FireSound,
        GlockEffect::ShotState,GlockEffect::ShotLatch,GlockEffect::PickupSound,GlockEffect::DeployReset,
        GlockEffect::Sleeve,GlockEffect::AmmoPickupSound};
    static_assert(mapping.size()==static_cast<unsigned>(P345Effect::Count));
    static_assert([&]{for(unsigned i=0;i<mapping.size();++i)if(static_cast<unsigned>(mapping[i])!=i)return false;return true;}());
    const auto index=static_cast<unsigned>(event.kind);if(index>=mapping.size())return false;
    const GlockEvent translated{mapping[index],event.first,event.second,event.a,event.b,event.c,
        event.value,event.other,event.enabled,event.modelString};
    return DispatchWeapon({resources.generation,resources.viewModelString,resources.events,resources.models[unsigned(P345Model::Shell)]},binding,player,weapon,
        translated,7,P345LocalWaves[6].original,P345Capabilities());
}
bool GlockEffects::FillPrepared(const FamasResources& resources,FamasPrepared& prepared) noexcept
{
    if (!Current() || resources.generation!=authority_.generation) return false;
    prepared.ballistics.customDecalMessage=decal_;
    prepared.world=MeleeWorld::Multiplayer;
    return true;
}
bool GlockEffects::Dispatch(const FamasResources& resources,const OwnerBinding& binding,
    CBasePlayer& player,CBasePlayerWeapon& weapon,const FamasEvent& event) noexcept
{
    using namespace guest::cof::resources;
    if(!Current() || resources.generation!=authority_.generation || OriginalWeapon(weapon)!=23 ||
        !player.pev || !weapon.pev) return false;
    auto* owner=player.edict(); auto* item=weapon.edict();
    if (!owner || !item) return false;
    Lease lease{*this,binding,player,weapon,owner,item,owner->serialnumber,item->serialnumber};
    if (!Active(&lease)) return false;
    const PlaySfxCall call{&lease,Active};
    switch (event.kind)
    {
    case FamasEffect::FirstDrawSound:
        if (!resources.Ready(FamasResourcePart::FirstDraw) || !g_engfuncs.pfnEmitSound ||
            event.value!=CHAN_VOICE || event.other!=PITCH_NORM || event.a!=1 || event.b!=.8F) return false;
        EMIT_SOUND_DYN2(owner,CHAN_VOICE,FamasSounds[unsigned(FamasSound::FirstDraw)].host,event.a,event.b,0,event.other);
        return Active(&lease);
    case FamasEffect::FirstDrawSubtitle:
        return false; // Original subtitle renderer is not present in this host.
    case FamasEffect::HolsterPresentation:
    {
        const auto& client=clients_[binding.slot];
        if (client.active && client.weapon.Get<CBasePlayerWeapon>()!=&weapon) return false;
        return Release(player,call);
    }
    case FamasEffect::Aim:
        return Presentation(lease,event.enabled,event.value,clients_[binding.slot].zoomSpeedEighths*.125F);
    case FamasEffect::CameraZoom:
    {
        const auto& client=clients_[binding.slot];
        if (event.a!=350 || event.value || event.enabled || !client.active ||
            client.weapon.Get<CBasePlayerWeapon>()!=&weapon || client.key.sessionEpoch!=binding.map ||
            client.key.lifeEpoch!=binding.life || client.model!=binding.model) return false;
        return Presentation(lease,client.aimEnabled,client.fovMode,event.a);
    }
    case FamasEffect::FireSound:
        if (event.value!=0 || event.other!=1 || !event.enabled || !resources.Ready(FamasResourcePart::LegacyFire)) return false;
        return SendPlaySfx(player,{FamasLocalWaves[0].original,event.first,0,1,true,PlaySfxRules::Cooperative},
            sound_,call).status==PlaySfxStatus::Sent && Active(&lease);
    default:
        break;
    }
    constexpr std::array mapping{GlockEffect::DeployPrelude,GlockEffect::ReserveHud,GlockEffect::InventoryChanged,
        GlockEffect::ViewAnimation,GlockEffect::EmptyClick,GlockEffect::Shell,GlockEffect::Gunsmoke,
        GlockEffect::FireEvent,GlockEffect::Recoil,GlockEffect::Shake,GlockEffect::Aim,GlockEffect::FireSound,
        GlockEffect::ShotState,GlockEffect::ShotLatch,GlockEffect::PickupSound,GlockEffect::DeployReset,
        GlockEffect::Sleeve,GlockEffect::AmmoPickupSound};
    static_assert(mapping.size()==unsigned(FamasEffect::CameraZoom));
    const auto index=unsigned(event.kind);
    if (index>=mapping.size()) return false;
    const GlockEvent translated{mapping[index],event.first,event.second,event.a,event.b,event.c,
        event.value,event.other,event.enabled,event.modelString};
    return DispatchWeapon({resources.generation,resources.viewModelString,resources_.events,
        resources.models[unsigned(FamasModel::Shell)]},binding,player,weapon,translated,23,nullptr,P345Capabilities());
}
bool GlockEffects::Dispatch(const M16Resources& resources,const OwnerBinding& binding,
    CBasePlayer& player,CBasePlayerWeapon& weapon,const M16Event& event) noexcept
{
    constexpr std::array mapping{GlockEffect::DeployPrelude,GlockEffect::ReserveHud,GlockEffect::InventoryChanged,
        GlockEffect::ViewAnimation,GlockEffect::EmptyClick,GlockEffect::Shell,GlockEffect::Gunsmoke,
        GlockEffect::FireEvent,GlockEffect::Recoil,GlockEffect::Shake,GlockEffect::Aim,GlockEffect::FireSound,
        GlockEffect::ShotState,GlockEffect::ShotLatch,GlockEffect::PickupSound,GlockEffect::DeployReset,
        GlockEffect::Sleeve,GlockEffect::AmmoPickupSound};
    static_assert(mapping.size()==unsigned(M16Effect::Count));
    static_assert([&]{for(unsigned i=0;i<mapping.size();++i)if(unsigned(mapping[i])!=i)return false;return true;}());
    const auto index=unsigned(event.kind);if(index>=mapping.size()||OriginalWeapon(weapon)!=9)return false;
    const auto& m16=static_cast<const M16Weapon&>(weapon);
    const GlockEvent translated{mapping[index],event.first,event.second,event.a,event.b,event.c,
        event.value,event.other,event.enabled,event.modelString};
    return DispatchWeapon({resources.generation,resources.viewModelString,resources.events,
        resources.models[unsigned(M16Model::Shell)]},binding,player,weapon,translated,9,nullptr,
        M16Capabilities(),{},m16.BurstMode());
}
bool GlockEffects::Dispatch(const G43Resources& resources,const OwnerBinding& binding,
    CBasePlayer& player,CBasePlayerWeapon& weapon,const G43Event& event) noexcept
{
    if(event.kind==G43Effect::Aim||event.kind==G43Effect::CameraZoom)
    {
        if(!Current()||resources.generation!=authority_.generation||resources.events!=resources_.events||
            !player.pev||!weapon.pev||OriginalWeapon(weapon)!=26)return false;
        const auto slot=Slot(player);auto* owner=player.edict();auto* item=weapon.edict();
        if(!slot||!owner||!item)return false;
        Lease lease{*this,binding,player,weapon,owner,item,owner->serialnumber,item->serialnumber};
        if(!Active(&lease))return false;
        auto& client=clients_[slot];
        // Original IronSights does not change CameraZoom's existing speed.
        if(event.kind==G43Effect::Aim)
            return Presentation(lease,event.enabled,event.value,client.zoomSpeedEighths*.125F);
        // Only the original350/mode0/disabled0 branch is implemented here.
        // CameraZoom changes speed while retaining the preceding aim/FOV state.
        if(event.a!=350||event.value||event.enabled||!client.active||client.weapon.Get<CBasePlayerWeapon>()!=&weapon||
            client.key.sessionEpoch!=binding.map||client.key.lifeEpoch!=binding.life||client.model!=binding.model)
            return false;
        return Presentation(lease,client.aimEnabled,client.fovMode,event.a);
    }
    constexpr std::array mapping{GlockEffect::DeployPrelude,GlockEffect::ReserveHud,GlockEffect::InventoryChanged,
        GlockEffect::ViewAnimation,GlockEffect::EmptyClick,GlockEffect::Shell,GlockEffect::Gunsmoke,
        GlockEffect::FireEvent,GlockEffect::Recoil,GlockEffect::Shake,GlockEffect::Aim,GlockEffect::FireSound,
        GlockEffect::ShotState,GlockEffect::ShotLatch,GlockEffect::PickupSound,GlockEffect::DeployReset,
        GlockEffect::Sleeve,GlockEffect::AmmoPickupSound};
    static_assert(mapping.size()==unsigned(G43Effect::CameraZoom)&&unsigned(G43Effect::Count)==mapping.size()+1);
    const auto index=unsigned(event.kind);if(index>=mapping.size()||OriginalWeapon(weapon)!=26)return false;
    const GlockEvent translated{mapping[index],event.first,event.second,event.a,event.b,event.c,
        event.value,event.other,event.enabled,event.modelString};
    return DispatchWeapon({resources.generation,resources.viewModelString,resources.events,
        resources.models[unsigned(G43Model::Shell)]},binding,player,weapon,translated,26,nullptr,G43Capabilities());
}
bool GlockEffects::Dispatch(const ShotgunResources& resources,const OwnerBinding& binding,
    CBasePlayer& player,CBasePlayerWeapon& weapon,const ShotgunEvent& event) noexcept
{
    if(event.kind==ShotgunEffect::Aim||event.kind==ShotgunEffect::CameraZoom)
    {
        if(!Current()||resources.generation!=authority_.generation||resources.events!=resources_.events||
            !player.pev||!weapon.pev||OriginalWeapon(weapon)!=4)return false;
        const auto slot=Slot(player);auto* owner=player.edict();auto* item=weapon.edict();
        if(!slot||!owner||!item)return false;
        Lease lease{*this,binding,player,weapon,owner,item,owner->serialnumber,item->serialnumber};
        if(!Active(&lease))return false;
        auto& client=clients_[slot];
        if(event.kind==ShotgunEffect::Aim)
            return Presentation(lease,event.enabled,event.value,client.zoomSpeedEighths*.125F);
        // Original 870 sends CameraZoom350 after its independent IronSights
        // message. Ordinary Holster retains ADS; host selection releases it.
        if(event.a!=350||event.value||event.enabled||!client.active||client.weapon.Get<CBasePlayerWeapon>()!=&weapon||
            client.key.sessionEpoch!=binding.map||client.key.lifeEpoch!=binding.life||client.model!=binding.model)
            return false;
        return Presentation(lease,client.aimEnabled,client.fovMode,event.a);
    }
    constexpr std::array mapping{GlockEffect::DeployPrelude,GlockEffect::ReserveHud,GlockEffect::InventoryChanged,
        GlockEffect::ViewAnimation,GlockEffect::EmptyClick,GlockEffect::Shell,GlockEffect::Gunsmoke,
        GlockEffect::FireEvent,GlockEffect::Recoil,GlockEffect::Shake,GlockEffect::Aim,GlockEffect::FireSound,
        GlockEffect::ShotState,GlockEffect::PickupSound,GlockEffect::DeployReset,GlockEffect::Sleeve,
        GlockEffect::AmmoPickupSound};
    static_assert(mapping.size()==unsigned(ShotgunEffect::CameraZoom));
    const auto index=unsigned(event.kind);if(index>=mapping.size()||OriginalWeapon(weapon)!=4)return false;
    const GlockEvent translated{mapping[index],event.first,event.second,event.a,event.b,event.c,
        event.value,event.other,event.enabled,event.modelString};
    // DispatchWeapon checks the common indices after this explicit translation.
    const auto common=P345Capabilities()&~Bit(GlockEffect::FireSound);
    return DispatchWeapon({resources.generation,resources.viewModelString,resources.events,
        resources.models[unsigned(ShotgunModel::Shell)]},binding,player,weapon,translated,4,nullptr,common);
}
bool GlockEffects::Dispatch(const VP70Resources& resources,const OwnerBinding& binding,
    CBasePlayer& player,CBasePlayerWeapon& weapon,const VP70Event& event,bool firstDrawn) noexcept
{
    if(event.kind==VP70Effect::FirstDraw)
    {
        if(!Current()||resources.generation!=authority_.generation||resources.events!=resources_.events||
            !player.pev||!weapon.pev||OriginalWeapon(weapon)!=19||!firstDrawn)return false;
        auto* owner=player.edict();auto* item=weapon.edict();if(!owner||!item)return false;
        Lease lease{*this,binding,player,weapon,owner,item,owner->serialnumber,item->serialnumber,{}};
        return (VP70Capabilities()&(1u<<unsigned(VP70Effect::FirstDraw)))&&Active(&lease);
    }
    constexpr std::array mapping{GlockEffect::DeployPrelude,GlockEffect::ReserveHud,GlockEffect::InventoryChanged,
        GlockEffect::ViewAnimation,GlockEffect::EmptyClick,GlockEffect::Shell,GlockEffect::Gunsmoke,
        GlockEffect::FireEvent,GlockEffect::Recoil,GlockEffect::Shake,GlockEffect::Aim,GlockEffect::FireSound,
        GlockEffect::ShotState,GlockEffect::ShotLatch,GlockEffect::PickupSound,GlockEffect::DeployReset,
        GlockEffect::Sleeve,GlockEffect::AmmoPickupSound};
    static_assert(mapping.size()==unsigned(VP70Effect::FirstDraw));
    static_assert([&]{for(unsigned i=0;i<mapping.size();++i)if(unsigned(mapping[i])!=i)return false;return true;}());
    const auto index=unsigned(event.kind);if(index>=mapping.size())return false;
    const GlockEvent translated{mapping[index],event.first,event.second,event.a,event.b,event.c,
        event.value,event.other,event.enabled,event.modelString};
    // Shooting is the independently authenticated native sound boundary.
    return DispatchWeapon({resources.generation,resources.viewModelString,resources.events,resources.models[unsigned(VP70Model::Shell)]},
        binding,player,weapon,translated,19,nullptr,VP70Capabilities());
}
bool GlockEffects::Dispatch(const TMPResources& resources,const OwnerBinding& binding,
    CBasePlayer& player,CBasePlayerWeapon& weapon,const TMPEvent& event,bool firstDrawn) noexcept
{
    return DispatchAutomatic({resources.generation,resources.viewModelString,resources.events,resources.models[unsigned(TMPModel::Shell)]},
        binding,player,weapon,event,14,TMPCapabilities(),firstDrawn);
}
bool GlockEffects::Dispatch(const MP5Resources& resources,const OwnerBinding& binding,
    CBasePlayer& player,CBasePlayerWeapon& weapon,const TMPEvent& event) noexcept
{
    return DispatchAutomatic({resources.generation,resources.viewModelString,resources.events,resources.models[unsigned(MP5Model::Shell)]},
        binding,player,weapon,event,27,MP5Capabilities(),false);
}
bool GlockEffects::DispatchAutomatic(const WeaponResources& resources,const OwnerBinding& binding,
    CBasePlayer& player,CBasePlayerWeapon& weapon,const TMPEvent& event,unsigned originalWeapon,
    std::uint32_t capabilities,bool firstDrawn) noexcept
{
    if(event.kind==TMPEffect::FirstDraw||event.kind==TMPEffect::KillLocalParticles)
    {
        if(!Current()||resources.generation!=authority_.generation||resources.events!=resources_.events||
            !player.pev||!weapon.pev||OriginalWeapon(weapon)!=originalWeapon||
            !(capabilities&(1u<<unsigned(event.kind))))return false;
        auto* owner=player.edict();auto* item=weapon.edict();if(!owner||!item)return false;
        Lease lease{*this,binding,player,weapon,owner,item,owner->serialnumber,item->serialnumber,{}};
        if(!Active(&lease))return false;
        if(event.kind==TMPEffect::FirstDraw)return firstDrawn;
        return Sent(SendKillLocalParticles(player,event.enabled,particle_,{&lease,Active}))&&Active(&lease);
    }
    constexpr std::array mapping{GlockEffect::DeployPrelude,GlockEffect::ReserveHud,GlockEffect::InventoryChanged,
        GlockEffect::ViewAnimation,GlockEffect::EmptyClick,GlockEffect::Shell,GlockEffect::Gunsmoke,
        GlockEffect::FireEvent,GlockEffect::Recoil,GlockEffect::Shake,GlockEffect::Aim,GlockEffect::FireSound,
        GlockEffect::ShotState,GlockEffect::ShotLatch,GlockEffect::PickupSound,GlockEffect::DeployReset,
        GlockEffect::Sleeve,GlockEffect::AmmoPickupSound};
    static_assert(mapping.size()==unsigned(TMPEffect::FirstDraw));
    static_assert([&]{for(unsigned i=0;i<mapping.size();++i)if(unsigned(mapping[i])!=i)return false;return true;}());
    const auto index=unsigned(event.kind);if(index>=mapping.size())return false;
    const GlockEvent translated{mapping[index],event.first,event.second,event.a,event.b,event.c,
        event.value,event.other,event.enabled,event.modelString};
    return DispatchWeapon(resources,binding,player,weapon,translated,originalWeapon,nullptr,capabilities);
}
bool GlockEffects::Dispatch(const RevolverResources& resources,const OwnerBinding& binding,
    CBasePlayer& player,CBasePlayerWeapon& weapon,const RevolverEvent& event,RevolverOwnerState state) noexcept
{
    const auto capabilities=RevolverCapabilities(resources);
    const auto index=static_cast<unsigned>(event.kind);
    if(guest::cof::detail::messageOpen||index>=static_cast<unsigned>(RevolverEffect::Count)||!(capabilities&(1u<<index))||
        !player.pev||!weapon.pev||OriginalWeapon(weapon)!=21||
        !std::isfinite(state.cylinderAngle)||state.cylinderAngle<0||state.cylinderAngle>360||
        !std::isfinite(state.cylinderGate))return false;
    auto* owner=player.edict();auto* item=weapon.edict();if(!owner||!item)return false;
    Lease lease{*this,binding,player,weapon,owner,item,owner->serialnumber,item->serialnumber,state.cylinderAngle};
    if(!Active(&lease))return false;
    const PlaySfxCall call{&lease,Active};
    switch(event.kind)
    {
    case RevolverEffect::EjectEvent:
        return Sent(PlayRevolverShellEvent(player,{event.first,event.a,event.value},resources.events[2],call))&&Active(&lease);
    case RevolverEffect::FirstDraw:
        // The actual typed runtime updates this original21 flag before its
        // external callback. Never write the independent Glock flag here.
        return state.firstDrawn&&Active(&lease);
    case RevolverEffect::ReloadStage:
    {
        if(!state.reloadUntil||!std::isfinite(*state.reloadUntil)||event.value<0||event.value>2||
            !gpGlobals||!std::isfinite(gpGlobals->time))return false;
        if(event.value<2)
            return *state.reloadUntil==event.a&&event.a==gpGlobals->time+(event.value==0?2.0F:1.0F)&&Active(&lease);
        return event.a==0&&*state.reloadUntil>=gpGlobals->time&&Active(&lease);
    }
    case RevolverEffect::AmmoX:
    {
        if(event.value<0||event.value>=CSOL_AmmoSlotCount()||event.value!=weapon.m_iPrimaryAmmoType||
            event.other!=std::clamp(CSOL_AmmoCount(player, event.value),0,254))return false;
        if (event.value >= MAX_AMMO_SLOTS)
        {
            CSOL_UpdateWeaponInventory(&player);
            return Active(&lease);
        }
        guest::cof::detail::MessagePacket packet;
        MESSAGE_BEGIN(MSG_ONE,ammoX_,nullptr,owner);
        WRITE_BYTE(event.value);WRITE_BYTE(event.other);MESSAGE_END();
        return Active(&lease);
    }
    case RevolverEffect::Cylinder:
    {
        if(std::bit_cast<std::uint32_t>(event.a)!=std::bit_cast<std::uint32_t>(state.cylinderAngle)||
            (event.enabled&&std::bit_cast<std::uint32_t>(event.b)!=std::bit_cast<std::uint32_t>(state.cylinderGate)))return false;
        const auto slot=Slot(player);if(!slot)return false;
        const auto& client=clients_[slot];
        const bool same=client.active&&client.weapon.Get<CBasePlayerWeapon>()==&weapon&&
            client.ownerSerial==lease.ownerSerial&&client.key.sessionEpoch==binding.map&&
            client.key.lifeEpoch==binding.life&&client.model==binding.model;
        if(!same)return false; // Actual Deploy/Aim must establish this snapshot first.
        return Presentation(lease,client.aimEnabled,client.fovMode,client.zoomSpeedEighths*.125F,true);
    }
    default:break;
    }
    // These original events have identical field meanings. Distinct shell,
    // cylinder, first-draw and reload handling above never enter this mapping.
    constexpr std::array mapping{GlockEffect::DeployPrelude,GlockEffect::ReserveHud,GlockEffect::InventoryChanged,
        GlockEffect::ViewAnimation,GlockEffect::EmptyClick,GlockEffect::Shell,GlockEffect::Gunsmoke,
        GlockEffect::FireEvent,GlockEffect::Recoil,GlockEffect::Shake,GlockEffect::Aim,GlockEffect::FireSound,
        GlockEffect::ShotState,GlockEffect::ShotLatch,GlockEffect::PickupSound,GlockEffect::DeployReset,
        GlockEffect::Sleeve,GlockEffect::AmmoPickupSound,GlockEffect::Body,GlockEffect::FirstDraw};
    static_assert(mapping.size()==static_cast<unsigned>(RevolverEffect::ReloadStage));
    if(index>=mapping.size())return false;
    const GlockEvent translated{mapping[index],event.first,event.second,event.a,event.b,event.c,
        event.value,event.other,event.enabled,event.modelString};
    return DispatchWeapon({resources.generation,resources.viewModelString,{resources.events[0],resources.events[1]},
        resources.models[unsigned(RevolverModel::Shell)]},binding,player,weapon,translated,21,
        RevolverLocalWaves[0].original,capabilities,state.cylinderAngle);
}
bool GlockEffects::DispatchWeapon(const WeaponResources& resources,const OwnerBinding& binding,
    CBasePlayer& player,CBasePlayerWeapon& weapon,const GlockEvent& event,unsigned originalWeapon,
    const char* fireSound,std::uint32_t capabilities,std::optional<float> revolverAngle,std::optional<bool> m16Burst) noexcept
{
    if (resources.generation != authority_.generation || resources.events!=resources_.events || !player.pev || !weapon.pev ||
        OriginalWeapon(weapon)!=originalWeapon ||
        static_cast<unsigned>(event.kind) >= static_cast<unsigned>(GlockEffect::Count) ||
        !(capabilities & Bit(event.kind))) return false;
    auto* owner = player.edict(); auto* item = weapon.edict();
    if (!owner || !item) return false;
    Lease lease{*this, binding, player, weapon, owner, item, owner->serialnumber, item->serialnumber,revolverAngle,m16Burst};
    if (!Active(&lease)) return false;
    const PlaySfxCall call{&lease, Active};
    const ControlCall control{&lease, Active};
    switch (event.kind)
    {
    case GlockEffect::DeployPrelude:
        // Original empty CustomSlv/CustomFng/CustomGlv branch. Host clothing
        // overrides are expressly unsupported, not reported as applied.
        clients_[binding.slot].clothingInitialized = true;
        return Presentation(lease, false, 0, 0);
    case GlockEffect::FirstDraw:
        if (!policy_.nativeMultiplayer || !g_pGameRules || !g_pGameRules->IsMultiplayer() || !Active(&lease)) return false;
        return binding.runtime->FirstDraw(binding, true) && Active(&lease);
    case GlockEffect::Tutorial:
        // Original CHalfLifeMultiplay v20 returns true before tutorial history
        // or messages. This is the proven multiplayer branch only.
        return policy_.nativeMultiplayer && g_pGameRules && g_pGameRules->IsMultiplayer() && Active(&lease);
    case GlockEffect::ReserveHud:
        if (weapon.m_iPrimaryAmmoType < 0 || weapon.m_iPrimaryAmmoType >= CSOL_AmmoSlotCount() ||
            event.value != CSOL_AmmoCount(player, weapon.m_iPrimaryAmmoType)) return false;
        [[fallthrough]];
    case GlockEffect::InventoryChanged:
        player.TabulateAmmo();
        if (!Active(&lease)) return false;
        // CoF's independent ammo is absent from native CS's ten legacy caches.
        // Refresh the actual expanded HUD at this original callback stage.
        CSOL_UpdateWeaponInventory(&player);
        return Active(&lease);
    case GlockEffect::ViewAnimation:
        if (event.value < 0 || event.value > (originalWeapon==23?23:originalWeapon==4?ShotgunSequenceCount-1:(originalWeapon==9||originalWeapon==26)?37:originalWeapon==14?15:(originalWeapon==21||originalWeapon==27)?20:originalWeapon==19?22:originalWeapon==7?33:42)) return false;
        weapon.SendWeaponAnim(event.value, 0);
        return Active(&lease);
    case GlockEffect::DeployReset:
        ResetFirearmRecoil(weapon);
        return SendWeaponDeploy(player, control_, control) == ControlStatus::Sent && Active(&lease);
    case GlockEffect::Body:
        return event.value >= 0 && event.value <= 255 &&
            SendWeaponBody(player, static_cast<std::uint8_t>(event.value), control_, control) == ControlStatus::Sent && Active(&lease);
    case GlockEffect::Aim:
        return Presentation(lease, event.enabled, event.value, event.a);
    case GlockEffect::Shell:
        return (originalWeapon==4||originalWeapon==9||originalWeapon==26||originalWeapon==23||originalWeapon==7||originalWeapon==19||originalWeapon==14||originalWeapon==27)&&event.value==resources.shellModel&&event.other==(originalWeapon==4?2:1)&&
            Sent(EjectWeaponShell({event.first,event.second,event.a,event.value,event.other},call));
    case GlockEffect::Gunsmoke:
        if (!event.enabled || event.other != ((originalWeapon==4||originalWeapon==26||originalWeapon==23)?1:0) || event.modelString != resources.viewModelString ||
            event.value <= 0 || event.value > INT16_MAX || event.value != ENTINDEX(item) || !Active(&lease)) return false;
        return Sent(SendLocalGunsmoke(player, static_cast<std::uint8_t>(originalWeapon), static_cast<std::int16_t>(event.value), particle_, call,static_cast<std::int16_t>(event.other)));
    case GlockEffect::FireEvent:
    {
        if (event.value != static_cast<int>(originalWeapon) || (event.other != 0 && event.other != 1)) return false;
        const int entity = ENTINDEX(item);
        if (!Active(&lease) || entity <= 0 || entity > INT16_MAX) return false;
        // Original client ignores iparam2. Namespaced host transport supplies
        // the real weapon entity; CS curstate.weaponmodel stays a model index.
        Vector origin = event.first, angles = event.second;
        PLAYBACK_EVENT_FULL(event.other, owner, resources.events[0], 0,
            origin, angles, 0, 0, originalWeapon, entity, 0, 0);
        return Active(&lease);
    }
    case GlockEffect::Recoil:
    case GlockEffect::Shake:
        // The CoF action reports these presentation events before shot
        // completion. Apply the host recoil once the shot is confirmed below.
        return true;
    case GlockEffect::ShotState:
        if (player.m_pActiveItem != &weapon ||
            event.a != (originalWeapon==4?5.F:originalWeapon==26?6.F:(originalWeapon==14||originalWeapon==27||originalWeapon==23)?1.0F:originalWeapon==21?4.0F:3.0F))
            return false;
        // The old wire operation changes the client's absolute aim. The
        // native punch is already carried in UpdateClientData.
        ApplyFirearmRecoil(weapon);
        return Active(&lease);
    case GlockEffect::FireSound:
    {
        const PlaySfxRequest request{fireSound, {}, 0, 1, true, PlaySfxRules::Cooperative};
        return SendPlaySfx(player, request, sound_, call).status == PlaySfxStatus::Sent;
    }
    default: return false;
    }
}
}
