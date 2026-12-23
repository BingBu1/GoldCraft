// SPDX-License-Identifier: GPL-3.0-or-later
#include "mastery_prediction.hpp"
#include "penetrating_bullet_effects.hpp"
#include "weapon_module.hpp"
#include "weapon_inventory.hpp"
#include "../scenario/core/human_kick.hpp"
#include "../shared_random.hpp"
#include "../../weapons/machinegun_control.hpp"
#include "../../weapons/machinegun_flash.hpp"
#include "../../weapons/machinegun_prediction.hpp"
#include <event_api.h>
#include <event_args.h>
#include <pm_defs.h>
#include <r_efx.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <ostream>
#include <string_view>

namespace csol::client
{
namespace
{
namespace mg = machineguns;
using Sequence = mg::RotarySequence;

// The host delta truncates fuser1 at 1000. Each base accuracy has a
// distinct code within its family, even after the shot counter has decayed.
// Compute only the entries which actually lose precision on the wire.
struct AccuracyPair { float received, original; };
consteval auto AccuracyCorrections(const mg::Variant& variant)
{
    std::array<AccuracyPair, 4> pairs{};
    unsigned used{};
    float last = mg::InitialAccuracy(variant);
    for (int i = 0; i <= mg::MaximumNetworkShots; ++i)
    {
        const float original = mg::AccuracyAfterTrigger(variant, i);
        if (original == last) continue;
        const int code = int(double(original) * 1000.);
        if (code <= int(double(last) * 1000.)) throw "ambiguous machine gun accuracy";
        last = original;
        const float received = float(code / 1000.);
        if (received != original) pairs[used++] = {received, original};
    }
    if (used != pairs.size()) throw "changed machine gun wire codes";
    return pairs;
}

float ShotAccuracy(bool rotary, float value)
{
    static constexpr auto belt = AccuracyCorrections(mg::FromEvent(false, false));
    static constexpr auto barrel = AccuracyCorrections(mg::FromEvent(true, false));
    for (const auto& pair : rotary ? barrel : belt)
        if (value == pair.received) return pair.original;
    return value;
}

struct CorrectedRound
{
    event_args_t args{};
    float spread{}, primary{};
    int clip{-1};
};
struct FirstPerson
{
    int id{}, model{}, authoritativeAnimation{-1};
    int clip{-1}, reserve{-1};
    int confirmedClip{-1}, confirmedReserve{-1};
    int presentedClip{-1}, heldClip{-1};
    unsigned heldSeed{};
    CorrectedRound corrected;
    bool predict{}, shot{};
    int eventWeapon{};
    double rotaryAnimationTime{-1.0};
};
FirstPerson first;
const cvar_t* localWeapons{};
const cvar_t* rightHand{};
struct Statistics
{
    unsigned commands{}, predictedShots{}, localEvents{}, remoteEvents{}, shells{}, rotaryAnimations{}, spinSounds{};
    unsigned modelSpinSounds{}, modelReloadSounds{}, stopEvents{}, impacts{};
};
Statistics stats;

int RandomLong(int low,int high) { return engine.pfnRandomLong ? engine.pfnRandomLong(low,high) : low; }
float RandomFloat(float low,float high) { return engine.pfnRandomFloat ? engine.pfnRandomFloat(low,high) : low; }

void Reset()
{
    first = {};
}
bool IsLocal(int index)
{
    return engine.pEventAPI && engine.pEventAPI->EV_IsLocal && engine.pEventAPI->EV_IsLocal(index - 1);
}
void Animate(int id,int model,int sequence,bool newAction)
{
    if (!engine.GetViewModel || !engine.pfnWeaponAnim || model <= 0) return;
    if (const auto* viewmodel = engine.GetViewModel())
        ReconcileWeaponAnimation(id,model,sequence,viewmodel->curstate.body,newAction);
}
void Shell(const event_args_t& args,const char* path,const float* forward,const float* right,const float* up,
    const cl_entity_t* viewmodel,unsigned attachment,float side)
{
    auto* ev = engine.pEventAPI;
    auto* fx = engine.pEfxAPI;
    if (!fx || !fx->R_TempModel || !ev->EV_FindModelIndex) return;
    const int model = ev->EV_FindModelIndex(path);
    if (model <= 0) return;
    float height[]{0,0,args.ducking ? 12.f : 28.f};
    if (viewmodel && ev->EV_LocalPlayerViewheight) ev->EV_LocalPlayerViewheight(height);
    const float lateral = RandomFloat(50.f,90.f) * (side > 0.f ? -1.f : 1.f);
    const float rise = RandomFloat(75.f,175.f);
    const float front = RandomFloat(25.f,150.f);
    const float vertical = viewmodel ? -10.f : -12.f;
    float origin[3], velocity[3], angles[]{0,args.angles[1],0};
    for (int i = 0; i < 3; ++i)
    {
        const float base = args.velocity[i] * .5f;
        velocity[i] = base + right[i] * lateral * (viewmodel ? -1.f : 1.f) + up[i] * rise + forward[i] * front;
        origin[i] = args.origin[i] + height[i] + base * .1f + forward[i] * 20.f + up[i] * vertical + right[i] * side;
        if (viewmodel) velocity[i] *= 1.2f;
    }
    if (viewmodel)
    {
        velocity[2] -= 75.f;
        std::copy_n(viewmodel->attachment[attachment],3,origin);
    }
    // The original brass routine passes 2.0f at client 02A4406F.
    if (fx->R_TempModel(origin,velocity,angles,2.f,model,TE_BOUNCE_SHELL)) ++stats.shells;
}

// Both original family events send zero booleans. Older host builds
// marked the Christmas variant in bparam1. Never infer a remote shooter's
// gun from the receiver's inventory.
int LocalEventId(bool rotary,bool legacyChristmas)
{
    const auto& current = CurrentExtendedWeapon();
    const int seasonalId = mg::FromEvent(rotary,true).id;
    if (legacyChristmas || (current.state && current.id == seasonalId)) return seasonalId;
    return mg::FromEvent(rotary,false).id;
}

void Fire(const event_args_t& args,mg::Family family,double time,int predictedId = 0,int predictedAnimation = -1)
{
    auto* ev = engine.pEventAPI;
    if (!ev || !engine.pfnAngleVectors || args.entindex < 1 || args.entindex > 32 ||
        !std::isfinite(args.fparam1) || !std::isfinite(args.fparam2)) return;
    for (int i = 0; i < 3; ++i)
        if (!std::isfinite(args.origin[i]) || !std::isfinite(args.velocity[i]) || !std::isfinite(args.angles[i])) return;
    const bool rotary = family == mg::Family::M134;
    const bool local = IsLocal(args.entindex);
    const int viewId = local && !predictedId ? LocalEventId(rotary,args.bparam1 != 0) : predictedId;
    const bool eligible = local && WeaponPresentationAllowed(viewId);
    auto* model = eligible && engine.GetViewModel ? engine.GetViewModel() : nullptr;
    // Server events bypass the kick check in PredictWeapons.
    if (model && !predictedId && !HumanKickWeaponPresentationAllowed(viewId,model->curstate.modelindex))
        model = nullptr;
    float angles[3], forward[3], right[3], up[3], origin[3];
    std::copy_n(args.angles,3,angles);
    std::copy_n(args.origin,3,origin);
    angles[0] += args.iparam1 / 100.f;
    angles[1] += args.iparam2 / 100.f;
    engine.pfnAngleVectors(angles,forward,right,up);
    if (model)
    {
        model->curstate.effects |= EF_MUZZLEFLASH;
        // With cl_lw off the server event may be the only view owner.
        // Keep this separate from the prediction slot and its ammunition.
        if (!first.id) first.eventWeapon = viewId;
        first.shot = true;
        // client 0259AABA and 0259AD75. Firing is a one second sequence.
        if (rotary)
        {
            if (first.rotaryAnimationTime < 0 || time - first.rotaryAnimationTime > 1.0)
            {
                Animate(viewId,model->curstate.modelindex,static_cast<int>(Sequence::Firing),true);
                first.rotaryAnimationTime = time;
                ++stats.rotaryAnimations;
            }
            else if (time < first.rotaryAnimationTime) first.rotaryAnimationTime = time;
        }
        else Animate(viewId,model->curstate.modelindex,predictedAnimation >= 0 ?
            predictedAnimation : 1 + RandomLong(0,1),true);
    }
    const float hand = rightHand && rightHand->value == 0 ? -13.f : 13.f;
    if (!rotary)
        Shell(args,mg::Mg3Shell,forward,right,up,model,1,model ? hand : 4.f);
    else if (model)
    {
        Shell(args,mg::M134Shell,forward,right,up,model,1,hand);
        Shell(args,mg::M134SecondShell,forward,right,up,model,2,-hand);
    }
    if (ev->EV_PlaySound)
        ev->EV_PlaySound(args.entindex,origin,CHAN_WEAPON,rotary ? mg::M134Fire : mg::Mg3Fire,
            1.f,.52f,0,94 + RandomLong(0,15));
    stats.impacts += PlayPenetratingBrushEffects(args,model != nullptr,forward,right,up,mg::ShotDistance,mg::ShotPenetrations,
        mg::PenetrationPower,mg::PenetrationDistance);
    if (local) ++stats.localEvents;
    else ++stats.remoteEvents;
}

void Mg3Fire(event_args_t* args)
{
    if (args) Fire(*args,mg::Family::Mg3,0);
}
void M134Fire(event_args_t* args)
{
    if (args && !args->bparam2) Fire(*args,mg::Family::M134,
        engine.GetClientTime ? engine.GetClientTime() : 0);
}
void M134Stop(event_args_t* args)
{
    if (args && args->entindex > 0 && args->entindex <= 32 && IsLocal(args->entindex))
    {
        first.rotaryAnimationTime = -1;
        ++stats.stopEvents;
    }
}
int ReceiveSpinSound(const char*,int size,void* data)
{
    if (size != mg::SpinSoundBytes || !data || !engine.GetEntityByIndex ||
        !engine.pEventAPI || !engine.pEventAPI->EV_PlaySound) return 1;
    const auto* packet = static_cast<const unsigned char*>(data);
    const int index = packet[2];
    if (!packet[0] || packet[1] > 1 || index < 1 || index > 32) return 1;
    const auto* local = engine.GetLocalPlayer ? engine.GetLocalPlayer() : nullptr;
    const auto* shooter = engine.GetEntityByIndex(index);
    if (!shooter || (local && local->index == index) || IsLocal(index)) return 1;
    float origin[3]; std::copy_n(shooter->origin,3,origin);
    engine.pEventAPI->EV_PlaySound(index,origin,CHAN_WEAPON,packet[1] ? mg::SpinDownSound : mg::SpinUpSound,
        packet[0] / 255.f,0,0,100);
    ++stats.spinSounds;
    return 1;
}
void Initialize()
{
    if (engine.pfnHookEvent)
    {
        engine.pfnHookEvent(mg::Mg3Event,Mg3Fire);
        engine.pfnHookEvent(mg::M134Event,M134Fire);
        engine.pfnHookEvent(mg::M134StopEvent,M134Stop);
    }
    if (engine.pfnHookUserMsg) engine.pfnHookUserMsg(mg::SpinSoundMessage,ReceiveSpinSound);
    if (engine.pfnGetCvarPointer)
    {
        localWeapons = engine.pfnGetCvarPointer("cl_lw");
        rightHand = engine.pfnGetCvarPointer("cl_righthand");
    }
    Reset();
}
void Receive(const WeaponCurrent& state)
{
    // A clip update during the same burst must not restart sequence 4
    // or discard a shot that the crosshair has yet to consume.
    if (state.state && first.eventWeapon && state.id == first.eventWeapon) return;
    if (!state.state || !state.id || state.id != first.id) Reset();
    else
    {
        // CSOWpnCur is reliable. A late predicted snapshot may still refer
        // to the start of the same burst, before the last confirmed shot.
        if (state.clip > first.confirmedClip && first.confirmedClip >= 0)
            first.presentedClip = first.heldClip = first.corrected.clip = -1;
        first.confirmedClip = state.clip;
        first.confirmedReserve = state.reserve;
        first.clip = first.reserve = -1;
    }
}
void SelectNative(int) { Reset(); }
int Clip() { return first.clip; }
int Reserve() { return first.reserve; }
bool CrosshairShot()
{
    const bool shot = first.shot;
    first.shot = false;
    return shot;
}

bool Predict(local_state_t* from,local_state_t* to,usercmd_t* cmd,int runFunctions,double time,unsigned seed)
{
    const auto* variant = mg::Find(from->client.m_iId);
    if (!variant || from->weapondata[ActiveWeaponSlot].m_iId != variant->id) return false;
    const auto* definition = FindWeaponDefinition(variant->id);
    if (!definition || definition->name != variant->classname) return false;
    ++stats.commands;
    const auto source = from->client;
    auto weapon = from->weapondata[ActiveWeaponSlot];
    from->client.m_iId = 0;
    downstream.HUD_PostRunCmd(from,to,cmd,runFunctions,time,seed);
    from->client.m_iId = variant->id;
    to->client.m_iId = variant->id;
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
    const bool rotary = mg::Rotary(*variant);
    const float dt = mg::StepSeconds(cmd->msec);
    if (predict && alive) mg::UnpackTimers(weapon,&to->client.m_flNextAttack);
    const bool ready = to->client.m_flNextAttack <= 0;
    const bool anchored = rotary && (weapon.m_iWeaponState & mg::CommandEndSpin);
    // The absolute spin deadline is tested at the end of this command.
    // Do not charge this step again to a new deadline set by rotate().
    if (anchored && predict && alive) weapon.fuser3 = std::max(-.001f,weapon.fuser3 - dt);
    auto sequence = mg::DecodeSequence(weapon.iuser1);
    int animation = -1;
    float spread{};
    bool fired{}, stopAnimation{};
    const auto rotate = [&](mg::RotaryAction action)
    {
        if (action.sequence == sequence) return;
        sequence = action.sequence;
        weapon.fuser3 = action.duration;
        animation = static_cast<int>(sequence);
        stopAnimation = action.stopEvent;
        if (mg::IsCoasting(sequence) || sequence == Sequence::Restarting)
            weapon.m_flTimeWeaponIdle = action.duration;
    };
    if (predict && alive && ready)
    {
        const bool attack = (cmd->buttons & IN_ATTACK) != 0;
        const bool reload = (cmd->buttons & IN_RELOAD) != 0;
        const bool canShoot = (source.iuser3 & 1) && !(source.iuser3 & 2);
        const bool transferring = weapon.m_fInReload != 0;
        const auto beginReload = [&]()
        {
            if (weapon.m_iClip >= mg::Clip || to->client.vuser4[1] <= 0) return false;
            if (rotary && !mg::CanReload(sequence,weapon.fuser3 <= 0))
            {
                if (mg::IsCoasting(sequence)) weapon.m_flNextPrimaryAttack = weapon.m_flNextSecondaryAttack = 1.f;
                return false;
            }
            weapon.m_fInReload = 1;
            to->client.m_flNextAttack = MasteryReloadTime(weapon,mg::ReloadTime(*variant));
            weapon.m_flTimeWeaponIdle = to->client.m_flNextAttack + .5f;
            weapon.fuser1 = mg::InitialAccuracy(*variant);
            weapon.m_fInZoom = 0;
            weapon.m_iWeaponState &= ~mg::WeaponStateDelay;
            animation = mg::ReloadAnimation(*variant);
            if (rotary)
            {
                sequence = Sequence::Reload;
                weapon.fuser3 = weapon.m_flNextPrimaryAttack = weapon.m_flNextSecondaryAttack = to->client.m_flNextAttack;
            }
            return true;
        };
        if (rotary && !transferring && !attack && !reload) rotate(mg::Release(sequence,weapon.fuser3 <= 0));
        if (transferring)
        {
            const int amount = std::max(0,std::min(mg::Clip - weapon.m_iClip,int(to->client.vuser4[1])));
            weapon.m_iClip += amount;
            to->client.vuser4[1] -= amount;
            weapon.m_fInReload = 0;
        }
        if (attack && weapon.m_flNextPrimaryAttack <= 0)
        {
            if (canShoot)
            {
                const bool loaded = weapon.m_iClip > 0;
                const auto action = rotary ? mg::Trigger(sequence,weapon.fuser3 <= 0,loaded) :
                    mg::RotaryAction{sequence,0,loaded};
                if (rotary) rotate(action);
                if (action.fire || !rotary)
                {
                    const float accuracy = ShotAccuracy(rotary, weapon.fuser1);
                    spread = mg::Spread(*variant,accuracy,(source.flags & FL_ONGROUND) != 0,
                        source.velocity[0] * source.velocity[0] + source.velocity[1] * source.velocity[1],
                        (weapon.m_iWeaponState & mg::WeaponStateMovingShot) != 0);
                    weapon.fuser1 = mg::AccuracyAfterTrigger(*variant,weapon.m_fInZoom);
                    weapon.m_fInZoom = std::min(weapon.m_fInZoom + 1,mg::MaximumNetworkShots);
                    weapon.m_iWeaponState |= mg::WeaponStateDelay;
                }
                if (action.fire)
                {
                    --weapon.m_iClip;
                    fired = true;
                    weapon.m_flNextPrimaryAttack = weapon.m_flNextSecondaryAttack =
                        MasteryShotTime(weapon,mg::CycleTime(*variant));
                    if (!rotary)
                    {
                        animation = 1 + (SharedSpread(seed + 4) >= 0 ? 1 : 0);
                        weapon.m_flTimeWeaponIdle = 1.6f;
                    }
                }
                else if (!loaded) weapon.m_flNextPrimaryAttack = rotary ? mg::CycleTime(*variant) : .2f;
            }
        }
        else if (reload && !weapon.m_fInReload && weapon.m_flNextPrimaryAttack < 0)
            beginReload();
        else if (!attack)
        {
            if (weapon.m_iWeaponState & mg::WeaponStateDelay)
            {
                weapon.m_iWeaponState &= ~mg::WeaponStateDelay;
                weapon.m_fInZoom = std::min(15,weapon.m_fInZoom);
                weapon.fuser2 = .4f;
            }
            if (weapon.m_fInZoom > 0 && weapon.fuser2 < 0)
            {
                --weapon.m_fInZoom;
                weapon.fuser2 = .0225f;
            }
            if (weapon.m_iClip != 0 || to->client.vuser4[1] <= 0 || weapon.m_flNextPrimaryAttack >= 0)
            {
                if (rotary) rotate(mg::Release(sequence,weapon.fuser3 <= 0));
                else if (weapon.m_flTimeWeaponIdle <= 0)
                {
                    animation = 0;
                    weapon.m_flTimeWeaponIdle = 2.f;
                }
            }
            else beginReload();
        }
        if (transferring && sequence == Sequence::Reload && !weapon.m_fInReload)
            rotate(mg::Release(sequence,weapon.fuser3 <= 0));
    }
    if (animation >= 0) to->client.weaponanim = animation;
    const auto& input = from->weapondata[ActiveWeaponSlot];
    const bool held = rotary && predict && alive && ready &&
        (source.iuser3 & 3) == 1 && (cmd->buttons & (IN_ATTACK | IN_RELOAD)) == IN_ATTACK &&
        !weapon.m_fInReload && !input.m_fInReload;
    const auto shotArgs = [&]()
    {
        event_args_t args{};
        args.ducking = (source.flags & FL_DUCKING) != 0;
        std::copy_n(to->client.origin,3,args.origin);
        std::copy_n(cmd->viewangles,3,args.angles);
        std::copy_n(to->client.velocity,3,args.velocity);
        args.iparam1 = int(source.punchangle[0] * 100);
        args.iparam2 = int(source.punchangle[1] * 100);
        return args;
    };
    if (runFunctions && alive)
    {
        const bool newView = first.id != variant->id || first.model != source.viewmodel;
        if (newView || predict != first.predict) Reset();
        if (stopAnimation || (rotary && !predict && sequence != Sequence::Firing)) first.rotaryAnimationTime = -1;
        if (!predict || !(cmd->buttons & IN_ATTACK) || weapon.m_fInReload || from->weapondata[ActiveWeaponSlot].m_fInReload)
            first.presentedClip = -1;
        if (predict && !(cmd->buttons & (IN_ATTACK | IN_RELOAD)) && !weapon.m_fInReload &&
            !from->weapondata[ActiveWeaponSlot].m_fInReload && first.confirmedClip >= 0 &&
            first.confirmedReserve == to->client.vuser4[1] && weapon.m_iClip > first.confirmedClip)
            weapon.m_iClip = first.confirmedClip;
        const int limit = rotary ? static_cast<int>(Sequence::Aborting) : mg::DrawAnimation(*variant);
        const auto* viewmodel = engine.GetViewModel ? engine.GetViewModel() : nullptr;
        const int desired = to->client.weaponanim;
        const bool reconcile = predict ? animation >= 0 || newView :
            desired != first.authoritativeAnimation && (!viewmodel || viewmodel->curstate.sequence != desired);
        if (!fired && desired >= 0 && desired <= limit && reconcile)
            Animate(variant->id,source.viewmodel,desired,predict && animation >= 0);
        first.id = variant->id;
        first.model = source.viewmodel;
        first.predict = predict;
        first.authoritativeAnimation = source.weaponanim;
        // Replaying an older snapshot can move the same round to the next
        // command. Simulate it normally, present it once per held burst.
        // A corrected spin transition is presentable only by its immediate
        // live successor with the same actual simulated firing state.
        const bool carry = !fired && held && first.corrected.clip >= 0 && seed == first.heldSeed + 1 &&
            input.iuser1 == static_cast<int>(Sequence::Firing) && input.m_iClip == first.corrected.clip &&
            input.m_flNextPrimaryAttack == first.corrected.primary;
        const bool newRound = (fired || carry) && (first.presentedClip < 0 || weapon.m_iClip < first.presentedClip);
        if (const auto* local = newRound && engine.GetLocalPlayer ? engine.GetLocalPlayer() : nullptr)
        {
            first.presentedClip = weapon.m_iClip;
            auto args = carry ? first.corrected.args : shotArgs();
            args.entindex = local->index;
            const unsigned shotSeed = carry ? first.heldSeed : seed;
            const float shotSpread = carry ? first.corrected.spread : spread;
            args.fparam1 = (SharedSpread(shotSeed) + SharedSpread(shotSeed + 1)) * shotSpread;
            args.fparam2 = (SharedSpread(shotSeed + 2) + SharedSpread(shotSeed + 3)) * shotSpread;
            Fire(args,variant->family,engine.GetClientTime ? engine.GetClientTime() : time,variant->id,animation);
            ++stats.predictedShots;
        }
        first.corrected.clip = -1;
        first.heldClip = held && !fired && mg::IsStarting(sequence) ? weapon.m_iClip : -1;
        first.heldSeed = seed;
        first.clip = predict ? weapon.m_iClip : -1;
        first.reserve = predict ? int(to->client.vuser4[1]) : -1;
    }
    else if (runFunctions) Reset();
    if (predict && alive)
    {
        const auto step = [dt](float& remaining) { remaining = std::max(-.001f,remaining - dt); };
        step(weapon.m_flNextPrimaryAttack);
        step(weapon.m_flNextSecondaryAttack);
        step(weapon.m_flTimeWeaponIdle);
        step(weapon.fuser2);
        if (!anchored) step(weapon.fuser3);
        step(to->client.m_flNextAttack);
        weapon.iuser1 = static_cast<int>(sequence);
        mg::StorePredictedTimers(weapon,to->client.m_flNextAttack);
    }
    if (!runFunctions)
    {
        // Do not play effects or draw random numbers on replay. Only the
        // latest revision of the last held command can supply a real shot.
        first.corrected.clip = -1;
        if (fired && held && first.heldClip == input.m_iClip && first.heldSeed == seed &&
            first.id == variant->id && first.model == source.viewmodel && mg::IsStarting(mg::DecodeSequence(input.iuser1)) &&
            WeaponPresentationAllowed(variant->id) && HumanKickWeaponPresentationAllowed(variant->id,source.viewmodel))
            first.corrected = {shotArgs(),spread,weapon.m_flNextPrimaryAttack,weapon.m_iClip};
    }
    to->weapondata[ActiveWeaponSlot] = weapon;
    return true;
}
void Diagnostics(std::ostream& out)
{
    out << ",\"machineguns\":{\"id\":" << first.id << ",\"predictedClip\":" << first.clip
        << ",\"predictedReserve\":" << first.reserve << ",\"commands\":" << stats.commands
        << ",\"predictedShots\":" << stats.predictedShots << ",\"localEvents\":" << stats.localEvents
        << ",\"remoteEvents\":" << stats.remoteEvents << ",\"shells\":" << stats.shells
        << ",\"rotaryAnimations\":" << stats.rotaryAnimations << ",\"spinSounds\":" << stats.spinSounds
        << ",\"modelSpinSounds\":" << stats.modelSpinSounds << ",\"modelReloadSounds\":" << stats.modelReloadSounds
        << ",\"stopEvents\":" << stats.stopEvents << ",\"impacts\":" << stats.impacts << '}';
}
constexpr int Mg3Ids[]{45,77}, M134Ids[]{59,76};
constexpr auto Descriptor(std::span<const int> ids,int order,crosshair::Parameters crosshair,void (*init)(),
    void (*diagnostics)(std::ostream&))
{
    return WeaponModule{
        .ids=ids,.order=order,.initialize=init,.reset=Reset,.videoInit=Reset,
        .nativeWeaponChanged=SelectNative,.receive=Receive,.predict=Predict,.diagnostics=diagnostics,
        .ammoKind=hud_style::AmmoKind::Magazine,.ammoSprite=mg::AmmoAtlas,.ammoRect={72,96,72,96},
        .crosshair=crosshair,.crosshairShot=CrosshairShot,.predictedClip=Clip,.predictedReserve=Reserve};
}
// Original HW +3c/+40/+5c/+60. The two pairs share their crosshair records.
constinit const WeaponModule Mg3Module = Descriptor(Mg3Ids,51,{6,3,140,3},Initialize,Diagnostics);
constinit const WeaponModule M134Module{
    .ids=M134Ids,.order=52,.ammoKind=hud_style::AmmoKind::Magazine,.ammoSprite=mg::AmmoAtlas,
    .ammoRect={72,96,72,96},.crosshair={6,3,0,3},.crosshairShot=CrosshairShot,.predictedClip=Clip,.predictedReserve=Reserve};
const WeaponModuleRegistration Mg3Registration{Mg3Module}, M134Registration{M134Module};
}

static void DrawMachinegunFlash(const mg::FlashEvent& flash, const cl_entity_t& entity)
{
    auto* fx = engine.pEfxAPI;
    auto* events = engine.pEventAPI;
    if (!fx || !fx->CL_TempEntAlloc || !events || !events->EV_FindModelIndex ||
        !studio.GetModelByIndex || !engine.GetClientTime || !engine.pfnRandomLong) return;
    const auto& sprite = *flash.sprite;
    const int index = events->EV_FindModelIndex(sprite.path);
    auto* model = index > 0 ? studio.GetModelByIndex(index) : nullptr;
    if (!model || model->type != mod_sprite || model->numframes != sprite.frames ||
        std::strncmp(model->name,sprite.path,sizeof(model->name))) return;

    float origin[3];
    std::copy_n(entity.attachment[0],3,origin);
    auto* temp = fx->CL_TempEntAlloc(origin,model);
    if (!temp) return;
    temp->flags = 0;
    temp->die = float(double(engine.GetClientTime()) + .01);
    temp->frameMax = float(sprite.frames);
    temp->fadeSpeed = .5f;
    temp->bounceFactor = 1.f;
    temp->callback = nullptr;
    temp->hitcallback = nullptr;
    auto& state = temp->entity.curstate;
    state.scale = flash.scale;
    state.rendermode = kRenderTransAdd;
    state.renderamt = 255;
    state.renderfx = kRenderFxNone;
    state.rendercolor = {255,255,255};
    state.frame = float(RandomLong(0,sprite.frames - 1));
    state.framerate = 0.f;
    temp->entity.baseline.renderamt = 0;
    std::fill_n(temp->entity.baseline.origin,3,0.f);
    std::fill_n(state.angles,3,0.f);
    std::fill_n(temp->entity.angles,3,0.f);
    if (flash.roll) temp->entity.angles[2] = float(RandomLong(0,359));
}

bool MachinegunStudioEvent(const mstudioevent_t* event,const cl_entity_t* entity)
{
    if (!event || (event->event != 5001 && event->event != 5007) || !entity || !entity->model ||
        !engine.GetViewModel || entity != engine.GetViewModel()) return false;
    const auto& model = entity->model->name;
    const std::string_view modelName(model,strnlen(model,sizeof(model)));
    const bool rotary = modelName == mg::Variants[2].viewModel || modelName == mg::Variants[3].viewModel;
    const std::string_view sample(event->options,strnlen(event->options,sizeof(event->options)));
    if (event->event == 5001)
    {
        if (!rotary && modelName != mg::Variants[0].viewModel && modelName != mg::Variants[1].viewModel) return false;
        const auto flash = mg::DecodeFlash(rotary,sample);
        if (!flash.sprite) return false;
        DrawMachinegunFlash(flash,*entity);
        // A failed allocation must not reinterpret the CSO code as a stock flash.
        return true;
    }
    if (!rotary) return false;
    const bool spin = sample == mg::SpinUpSound || sample == mg::SpinDownSound;
    if (!spin && std::none_of(std::begin(mg::M134ReloadSounds),std::end(mg::M134ReloadSounds),
        [sample](const char* path){return sample == path;})) return false;
    // Original HUD_StudioEvent 5007 at 02A418F9 uses attachment 0 and CHAN_WEAPON.
    if (auto* ev = engine.pEventAPI; ev && ev->EV_PlaySound)
    {
        float origin[3];
        std::copy_n(entity->attachment[0],3,origin);
        ev->EV_PlaySound(entity->index,origin,CHAN_WEAPON,event->options,1.f,.8f,0,100);
        if (spin) ++stats.modelSpinSounds;
        else ++stats.modelReloadSounds;
    }
    return true;
}
}
