// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "mastery_prediction.hpp"
#include "weapon_module.hpp"
#include "weapon_inventory.hpp"
#include "original_gun_effects.hpp"
#include "../shared_random.hpp"
#include "../scenario/core/human_kick.hpp"
#include "../../weapons/balrog5_state.hpp"
#include "../../weapons/balrog7_state.hpp"
#include "../../weapons/balrog_prediction.hpp"
#include <event_api.h>
#include <event_args.h>
#include <pm_defs.h>
#include <algorithm>
#include <cmath>
#include <ostream>

namespace csol::client::balrog_rifle
{
// Client02618BB0/02619FB0 and0261A9E0/0261C050. All persistent state is
// in the command snapshot; these per-module fields only present the HUD.
template<int Family> struct Prediction
{
    static_assert(Family == 5 || Family == 7);
    static constexpr int Capacity = Family == 5 ? balrog::gun5::Clip : balrog::gun7::Clip;
    static inline int clip{-1}, reserve{-1}, model{}, previousSequence{-1};
    static inline bool presented{}, shot{};
    static inline std::uint64_t predictions{}, events{};
    static const auto* Find(int id)
    {
        if constexpr (Family == 5) return balrog::gun5::Find(id);
        else return balrog::gun7::Find(id);
    }
    static const balrog::BaseProperties& Properties()
    { if constexpr (Family == 5) return balrog::Balrog5Base; else return balrog::Balrog7Base; }
    static bool Fire(event_args_t* args)
    {
        ++events;
        const bool visible = Family == 5 ? PlayBalrog5FireEvent(args) : PlayBalrog7FireEvent(args);
        shot |= visible;
        return visible;
    }
    static void Event(event_args_t* args) { Fire(args); }
    static void Reset()
    { clip = reserve = -1; model = 0; previousSequence = -1; presented = shot = false; }
    static void Initialize()
    {
        if (engine.pfnHookEvent)
            engine.pfnHookEvent(Family == 5 ? balrog::gun5::Event : balrog::gun7::Event, Event);
        Reset();
    }
    static void Receive(const WeaponCurrent& current)
    { clip = reserve = -1; if (!current.state || !Find(current.id)) Reset(); }
    static void Diagnostics(std::ostream& out)
    {
        out << R"(,"balrog)" << Family << R"(":{"predictions":)" << predictions
            << R"(,"events":)" << events << R"(,"clip":)" << clip << R"(,"reserve":)" << reserve << '}';
    }
    static bool Predict(local_state_t* from, local_state_t* to, usercmd_t* cmd,
        int runFunctions, double time, unsigned seed)
    {
        const auto* identity = Find(from->client.m_iId);
        const auto* definition = identity ? FindWeaponDefinition(identity->id) : nullptr;
        if (!identity || from->weapondata[ActiveWeaponSlot].m_iId != identity->id ||
            !definition || definition->name != identity->classname)
        { if (runFunctions) Reset(); return false; }
        ++predictions;
        const auto source = from->client;
        auto weapon = from->weapondata[ActiveWeaponSlot];
        from->client.m_iId = 0;
        downstream.HUD_PostRunCmd(from, to, cmd, runFunctions, time, seed);
        from->client.m_iId = to->client.m_iId = identity->id;
        to->client.viewmodel = source.viewmodel; to->client.weaponanim = source.weaponanim;
        to->client.m_flNextAttack = source.m_flNextAttack;
        to->client.iuser3 = source.iuser3; to->client.fov = source.fov;
        std::copy_n(source.vuser4, 3, to->client.vuser4);
        to->playerstate.oldbuttons = cmd->buttons;
        const auto count = balrog::UnpackCount({weapon.fuser2, weapon.fuser3});
        const auto accuracy = balrog::UnpackAccuracy({weapon.m_flPumpTime, weapon.m_fNextAimBonus});
        const auto conditions = balrog::UnpackConditions(weapon.iuser1);
        const bool predict = count && accuracy && conditions &&
            (!engine.pfnGetCvarFloat || engine.pfnGetCvarFloat("cl_lw") != 0);
        auto shots = count.value_or(0);
        if (accuracy) weapon.fuser1 = *accuracy;
        const bool alive = source.health > 0 && !source.deadflag;
        const auto& properties = Properties();
        int animation = -1;
        bool fired{};
        float spread{};
        const auto zoom = [&] {
            const bool entering = to->client.fov == properties.normalFov;
            to->client.fov = entering ? properties.zoomFov : properties.normalFov;
            if constexpr (Family == 5)
                if (entering) { weapon.m_flTimeWeaponIdle = 9.4f; animation = 0; }
            weapon.m_flNextSecondaryAttack = .3f;
        };
        const auto reload = [&] {
            if (weapon.m_iClip >= Capacity || to->client.vuser4[1] <= 0) return;
            weapon.m_fInReload = 1;
            to->client.m_flNextAttack = MasteryReloadTime(weapon, properties.reloadTime);
            weapon.m_flTimeWeaponIdle = to->client.m_flNextAttack + .5f;
            animation = 4;
            if (to->client.fov != properties.normalFov) zoom();
            // DefaultReload sends its action first. B5 entering zoom is
            // impossible here, so it cannot replace the reload action.
            weapon.fuser1 = Family == 5 ? properties.stackAccuracy[0] : properties.balrog7Accuracy[0];
            shots = 0; weapon.m_iWeaponState &= ~4;
            if constexpr (Family == 7) weapon.m_iWeaponState &= ~2;
        };
        if (predict && alive && source.m_flNextAttack <= 0)
        {
            if (weapon.m_fInReload)
            {
                const int amount = std::max(0, std::min(Capacity - weapon.m_iClip, int(to->client.vuser4[1])));
                weapon.m_iClip += amount; to->client.vuser4[1] -= amount; weapon.m_fInReload = 0;
            }
            const int buttons = cmd->buttons;
            if ((buttons & IN_ATTACK2) && weapon.m_flNextSecondaryAttack <= 0) zoom();
            else if ((buttons & IN_ATTACK) && weapon.m_flNextPrimaryAttack <= 0 &&
                (source.iuser3 & 1) && !(source.iuser3 & 2))
            {
                const float speed = float(std::sqrt(double(source.velocity[0] * source.velocity[0] +
                    source.velocity[1] * source.velocity[1])));
                const balrog::FirearmPrimaryInput input{weapon.fuser1, source.fov, speed,
                    conditions->deadline, conditions->forceStand,
                    (source.flags & FL_ONGROUND) != 0, (source.flags & FL_DUCKING) != 0};
                balrog::FirearmPrimaryParameters primary;
                if constexpr (Family == 5) primary = balrog::gun5::Primary(properties, input);
                else primary = balrog::gun7::Primary(properties, input);
                bool canFire;
                if constexpr (Family == 5)
                { balrog::gun5::State state; state.shots = shots; canFire = state.BeginTrigger(weapon.m_iClip); shots = state.shots; weapon.fuser1 = state.accuracy; }
                else
                { balrog::gun7::State state; state.shots = shots; canFire = state.BeginTrigger(weapon.m_iClip).fire; shots = state.shots; weapon.fuser1 = state.accuracy; }
                weapon.m_iWeaponState |= 4;
                if (canFire)
                {
                    --weapon.m_iClip; spread = primary.spread; fired = true;
                    weapon.m_flNextPrimaryAttack = weapon.m_flNextSecondaryAttack = MasteryShotTime(weapon, primary.interval);
                    weapon.m_flTimeWeaponIdle = Family == 5 ? 1.5f : 1.6f;
                }
                else weapon.m_flNextPrimaryAttack = .2f;
            }
            else if ((buttons & IN_RELOAD) && !weapon.m_fInReload && weapon.m_flNextPrimaryAttack < 0) reload();
            else if (!(buttons & (IN_ATTACK | IN_ATTACK2)))
            {
                // Client025D1FE1: release delay runs before Idle, even while
                // the idle animation timer is positive. Rifle count persists.
                if (weapon.m_iWeaponState & 4)
                { weapon.m_iWeaponState &= ~4; if (shots < 16) shots = std::bit_cast<std::int32_t>(std::uint32_t(shots) + 4u); }
                if (!weapon.m_iClip && to->client.vuser4[1] > 0 && weapon.m_flNextPrimaryAttack < 0) reload();
                else
                {
                    if constexpr (Family == 7) weapon.m_iWeaponState &= ~2;
                    if (weapon.m_flTimeWeaponIdle <= 0)
                    {
                        animation = 0;
                        weapon.m_flTimeWeaponIdle = Family == 5 ? (to->client.fov == properties.normalFov ? 14.6f : 9.4f) : 20.f;
                    }
                }
            }
        }
        if (animation >= 0) to->client.weaponanim = animation;
        if (runFunctions && alive)
        {
            const bool reconcile = predict ? animation >= 0 : source.weaponanim != previousSequence;
            const int sequence = to->client.weaponanim;
            if (!fired && sequence >= 0 && sequence <= 5 && (reconcile || !presented || model != source.viewmodel))
            {
                const auto* vm = engine.GetViewModel ? engine.GetViewModel() : nullptr;
                ReconcileWeaponAnimation(identity->id, source.viewmodel, sequence, vm ? vm->curstate.body : 0, animation >= 0);
            }
            presented = true; model = source.viewmodel; previousSequence = source.weaponanim;
            if (fired && WeaponPresentationAllowed(identity->id))
                if (const auto* local = engine.GetLocalPlayer ? engine.GetLocalPlayer() : nullptr)
                {
                    event_args_t args{}; args.entindex = local->index;
                    args.ducking = (source.flags & FL_DUCKING) != 0;
                    std::copy_n(to->client.origin, 3, args.origin); std::copy_n(cmd->viewangles, 3, args.angles);
                    std::copy_n(to->client.velocity, 3, args.velocity);
                    args.iparam1 = int(source.punchangle[0] * 100); args.iparam2 = int(source.punchangle[1] * 100);
                    args.fparam1 = (SharedSpread(seed) + SharedSpread(seed + 1)) * spread;
                    args.fparam2 = (SharedSpread(seed + 2) + SharedSpread(seed + 3)) * spread;
                    args.bparam1 = (weapon.m_iWeaponState & 2) != 0;
                    Fire(&args);
                }
        }
        else if (runFunctions) presented = false;
        const float dt = cmd->msec / 1000.f;
        weapon.m_flNextPrimaryAttack = std::max(-.001f, weapon.m_flNextPrimaryAttack - dt);
        weapon.m_flNextSecondaryAttack = std::max(-.001f, weapon.m_flNextSecondaryAttack - dt);
        weapon.m_flTimeWeaponIdle = std::max(-.001f, weapon.m_flTimeWeaponIdle - dt);
        to->client.m_flNextAttack = std::max(-.001f, to->client.m_flNextAttack - dt);
        if (predict)
        {
            const auto countWire = balrog::PackCount(shots);
            weapon.fuser2 = countWire.low; weapon.fuser3 = countWire.high;
            const auto accuracyWire = balrog::PackAccuracy(weapon.fuser1);
            weapon.m_flPumpTime = accuracyWire.low; weapon.m_fNextAimBonus = accuracyWire.high;
        }
        to->weapondata[ActiveWeaponSlot] = weapon;
        if (runFunctions) { clip = predict ? weapon.m_iClip : -1; reserve = predict ? int(to->client.vuser4[1]) : -1; }
        return true;
    }
};
}
