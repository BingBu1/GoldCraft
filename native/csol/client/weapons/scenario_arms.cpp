// SPDX-License-Identifier: GPL-3.0-or-later
#include "mastery_prediction.hpp"
#include "penetrating_bullet_effects.hpp"
#include "original_gun_effects.hpp"
#include "weapon_module.hpp"
#include "weapon_inventory.hpp"
#include "../scenario/core/human_kick.hpp"
#include "../shared_random.hpp"
#include "../../weapons/scenario_arms_prediction.hpp"
#include "../../scenario/custom/siren_wave.hpp"
#include <event_api.h>
#include <event_args.h>
#include <pm_defs.h>
#include <r_efx.h>
#include <algorithm>
#include <cmath>
#include <ostream>

namespace csol::client
{
namespace
{
namespace arm = scenario_arms;
struct Presentation
{
    int id{}, model{}, authoritativeAnimation{-1};
    int clip{-1}, reserve{-1}, grenades{-1};
    int confirmedClip{-1}, confirmedGrenades{-1};
    int presentedClip{-1}, presentedGrenades{-1};
    bool predict{}, shot{}, emptyReady{true};
};
Presentation first;
const cvar_t* localWeapons{};
const cvar_t* rightHand{};
struct Statistics
{
    unsigned commands{}, localShots{}, remoteShots{}, launches{}, shells{}, impacts{};
};
Statistics stats;

void Reset() { first = {}; }
void Receive(const WeaponCurrent& current)
{
    if (!current.state || !arm::Find(current.id)) { Reset(); return; }
    if (current.id != first.id) { Reset(); first.id = current.id; }
    // A refill during a held burst reopens presentation for the new rounds.
    if (first.confirmedClip >= 0 && current.clip > first.confirmedClip) first.presentedClip = -1;
    if (first.confirmedGrenades >= 0 && current.secondary > first.confirmedGrenades) first.presentedGrenades = -1;
    first.confirmedClip = current.clip;
    first.confirmedGrenades = current.secondary;
    first.clip = first.reserve = first.grenades = -1;
}
bool CrosshairShot()
{
    const bool value = first.shot;
    first.shot = false;
    return value;
}
bool IsLocal(int index)
{
    return engine.pEventAPI && engine.pEventAPI->EV_IsLocal && engine.pEventAPI->EV_IsLocal(index - 1);
}
int Random(int low, int high) { return engine.pfnRandomLong ? engine.pfnRandomLong(low, high) : low; }
float Random(float low, float high) { return engine.pfnRandomFloat ? engine.pfnRandomFloat(low, high) : low; }
cl_entity_t* Viewmodel(int id, int index)
{
    if (!IsLocal(index) || !WeaponPresentationAllowed(id) || !engine.GetViewModel) return nullptr;
    auto* vm = engine.GetViewModel();
    return vm && HumanKickWeaponPresentationAllowed(id, vm->curstate.modelindex) ? vm : nullptr;
}
void Animate(int id, cl_entity_t& vm, int sequence)
{
    vm.curstate.effects |= EF_MUZZLEFLASH;
    first.shot = true;
    if (engine.pfnWeaponAnim)
        ReconcileWeaponAnimation(id, vm.curstate.modelindex, sequence, vm.curstate.body, true);
}
void Shell(const event_args_t& args, int id, bool left, const cl_entity_t* vm,
    const float* forward, const float* right, const float* up)
{
    auto* ev = engine.pEventAPI;
    auto* fx = engine.pEfxAPI;
    if (!fx || !fx->R_TempModel || !ev->EV_FindModelIndex) return;
    const bool heavy = id == arm::Svd;
    const int model = ev->EV_FindModelIndex(heavy ? arm::HeavyShell : arm::Shell);
    if (model <= 0) return;
    const bool dual = id == arm::DualMP7;
    const bool opposite = dual ? left : rightHand && rightHand->value == 0;
    const float side = vm ? (opposite ? -10.f : 10.f) : 4.f;
    const float lateral = Random(50.f,90.f) * (side > 0.f ? -1.f : 1.f);
    const float rise = Random(75.f,175.f), front = Random(25.f,150.f);
    float origin[3], velocity[3], angles[]{0,args.angles[1],0};
    for (int i = 0; i < 3; ++i)
    {
        const float base = args.velocity[i] * .5f;
        velocity[i] = base + right[i] * lateral + up[i] * rise + forward[i] * front;
        if (vm && heavy) velocity[i] *= 1.5f;
        if (!vm) origin[i] = args.origin[i] + base * .1f + forward[i] * 20.f - up[i] * 12.f + right[i] * side;
    }
    if (vm)
    {
        velocity[2] -= heavy ? 50.f : 75.f;
        std::copy_n(vm->attachment[dual ? (left ? 2 : 3) : 1], 3, origin);
    }
    else origin[2] += args.ducking ? 12.f : 28.f;
    if (fx->R_TempModel(origin,velocity,angles,2.f,model,TE_BOUNCE_SHELL)) ++stats.shells;
}

void Fire(const event_args_t& args, const arm::Weapon& gun, bool left, int animation)
{
    auto* ev = engine.pEventAPI;
    if (!ev || !engine.pfnAngleVectors || args.entindex < 1 || args.entindex > 32 ||
        !std::isfinite(args.fparam1) || !std::isfinite(args.fparam2)) return;
    for (int i = 0; i < 3; ++i)
        if (!std::isfinite(args.angles[i]) || !std::isfinite(args.origin[i]) || !std::isfinite(args.velocity[i])) return;
    auto* vm = Viewmodel(gun.id,args.entindex);
    if (!vm && IsLocal(args.entindex)) return;
    float angles[3], forward[3], right[3], up[3], origin[3];
    std::copy_n(args.origin, 3, origin);
    std::copy_n(args.angles, 3, angles);
    angles[0] += args.iparam1 / 100.f;
    angles[1] += args.iparam2 / 100.f;
    engine.pfnAngleVectors(angles,forward,right,up);
    if (vm)
    {
        if (animation < 0)
            animation = arm::FireAnimation(gun.id,left,args.bparam1 ? 1 : 2,arm::RandomFireSequence(gun.id) ? Random(3,5) : 0);
        Animate(gun.id,*vm,animation);
        ++stats.localShots;
    }
    else ++stats.remoteShots;
    const bool water = gun.id == arm::WaterGun;
    if (!water) Shell(args,gun.id,left,vm,forward,right,up);
    else if (vm) PlayLightGunSmoke(vm->attachment[0],forward,args.velocity);
    if (ev->EV_PlaySound)
        ev->EV_PlaySound(args.entindex,origin,CHAN_WEAPON,arm::FireSounds[&gun - arm::Weapons],
            1.f,water ? .64f : .4f,0,94 + Random(0,15));
    const auto bullet = arm::Ballistics(gun);
    stats.impacts += water ?
        PlayLightBulletImpacts(args,vm != nullptr,forward,right,up,bullet.power,bullet.distance,bullet.effects) :
        PlayPenetratingBrushEffects(args,vm != nullptr,forward,right,up,8192.f,bullet.effects,bullet.power,bullet.distance);
}
template<int Id, bool Left = false>
void ShotEvent(event_args_t* args)
{
    if (args) Fire(*args,*arm::Find(Id),Left,-1);
}
void LaunchEvent(event_args_t* args)
{
    // MP owns the launch sound and the real projectile. Only the local
    // first-person flash and launch-only sequence are predicted.
    if (!args || args->entindex < 1 || args->entindex > 32) return;
    if (auto* vm = Viewmodel(arm::Svd,args->entindex))
    {
        Animate(arm::Svd,*vm,arm::GrenadeAnimation);
        ++stats.launches;
    }
}
void Initialize()
{
    if (engine.pfnHookEvent)
    {
        engine.pfnHookEvent(arm::Find(arm::AK)->event,ShotEvent<arm::AK>);
        engine.pfnHookEvent(arm::Find(arm::DualMP7)->event,ShotEvent<arm::DualMP7,true>);
        engine.pfnHookEvent(arm::Find(arm::DualMP7)->secondEvent,ShotEvent<arm::DualMP7>);
        engine.pfnHookEvent(arm::Find(arm::Svd)->event,ShotEvent<arm::Svd>);
        engine.pfnHookEvent(arm::Find(arm::Svd)->secondEvent,LaunchEvent);
        engine.pfnHookEvent(arm::Find(arm::WaterGun)->event,ShotEvent<arm::WaterGun>);
    }
    if (engine.pfnGetCvarPointer)
    {
        localWeapons = engine.pfnGetCvarPointer("cl_lw");
        rightHand = engine.pfnGetCvarPointer("cl_righthand");
    }
    Reset();
}

bool Predict(local_state_t* from, local_state_t* to, usercmd_t* cmd, int runFunctions, double time, unsigned seed)
{
    const auto* gun = arm::Find(from->client.m_iId);
    if (!gun || from->weapondata[ActiveWeaponSlot].m_iId != gun->id) return false;
    const auto* definition = FindWeaponDefinition(gun->id);
    if (!definition || definition->name != gun->classname) return false;
    ++stats.commands;
    const auto source = from->client;
    auto weapon = from->weapondata[ActiveWeaponSlot];
    from->client.m_iId = 0;
    downstream.HUD_PostRunCmd(from,to,cmd,runFunctions,time,seed);
    from->client.m_iId = gun->id;
    to->client.m_iId = gun->id;
    to->client.viewmodel = source.viewmodel;
    to->client.weaponanim = source.weaponanim;
    to->client.m_flNextAttack = source.m_flNextAttack;
    to->client.iuser3 = source.iuser3;
    to->client.fov = source.fov;
    std::copy_n(source.vuser4,3,to->client.vuser4);
    to->playerstate.oldbuttons = cmd->buttons;
    const bool alive = source.health > 0 && !source.deadflag;
    const bool predict = localWeapons ? localWeapons->value != 0 :
        !engine.pfnGetCvarFloat || engine.pfnGetCvarFloat("cl_lw") != 0;
    const arm::Buttons buttons{(cmd->buttons & IN_ATTACK) != 0, (cmd->buttons & IN_ATTACK2) != 0,
        (cmd->buttons & IN_RELOAD) != 0, (source.iuser3 & 3) == 1};
    arm::Action action;
    if (predict && alive)
    {
        arm::UnpackClock(weapon,to->client.m_flNextAttack);
        const arm::Motion motion{(source.flags & FL_ONGROUND) != 0,(source.flags & FL_DUCKING) != 0,
            std::hypot(source.velocity[0],source.velocity[1])};
        action = arm::Simulate(*gun,weapon,to->client,buttons,motion,MasteryShotTime(weapon,gun->cycle),
            MasteryReloadTime(weapon,gun->reload),3 + int(seed % 3), enchantPrediction.FreeReload(gun->id));
        if (action.animation >= 0) to->client.weaponanim = action.animation;
        arm::Advance(weapon,to->client.m_flNextAttack,cmd->msec);
    }
    if (runFunctions && alive)
    {
        const bool newView = first.id != gun->id || first.model != source.viewmodel || first.predict != predict;
        if (newView)
        {
            Reset();
            first.id = gun->id;
            first.model = source.viewmodel;
            first.predict = predict;
            first.confirmedClip = from->weapondata[ActiveWeaponSlot].m_iClip;
            first.confirmedGrenades = from->weapondata[ActiveWeaponSlot].iuser1;
        }
        // Replaying a corrected command runs the simulation again. Its effects
        // belong to just one presentation of each round in the held burst.
        if (!buttons.primary || weapon.m_fInReload || from->weapondata[ActiveWeaponSlot].m_fInReload)
            first.presentedClip = -1;
        if (!buttons.secondary) first.presentedGrenades = -1;
        if (!buttons.primary && !buttons.secondary) first.emptyReady = true;
        const bool shot = action.fire && (first.presentedClip < 0 || weapon.m_iClip < first.presentedClip);
        const bool launch = action.grenade && (first.presentedGrenades < 0 || weapon.iuser1 < first.presentedGrenades);
        const int desired = to->client.weaponanim;
        const int last = arm::RandomFireSequence(gun->id) ? 5 : gun->id == arm::DualMP7 ? 15 : 9;
        const bool changed = predict ? action.animation >= 0 : desired != first.authoritativeAnimation;
        if (!action.fire && !action.grenade && (newView || changed) && desired >= 0 && desired <= last &&
            engine.GetViewModel && engine.pfnWeaponAnim)
        {
            if (auto* vm = engine.GetViewModel(); vm && (predict || vm->curstate.sequence != desired))
                ReconcileWeaponAnimation(gun->id,source.viewmodel,desired,vm->curstate.body,predict && changed);
        }
        first.authoritativeAnimation = source.weaponanim;
        if (const auto* local = (shot || launch || action.empty) && engine.GetLocalPlayer ? engine.GetLocalPlayer() : nullptr)
        {
            event_args_t args{};
            args.entindex = local->index;
            if (shot)
            {
                first.presentedClip = weapon.m_iClip;
                args.ducking = (source.flags & FL_DUCKING) != 0;
                std::copy_n(to->client.origin,3,args.origin);
                std::copy_n(cmd->viewangles,3,args.angles);
                std::copy_n(to->client.velocity,3,args.velocity);
                args.iparam1 = int(source.punchangle[0] * 100);
                args.iparam2 = int(source.punchangle[1] * 100);
                args.fparam1 = (SharedSpread(seed) + SharedSpread(seed + 1)) * action.spread;
                args.fparam2 = (SharedSpread(seed + 2) + SharedSpread(seed + 3)) * action.spread;
                Fire(args,*gun,action.left,action.animation);
            }
            else if (launch)
            {
                first.presentedGrenades = weapon.iuser1;
                LaunchEvent(&args);
            }
            else if (action.empty && first.emptyReady && engine.pEventAPI && engine.pEventAPI->EV_PlaySound)
            {
                engine.pEventAPI->EV_PlaySound(local->index,to->client.origin,CHAN_WEAPON,
                    "weapons/dryfire_rifle.wav",.8f,.8f,0,100);
                first.emptyReady = false;
            }
        }
        first.clip = predict ? weapon.m_iClip : -1;
        first.reserve = predict ? int(to->client.vuser4[1]) : -1;
        first.grenades = predict && gun->id == arm::Svd ? weapon.iuser1 : -1;
    }
    else if (runFunctions) Reset();
    to->weapondata[ActiveWeaponSlot] = weapon;
    return true;
}

void Diagnostics(std::ostream& out)
{
    out << ",\"scenarioArms\":{\"id\":" << first.id << ",\"clip\":" << first.clip << ",\"reserve\":" << first.reserve
        << ",\"grenades\":" << first.grenades << ",\"commands\":" << stats.commands
        << ",\"localShots\":" << stats.localShots << ",\"remoteShots\":" << stats.remoteShots
        << ",\"launches\":" << stats.launches << ",\"shells\":" << stats.shells << ",\"impacts\":" << stats.impacts << '}';
}
bool GrenadesVisible(int hidden, int intermission)
{
    return ActiveWeaponHudId() == arm::Svd && !(hidden & 5) && !intermission && view.health > 0 &&
        !view.spectator && engine.pfnGetCvarFloat("hud_draw") != 0;
}
int Clip() { return first.clip; }
int Reserve() { return first.reserve; }
int Grenades() { return first.grenades; }
constexpr int AkIds[]{arm::AK}, Mp7Ids[]{arm::DualMP7}, SvdIds[]{arm::Svd}, WaterIds[]{arm::WaterGun};
constinit const WeaponModule AkModule{
    .ids=AkIds,.order=31,.initialize=Initialize,.reset=Reset,.videoInit=Reset,.shutdown=Reset,
    .nativeWeaponChanged=+[](int){Reset();},.receive=Receive,.predict=Predict,.diagnostics=Diagnostics,
    .ammoKind=hud_style::AmmoKind::Magazine,.ammoSprite=arm::AmmoAtlas,.ammoRect={72,96,72,96},
    .crosshair={4,4,140,3},.crosshairShot=CrosshairShot,.predictedClip=Clip,.predictedReserve=Reserve};
constinit const WeaponModule Mp7Module{
    .ids=Mp7Ids,.order=32,.ammoKind=hud_style::AmmoKind::Magazine,.ammoSprite=arm::AmmoAtlas,.ammoRect={230,254,72,96},
    .crosshair={4,4,140,3},.crosshairShot=CrosshairShot,.predictedClip=Clip,.predictedReserve=Reserve};
constinit const WeaponModule SvdModule{
    .ids=SvdIds,.order=33,.ammoKind=hud_style::AmmoKind::Magazine,.ammoSprite=arm::AmmoAtlas,.ammoRect={72,96,72,96},
    .crosshair={4,4,140,3},.crosshairShot=CrosshairShot,.predictedClip=Clip,.predictedReserve=Reserve,
    .predictedSecondary=Grenades,.secondaryVisible=GrenadesVisible};
constinit const WeaponModule WaterModule{
    .ids=WaterIds,.order=34,.ammoKind=hud_style::AmmoKind::Magazine,.ammoSprite=arm::AmmoAtlas,.ammoRect={144,168,124,148},
    .crosshair={6,2,0,1},.crosshairShot=CrosshairShot,.predictedClip=Clip,.predictedReserve=Reserve};
// The emitter has a single server-owned percentage and no reserve row.
constexpr int SirenIds[]{siren_wave::WeaponId};
constinit const WeaponModule SirenModule{
    .ids=SirenIds,.order=103,.ammoKind=hud_style::AmmoKind::Total,
    .ammoSprite="sprites/csol/640hud224.spr",.ammoRect={49,73,231,255},.dynamicCrosshair=false};
const WeaponModuleRegistration SirenRegistration{SirenModule};
const WeaponModuleRegistration AkRegistration{AkModule}, Mp7Registration{Mp7Module}, SvdRegistration{SvdModule},
    WaterRegistration{WaterModule};
}
}
