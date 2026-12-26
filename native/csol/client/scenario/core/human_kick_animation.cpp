// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../runtime.hpp"
#include "../../weapons/weapons.hpp"
#include "../../weapons/weapon_switch.hpp"
#include "../../studio_event_context.hpp"
#include "human_kick.hpp"
#include "human_kick_animation_state.hpp"
#include <cstring>

namespace csol::client
{
namespace
{
human_kick_detail::AnimationOverlay animation;
int* sequence{};
float* started{};
DWORD owner{};
int lastPresentedWeapon{}, lastPresentedModel{};
bool Owner() { return owner && owner == GetCurrentThreadId(); }
std::uintptr_t Model(int index)
{
    return index > 0 && engine.hudGetModelByIndex ?
        reinterpret_cast<std::uintptr_t>(engine.hudGetModelByIndex(index)) : 0;
}
bool Foot(std::uintptr_t address)
{
    const auto* model = reinterpret_cast<const model_t*>(address);
    return model && !std::strcmp(model->name, scenario::human_kick::FootModel);
}
}
void InitializeHumanKickAnimation()
{
    owner = GetCurrentThreadId();
    weaponSwitch = {};
    animation.Reset();
    lastPresentedWeapon = lastPresentedModel = 0;
    void* a{}; void* b{};
    if (api->ResolveGameSymbol(api->GetEngineBase(), "cl_weaponsequence", MH_GAMESYMBOL_KIND_GLOBAL, &a) != MH_GAMESYMBOL_OK ||
        api->ResolveGameSymbol(api->GetEngineBase(), "cl_weaponstarttime", MH_GAMESYMBOL_KIND_GLOBAL, &b) != MH_GAMESYMBOL_OK ||
        !a || !b || !engine.GetViewModel || !engine.hudGetModelByIndex || !engine.GetClientTime || !engine.pfnClientCmd)
    {
        sequence = nullptr; started = nullptr;
        if (engine.pfnClientCmd) engine.pfnClientCmd("setinfo csol_kick_phase 0\n");
        return;
    }
    sequence = static_cast<int*>(a); started = static_cast<float*>(b);
    engine.pfnClientCmd("setinfo csol_kick_phase 1\n");
}
void ResetHumanKickAnimation()
{
    if (Owner()) { animation.Reset(); weaponSwitch = {}; lastPresentedWeapon = lastPresentedModel = 0; }
}
void HumanKickAnimationSnapshot(const scenario::human_kick::Snapshot& previous,
    const scenario::human_kick::Snapshot& current)
{
    if (!Owner() || !sequence || !started) return;
    namespace kick = scenario::human_kick;
    if (previous.life != current.life) { animation.Reset(); weaponSwitch = {}; }
    if (!(current.flags & kick::Enabled)) { animation.Reset(); return; }
    if (current.flags & kick::Active)
    {
        if (previous.life == current.life && (previous.flags & kick::Active)) return;
        weaponSwitch = {};
        const auto* viewmodel = engine.GetViewModel();
        auto model = reinterpret_cast<std::uintptr_t>(viewmodel ? viewmodel->model : nullptr);
        const int weapon = ActiveWeaponHudId();
        // Consecutive kicks can complete before the renderer has replaced the
        // previous Foot. Retain the already acknowledged weapon model identity.
        if (Foot(model))
        {
            if (animation.Pending() && animation.Owner().weapon == weapon) model = animation.Owner().model;
            else if (lastPresentedWeapon == weapon) model = Model(lastPresentedModel);
        }
        if (Foot(model)) { animation.Reset(); return; }
        animation.Begin(current.life, {weapon, model, *sequence, *started}, float(engine.GetClientTime()));
    }
    else if (previous.flags & kick::Active)
    {
        const auto restore = animation.End(current.life, (current.flags & kick::ResumePhase) != 0,
            ActiveWeaponHudId(), *sequence);
        if (restore) *started = *restore;
    }
}
bool HumanKickWeaponPresentationAllowed(int, int viewmodel)
{
    if (!Owner()) return true;
    if (HumanKickActive()) return false;
    return !animation.Pending() || !Foot(Model(viewmodel));
}
void HumanKickPredictionFinished(int weapon, int viewmodel, bool presented)
{
    if (!Owner() || !presented) return;
    if (weaponSwitch.weapon == weapon) weaponSwitch = {};
    lastPresentedWeapon = weapon; lastPresentedModel = viewmodel;
    if (animation.Pending()) animation.Predicted(weapon, Model(viewmodel));
}
// V_CalcRefdef has installed the actual viewmodel. Commit once, before the
// renderer reads the shared weapon clock for both the event and draw passes.
void PresentWeaponSwitch(const ref_params_t& params)
{
    auto& pending = weaponSwitch;
    using ServerPose = WeaponSwitch::ServerPose;
    if (!pending.model || (pending.shown && pending.serverPose != ServerPose::Confirm) || !Owner()) return;
    const bool predicted = pending.serverPose == ServerPose::None;
    const int current = pending.openingView ? 0 : pending.awaitingFrom ? pending.awaitingFrom : pending.weapon;
    // In the early datagram case the old weapon must have actually been
    // presented. Neither a replay nor an unchanged model is a switch.
    const bool stale = pending.awaitingFrom && (lastPresentedWeapon != current ||
        lastPresentedModel <= 0 || lastPresentedModel == pending.model);
    if (!sequence || !started || !engine.pfnWeaponAnim || !engine.pfnGetCvarFloat ||
        params.health <= 0 || params.intermission || params.spectator || params.demoplayback ||
        pending.player != params.playernum + 1 || params.viewentity != pending.player || params.onlyClientDraw ||
        stale || current != ActiveWeaponHudId() || (engine.pfnGetCvarFloat("cl_lw") != 0) != predicted ||
        animation.Pending() || HumanKickActive())
    {
        pending = {};
        return;
    }
    const auto* vm = engine.GetViewModel();
    if (!vm || !vm->model || vm->curstate.modelindex != pending.model ||
        vm->model != engine.hudGetModelByIndex(pending.model))
    {
        if (predicted) pending.model = 0;
        else pending = {};
        return;
    }
    if (vm->model->type != mod_studio || Foot(reinterpret_cast<std::uintptr_t>(vm->model)) ||
        (pending.openingView && std::strncmp(vm->model->name, pending.openingView, sizeof(vm->model->name))) ||
        !StudioSequence(static_cast<const studiohdr_t*>(vm->model->cache.data), pending.sequence))
    {
        pending = {};
        return;
    }
    if (pending.serverPose == ServerPose::Confirm)
    {
        // SVC_WEAPONANIM clears the clock. Keep the actual first render
        // only for the same model and sequence, never for a different action.
        if (*started == 0 && *sequence == pending.sequence && vm->curstate.sequence == pending.sequence &&
            vm->curstate.animtime > 0.f && vm->curstate.animtime <= params.time)
            *started = vm->curstate.animtime;
        pending = {};
        return;
    }
    if (!predicted && *started != pending.playingSince)
    {
        // The reliable animation already arrived or playback has advanced.
        pending = {};
        return;
    }
    pending.shown = true;
    if (predicted && pending.playingSince > 0.f)
    {
        if (*started == pending.playingSince && *sequence == pending.sequence) return;
        // A transient grant in the opening inventory batch can reset both
        // globals while the actual starting gun is already being drawn.
        if (!*started && !*sequence && vm->curstate.sequence == pending.sequence &&
            vm->curstate.animtime == pending.playingSince && pending.playingSince <= params.time)
        {
            *sequence = pending.sequence;
            *started = pending.playingSince;
            return;
        }
    }
    engine.pfnWeaponAnim(pending.sequence, vm->curstate.body);
}
void ReconcileWeaponAnimation(int weapon, int viewmodel, int nextSequence, int body, bool newAction)
{
    if (!newAction && Owner() && sequence && started && animation.Pending())
        if (const auto restore = animation.Reconcile(weapon, Model(viewmodel), nextSequence))
        { *sequence = nextSequence; *started = *restore; return; }
    // Preserve the first rendered frame through the first live passive
    // reconciliation. A real attack/reload must restart even the same clip.
    if (weaponSwitch.shown && weaponSwitch.weapon == weapon && Owner())
    {
        const bool keep = !newAction && weaponSwitch.model == viewmodel &&
            weaponSwitch.sequence == nextSequence && sequence && *sequence == nextSequence;
        weaponSwitch = {};
        if (keep) return;
    }
    if (engine.pfnWeaponAnim) engine.pfnWeaponAnim(nextSequence, body);
}
}
