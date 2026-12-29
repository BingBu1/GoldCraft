// SPDX-License-Identifier: GPL-3.0-or-later
#include "mastery_prediction.hpp"
#include "weapon_module.hpp"
#include "weapon_inventory.hpp"
#include "original_gun_effects.hpp"
#include "../scenario/core/human_kick.hpp"
#include "../shared_random.hpp"
#include "../../weapons/balrog_guns.hpp"
#include "../../weapons/balrog_prediction.hpp"
#include <event_api.h>
#include <event_args.h>
#include <pm_defs.h>
#include <algorithm>
#include <bit>
#include <ostream>

namespace csol::client {
namespace {
namespace gun = balrog::gun3;
int clip = -1, reserve = -1, modelId{}, previousSequence = -1;
bool presented{}, crosshairShot{};
std::uint64_t predictions{}, events{};

void FireEvent(event_args_t* args)
{
    if (PlayBalrog3FireEvent(args)) crosshairShot = true;
    ++events;
}
void Reset()
{
    clip = reserve = -1; modelId = 0; previousSequence = -1;
    presented = crosshairShot = false;
}
void Initialize()
{
    if (engine.pfnHookEvent) engine.pfnHookEvent(gun::Event, FireEvent);
    Reset();
}
void Receive(const WeaponCurrent& current)
{
    clip = reserve = -1;
    if ((current.id != gun::Id && current.id != gun::BId) || !current.state) Reset();
}
bool Predict(local_state_t* from, local_state_t* to, usercmd_t* command,
    int runFunctions, double time, unsigned seed)
{
    const auto* identity = gun::Find(from->client.m_iId);
    const auto* definition = identity ? FindWeaponDefinition(identity->id) : nullptr;
    if (!identity || from->client.m_iId != from->weapondata[ActiveWeaponSlot].m_iId ||
        !definition || definition->name != identity->classname)
    {
        if (runFunctions) Reset();
        return false;
    }
    ++predictions;
    const auto source = from->client;
    auto weapon = from->weapondata[ActiveWeaponSlot];
    balrog::Balrog3State state{balrog::UnpackCount({weapon.fuser2, weapon.fuser3}).value_or(0),
        (weapon.m_iWeaponState & 1) != 0};
    from->client.m_iId = 0;
    downstream.HUD_PostRunCmd(from, to, command, runFunctions, time, seed);
    from->client.m_iId = to->client.m_iId = identity->id;
    to->client.viewmodel = source.viewmodel; to->client.weaponanim = source.weaponanim;
    to->client.m_flNextAttack = source.m_flNextAttack;
    to->client.iuser3 = source.iuser3; to->client.fov = source.fov;
    std::copy_n(source.vuser4, 3, to->client.vuser4);
    to->playerstate.oldbuttons = command->buttons;
    const PredictedMagazine magazine{to->client.vuser4[1], enchantPrediction.FreeReload(weapon.m_iId)};
    int animation = -1;
    bool fired{};
    float spread{};
    const bool alive = source.health > 0 && !source.deadflag;
    const auto conditions = balrog::UnpackConditions(weapon.iuser1);
    const auto originalAccuracy = balrog::UnpackAccuracy({weapon.m_flPumpTime, weapon.m_fNextAimBonus});
    if (originalAccuracy) weapon.fuser1 = *originalAccuracy;
    const bool prediction = conditions && originalAccuracy && balrog::UnpackCount({weapon.fuser2, weapon.fuser3}) && (!engine.pfnGetCvarFloat || engine.pfnGetCvarFloat("cl_lw") != 0);
    const auto reload = [&] {
        if (weapon.m_iClip >= gun::Clip || !magazine.Available()) return;
        weapon.m_fInReload = 1;
        to->client.m_flNextAttack = MasteryReloadTime(weapon, balrog::Balrog3Base.reloadTime);
        weapon.m_flTimeWeaponIdle = to->client.m_flNextAttack + .5f;
        animation = 1;
        if (to->client.fov != 90)
        {
            to->client.fov = 90;
            weapon.m_flNextSecondaryAttack = .3f;
        }
        weapon.fuser1 = balrog::Balrog3Base.accuracy; state.shots = 0;
    };
    if (prediction && alive && source.m_flNextAttack <= 0)
    {
        if (weapon.m_fInReload)
        {
            magazine.Load(weapon.m_iClip, gun::Clip);
            weapon.m_fInReload = 0;
        }
        const int buttons = command->buttons;
        const bool canShoot = (source.iuser3 & 1) && !(source.iuser3 & 2);
        if ((buttons & IN_ATTACK2) && weapon.m_flNextSecondaryAttack <= 0)
        {
            to->client.fov = source.fov == 90 ? balrog::Balrog3Base.zoomFov : 90.f;
            weapon.m_flNextSecondaryAttack = .3f;
        }
        else if ((buttons & IN_ATTACK) && weapon.m_flNextPrimaryAttack <= 0 && canShoot)
        {
            spread = balrog::Balrog3PrimarySpread(balrog::Balrog3Base, state.bcs, weapon.fuser1,
                conditions->deadline, conditions->forceStand, (source.flags & FL_ONGROUND) != 0);
            int ammunition = int(to->client.vuser4[1]);
            const auto trigger = state.BeginTrigger(weapon.m_iClip, magazine.free ? gun::Clip : ammunition);
            if (trigger.fire)
            {
                if (!trigger.bcs || !magazine.free) state.Consume(weapon.m_iClip, ammunition);
                to->client.vuser4[1] = float(ammunition);
                weapon.fuser1 = trigger.accuracy;
                weapon.m_iWeaponState |= 2;
                weapon.m_flNextPrimaryAttack = weapon.m_flNextSecondaryAttack = MasteryShotTime(weapon, trigger.cycleTime);
                weapon.m_flTimeWeaponIdle = 2.f;
                fired = true;
            }
        }
        else if ((buttons & IN_RELOAD) && !weapon.m_fInReload && weapon.m_flNextPrimaryAttack < 0) reload();
        else if (!(buttons & (IN_ATTACK | IN_ATTACK2)))
        {
            // Client025D1FE1's delayed-fire adjustment precedes WeaponIdle.
            if (weapon.m_iWeaponState & 2)
            {
                weapon.m_iWeaponState &= ~2;
                if (state.shots < 16) state.shots = std::bit_cast<std::int32_t>(std::uint32_t(state.shots) + 4u);
            }
            if (!weapon.m_iClip && magazine.Available() && weapon.m_flNextPrimaryAttack < 0) reload();
            else
            {
                // Client026173AB/B5 resets the count whenever Idle is called,
                // even before its animation deadline; it preserves BCS.
                state.Idle();
                if (weapon.m_flTimeWeaponIdle <= 0) { animation = 0; weapon.m_flTimeWeaponIdle = 25.f; }
            }
        }
    }
    if (animation >= 0) to->client.weaponanim = animation;
    if (runFunctions && alive)
    {
        const bool reconcile = prediction ? animation >= 0 : source.weaponanim != previousSequence;
        const int sequence = to->client.weaponanim;
        if (!fired && sequence >= 0 && sequence <= 4 &&
            (reconcile || !presented || modelId != source.viewmodel))
        {
            const auto* viewmodel = engine.GetViewModel ? engine.GetViewModel() : nullptr;
            ReconcileWeaponAnimation(identity->id, source.viewmodel, sequence,
                viewmodel ? viewmodel->curstate.body : 0, animation >= 0);
        }
        presented = true; modelId = source.viewmodel; previousSequence = source.weaponanim;
        if (fired && WeaponPresentationAllowed(identity->id))
        {
            const auto* local = engine.GetLocalPlayer ? engine.GetLocalPlayer() : nullptr;
            if (local)
            {
                event_args_t args{};
                args.entindex = local->index; args.ducking = (source.flags & FL_DUCKING) != 0;
                std::copy_n(to->client.origin, 3, args.origin);
                std::copy_n(command->viewangles, 3, args.angles);
                std::copy_n(to->client.velocity, 3, args.velocity);
                args.iparam1 = int(source.punchangle[0] * 100);
                args.iparam2 = int(source.punchangle[1] * 100);
                args.fparam1 = (SharedSpread(seed) + SharedSpread(seed + 1)) * spread;
                args.fparam2 = (SharedSpread(seed + 2) + SharedSpread(seed + 3)) * spread;
                args.bparam1 = state.bcs;
                if (PlayBalrog3FireEvent(&args)) crosshairShot = true;
                ++events;
            }
        }
    }
    else if (runFunctions) presented = false;
    const float dt = command->msec / 1000.f;
    weapon.m_flNextPrimaryAttack = std::max(-.001f, weapon.m_flNextPrimaryAttack - dt);
    weapon.m_flNextSecondaryAttack = std::max(-.001f, weapon.m_flNextSecondaryAttack - dt);
    weapon.m_flTimeWeaponIdle = std::max(-.001f, weapon.m_flTimeWeaponIdle - dt);
    to->client.m_flNextAttack = std::max(-.001f, to->client.m_flNextAttack - dt);
    weapon.m_iWeaponState = (weapon.m_iWeaponState & ~1) | (state.bcs ? 1 : 0);
    const auto countWire = balrog::PackCount(state.shots);
    weapon.fuser2 = countWire.low; weapon.fuser3 = countWire.high;
    const auto accuracyWire = balrog::PackAccuracy(weapon.fuser1);
    weapon.m_flPumpTime = accuracyWire.low; weapon.m_fNextAimBonus = accuracyWire.high;
    to->weapondata[ActiveWeaponSlot] = weapon;
    if (runFunctions && prediction) { clip = weapon.m_iClip; reserve = int(to->client.vuser4[1]); }
    return true;
}
void Diagnostics(std::ostream& out)
{
    out << ",\"balrog3\":{\"predictions\":" << predictions << ",\"events\":" << events
        << ",\"clip\":" << clip << ",\"reserve\":" << reserve << '}';
}
constexpr int Ids[]{gun::Id, gun::BId};
constinit const WeaponModule Module{
    .ids = Ids, .order = 68,
    .initialize = Initialize, .reset = Reset, .videoInit = Reset, .receive = Receive,
    .predict = Predict, .diagnostics = Diagnostics,
    .ammoKind = hud_style::AmmoKind::Magazine,
    .ammoSprite = "sprites/csol/640hud3_v2.spr", .ammoRect = {222,246,64,88},
    .crosshair = {6,2,0,1},
    .crosshairShot = +[] { const bool value = crosshairShot; crosshairShot = false; return value; },
    .predictedClip = +[] { return clip; }, .predictedReserve = +[] { return reserve; }};
const WeaponModuleRegistration Registration{Module};
}
}
