// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/client/runtime.hpp"
#include "../../native/csol/client/weapons/weapons.hpp"
#include "../../native/csol/client/weapons/weapon_switch.hpp"
#include "../../native/csol/client/scenario/core/human_kick.hpp"
#include <iostream>
#include <limits>
#include <cstring>
#include <cstdio>

namespace csol::client
{
metahook_api_t hostApi{};
metahook_api_t* api = &hostApi;
cl_enginefunc_t engine{};
engine_studio_api_t studio{};
int activeWeapon = 28;
bool kicking{};
int ActiveWeaponHudId() { return activeWeapon; }
bool HumanKickActive() noexcept { return kicking; }
}
using namespace csol::client;
namespace kick = csol::scenario::human_kick;
namespace
{
int checks{}, sequence{}, animations{};
float started{}, now = 10;
bool symbols = true;
model_t weapon{}, foot{}, replacement{};
cl_entity_t viewmodel{};
std::string command;
void Check(bool value, const char* message)
{
    ++checks;
    if (!value) throw std::runtime_error(message);
}
void Setup()
{
    std::snprintf(weapon.name, sizeof(weapon.name), "models/v_ak47.mdl");
    std::snprintf(foot.name, sizeof(foot.name), "%s", kick::FootModel);
    std::snprintf(replacement.name, sizeof(replacement.name), "models/v_knife.mdl");
    hostApi.GetEngineBase = []() -> void* { return reinterpret_cast<void*>(0x10000000); };
    hostApi.ResolveGameSymbol = [](void*, const char* name, mh_gamesymbol_kind_t kind, void** result)
    {
        Check(kind == MH_GAMESYMBOL_KIND_GLOBAL, "matched global symbol contract");
        *result = !symbols ? nullptr : !std::strcmp(name, "cl_weaponsequence") ? static_cast<void*>(&sequence) :
            !std::strcmp(name, "cl_weaponstarttime") ? static_cast<void*>(&started) : nullptr;
        return *result ? MH_GAMESYMBOL_OK : MH_GAMESYMBOL_SYMBOL_NOT_FOUND;
    };
    engine.GetClientTime = [] { return now; };
    engine.GetViewModel = [] { return &viewmodel; };
    engine.pfnClientCmd = [](const char* value) { command = value; return 1; };
    engine.pfnWeaponAnim = [](int value, int)
    { ++animations; sequence = value; started = 0; };
    engine.hudGetModelByIndex = [](int index) -> model_t*
    { return index == 10 ? &weapon : index == 11 ? &foot : index == 12 ? &replacement : nullptr; };
    InitializeHumanKickAnimation();
    Check(command == "setinfo csol_kick_phase 1\n", "only a matched clock backend advertises phase support");
}
void Start(std::uint32_t life = 1)
{
    viewmodel.model = &weapon; activeWeapon = 28;
    sequence = 3; started = 5; now = 10; animations = 0;
    HumanKickAnimationSnapshot({life, kick::Enabled | kick::Ready, 0}, {life, kick::Enabled | kick::Active, 0});
    // Actual SVC semantics: the foot sequence overwrites the global sequence
    // and sets the global start to zero, before the next model render.
    sequence = 1; started = 0; viewmodel.model = &foot; kicking = true;
    Check(!HumanKickWeaponPresentationAllowed(28, 11), "server foot owns presentation while prediction still simulates");
}
void End(int nextSequence = 3, bool resume = true, std::uint32_t life = 1)
{
    sequence = nextSequence; started = 0; now = 11;
    HumanKickAnimationSnapshot({life, kick::Enabled | kick::Active, 0},
        {life, std::uint8_t(kick::Enabled | kick::Ready | (resume ? kick::ResumePhase : 0)), 0});
    if (resume)
        HumanKickAnimationSnapshot({life, kick::Enabled | kick::Ready | kick::ResumePhase, 0},
            {life, kick::Enabled | kick::Ready, 0});
    kicking = false;
}
void SwitchFrames()
{
    struct Studio { studiohdr_t header{}; mstudioseqdesc_t animations[6]{}; } model;
    model.header.length = sizeof(model);
    model.header.seqindex = offsetof(Studio,animations);
    model.header.numseq = 6;
    weapon.type = mod_studio;
    weapon.cache.data = &model.header;
    engine.pfnGetCvarFloat = [](const char* name) { return float(!std::strcmp(name,"cl_lw")); };
    ref_params_t frame{};
    frame.health = 100;
    frame.viewentity = 1;
    clientdata_t source{};
    source.health = 100;
    source.m_iId = 72;
    source.weaponanim = 3;
    source.viewmodel = 10;
    const auto begin = [&] {
        viewmodel.model = &weapon;
        viewmodel.curstate.modelindex = 10;
        sequence = 2; started = 4; activeWeapon = 72; animations = 0;
        weaponSwitch.Select({191,1}, {72,1});
        weaponSwitch.Observe(source,1);
    };
    begin();
    weaponSwitch.Select({0,0},{72,1});
    auto later = source;
    later.weaponanim = 1;
    weaponSwitch.Observe(later,1);
    weaponSwitch.Observe(source,1);
    HumanKickPredictionFinished(72,10,false);
    Check(!animations && sequence == 2 && started == 4,"receiving the server pose cannot present events or change clocks");
    PresentWeaponSwitch(frame);
    Check(animations == 1 && sequence == 3 && started == 0,"first correct model gets the source animation");
    started = 11;
    PresentWeaponSwitch(frame);
    ReconcileWeaponAnimation(72,10,3,0);
    Check(animations == 1 && started == 11,"second pass and first live sync retain the rendered start");
    HumanKickPredictionFinished(72,10,true);
    ReconcileWeaponAnimation(72,10,3,0);
    Check(animations == 2 && started == 0,"passive suppression is single-use");
    begin();
    sequence = 3;
    PresentWeaponSwitch(frame);
    Check(animations == 1 && started == 0,"equal sequence on a different weapon gets a fresh clock");
    started = 11;
    ReconcileWeaponAnimation(72,10,3,0,true);
    Check(animations == 2 && started == 0,"real new same-number action always restarts");
    begin();
    HumanKickPredictionFinished(72,10,true);
    PresentWeaponSwitch(frame);
    Check(!animations,"live prediction already owns this frame");
    begin();
    weaponSwitch.openingView = "models/v_knife.mdl";
    activeWeapon = 0;
    PresentWeaponSwitch(frame);
    Check(!animations,"an opening pose cannot use a different model");
    begin();
    weaponSwitch.openingView = weapon.name;
    activeWeapon = 0;
    PresentWeaponSwitch(frame);
    Check(animations == 1 && sequence == 3 && started == 0,"opening draw can precede the first item list");
    started = 15;
    weaponSwitch.Select({0,0},{906,1});
    weaponSwitch.Select({906,1},{72,1});
    activeWeapon = 72;
    weaponSwitch.Observe(source,1);
    weaponSwitch.playingSince = started;
    PresentWeaponSwitch(frame);
    ReconcileWeaponAnimation(72,10,3,0);
    Check(animations == 1 && started == 15,"transient reliable grant does not replay the opening draw");
    begin();
    weaponSwitch.playingSince = 12;
    PresentWeaponSwitch(frame);
    Check(animations == 1 && started == 0,"changed clocks cannot suppress a new draw");
    // The opening view was drawn before the reliable melee + gun batch.
    // A cleared pair of globals must not replay that draw on the next pass.
    frame.time = 13;
    for (int edge = 0; edge != 6; ++edge)
    {
        begin();
        sequence = 0;
        started = 0;
        viewmodel.curstate.sequence = 3;
        viewmodel.curstate.animtime = weaponSwitch.playingSince = 12;
        if (edge == 1) sequence = 1;
        if (edge == 2) started = 11;
        if (edge == 3) viewmodel.curstate.sequence = 1;
        if (edge == 4) viewmodel.curstate.animtime = 10;
        if (edge == 5) viewmodel.curstate.animtime = weaponSwitch.playingSince = 14;
        PresentWeaponSwitch(frame);
        Check(animations == (edge ? 1 : 0) && started == (edge ? 0 : 12) && sequence == 3,
              "only the exact rendered opening pose survives a cleared clock");
        ReconcileWeaponAnimation(72,10,3,0);
        Check(animations == (edge ? 1 : 0) && started == (edge ? 0 : 12),
              "a passive confirmation consumes the handoff without restarting");
        ReconcileWeaponAnimation(72,10,3,0,true);
        Check(animations == (edge ? 2 : 1) && started == 0,"subsequent real actions own their own clock");
    }
    viewmodel.curstate.animtime = 0;
    viewmodel.curstate.sequence = 0;
    auto cvar = engine.pfnGetCvarFloat;
    engine.pfnGetCvarFloat = [](const char*) { return 0.f; };
    auto server = source;
    server.m_iId = 0;
    const auto preview = [&] {
        begin();
        activeWeapon = 191;
        weaponSwitch.weapon = 191;
        weaponSwitch.serverPose = WeaponSwitch::ServerPose::Preview;
        weaponSwitch.playingSince = 4;
        weaponSwitch.Observe(server,1);
    };
    preview();
    started = 0;
    sequence = 3;
    PresentWeaponSwitch(frame);
    Check(!animations && !weaponSwitch.weapon,"on-time server animation owns the view");
    preview();
    started = 9;
    PresentWeaponSwitch(frame);
    Check(!animations && started == 9,"a changed server clock is not an old pose");
    frame.time = 13;
    for (int edge = 0; edge != 6; ++edge)
    {
        preview();
        PresentWeaponSwitch(frame);
        Check(animations == 1 && sequence == 3 && started == 0,"non-predicted first frame uses actual server sequence");
        viewmodel.curstate.animtime = started = 12;
        viewmodel.curstate.sequence = 3;
        PresentWeaponSwitch(frame);
        Check(animations == 1 && started == 12,"non-predicted preview is single-use");
        weaponSwitch.Select({191,1},{72,1});
        activeWeapon = 72;
        started = 0;
        auto packet = server;
        if (edge == 1) sequence = 2;
        if (edge == 2) viewmodel.curstate.sequence = 1;
        if (edge == 3) packet.viewmodel = 12;
        if (edge == 4) packet.m_iId = 72;
        if (edge == 5) packet.health = 0;
        weaponSwitch.Observe(packet,1);
        PresentWeaponSwitch(frame);
        Check(animations == 1 && started == (edge ? 0 : 12) && !weaponSwitch.weapon,
              "restore a late confirm once and never mask an intervening action or life change");
        started = 0;
        PresentWeaponSwitch(frame);
        Check(started == 0,"next actual server action is not suppressed");
    }
    viewmodel.curstate.animtime = 0;
    viewmodel.curstate.sequence = 0;
    engine.pfnGetCvarFloat = cvar;
    // Real client order when the datagram arrives one packet early.
    const auto early = [&](int previous, int model) {
        begin();
        HumanKickPredictionFinished(previous,model,true);
        activeWeapon = 191;
        weaponSwitch = {};
        weaponSwitch.weapon = 72;
        weaponSwitch.awaitingFrom = 191;
        weaponSwitch.Observe(source,1);
        PresentWeaponSwitch(frame);
    };
    early(191,12);
    Check(animations == 1 && sequence == 3 && started == 0,"server pose can precede reliable selection");
    started = 17;
    PresentWeaponSwitch(frame);
    weaponSwitch.Select({191,1},{72,1});
    activeWeapon = 72;
    weaponSwitch.Observe(source,1);
    PresentWeaponSwitch(frame);
    ReconcileWeaponAnimation(72,10,3,0);
    Check(animations == 1 && started == 17,"late confirmation and live sync retain the first draw");
    early(191,10);
    Check(!animations,"no early switch on unchanged model");
    early(28,12);
    Check(!animations,"a stale historical weapon cannot start an early switch");
    early(191,12);
    auto old = source;
    old.m_iId = 191;
    weaponSwitch.Observe(old,1);
    Check(!weaponSwitch.weapon,"a newer snapshot revokes an unconfirmed handoff");
    early(191,12);
    weaponSwitch.Select({191,1},{28,1});
    Check(weaponSwitch.weapon == 28 && !weaponSwitch.shown,"different selection supersedes early pose");
    begin();
    viewmodel.model = &replacement;
    PresentWeaponSwitch(frame);
    Check(!animations,"mismatched actual model is untouched");
    viewmodel.model = &weapon;
    PresentWeaponSwitch(frame);
    Check(!animations,"a discarded source is never reused");
    weaponSwitch.Observe(source,1);
    PresentWeaponSwitch(frame);
    Check(animations == 1,"new matching source can proceed");
    begin();
    weaponSwitch.Select({72,1},{191,1});
    PresentWeaponSwitch(frame);
    Check(!animations,"a newer selection revokes the pending pose");
    begin();
    ResetHumanKickAnimation();
    PresentWeaponSwitch(frame);
    Check(!animations,"reset retires the pending pose");
    for (int edge = 0; edge != 19; ++edge)
    {
        begin();
        auto input = source;
        auto ref = frame;
        weaponSwitch.Select({191,1},{72,1});
        auto cvar = engine.pfnGetCvarFloat;
        switch (edge)
        {
        case 0: input.health = 0; break;
        case 1: input.deadflag = 1; break;
        case 2: input.m_iId = 191; break;
        case 3: input.iuser1 = 1; break;
        case 4: input.weaponanim = 6; break;
        case 5: input.weaponanim = -1; break;
        case 6: input.viewmodel = 11; break;
        case 7: ref.viewentity = 2; break;
        case 8: ref.health = 0; break;
        case 9: ref.spectator = 1; break;
        case 10: ref.demoplayback = 1; break;
        case 11: activeWeapon = 191; break;
        case 12: engine.pfnGetCvarFloat = [](const char*) { return 0.f; }; break;
        case 13: kicking = true; break;
        case 14: weaponSwitch.Select({72,1},{0,0}); break;
        case 15: weaponSwitch.Select({28,1},{29,1}); input.m_iId = activeWeapon = 29; break;
        case 16: weaponSwitch.Select({72,1},{72,1}); break;
        case 17: input.viewmodel = 11; viewmodel.curstate.modelindex = 11; viewmodel.model = &foot; break;
        }
        weaponSwitch.Observe(input, edge == 18 ? 2 : 1);
        PresentWeaponSwitch(ref);
        Check(!animations && sequence == 2 && started == 4,"ineligible switch leaves old presentation alone");
        kicking = false;
        engine.pfnGetCvarFloat = cvar;
    }
    ResetHumanKickAnimation();
    viewmodel = {};
    weapon.cache.data = nullptr;
}
void Tests()
{
    Start(); End();
    Check(started == 5, "restoring an old attack retains its elapsed original timeline, not frame zero");
    Check(!HumanKickWeaponPresentationAllowed(28, 11), "stale foot prediction cannot overwrite a completed restoration");
    Check(HumanKickWeaponPresentationAllowed(28, 10), "actual restored weapon prediction remains enabled");
    ReconcileWeaponAnimation(28, 10, 3, 0);
    Check(!animations && started == 5 && sequence == 3, "passive model reconciliation cannot replay the previous attack");
    HumanKickPredictionFinished(28, 11, false);
    ReconcileWeaponAnimation(28, 10, 3, 0);
    Check(!animations && started == 5, "silent stale prediction cannot consume the pending phase lease");
    HumanKickPredictionFinished(28, 10, true);
    ReconcileWeaponAnimation(28, 10, 3, 0);
    Check(animations == 1 && started == 0, "later genuine reconciliation is no longer bound to the old kick");
    Start(); End();
    ReconcileWeaponAnimation(28, 10, 3, 0, true);
    Check(animations == 1 && started == 0, "a genuine new same-sequence attack still begins from frame zero");
    HumanKickPredictionFinished(28, 10, true);
    Start(); End(4);
    ReconcileWeaponAnimation(28, 10, 4, 0);
    Check(animations == 1 && sequence == 4 && started == 0, "a new reload sequence never inherits the preceding attack clock");
    Start(); End(3, false);
    Check(started == 0 && HumanKickWeaponPresentationAllowed(28, 11), "cancelled handoff drops the old phase");
    Start(); activeWeapon = 29; End();
    Check(started == 0, "replacement active weapon does not inherit attack time");
    Start(); End(3, true, 2);
    Check(started == 0, "new life cannot restore a retired life's phase");
    Start(); ResetHumanKickAnimation(); End();
    Check(started == 0, "map/resources/reset retire the phase before dereferencing old model identity");
    Start(); End();
    ReconcileWeaponAnimation(28, 12, 3, 0);
    Check(animations == 1 && started == 0, "model replacement is an ordinary new presentation");
    HumanKickPredictionFinished(29, 12, true);
    ReconcileWeaponAnimation(28, 10, 3, 0);
    Check(animations == 2 && started == 0, "a later switch back cannot reactivate a retired phase ticket");
    Start(); End();
    HumanKickAnimationSnapshot({1, kick::Enabled | kick::Ready, 0}, {1, kick::Enabled | kick::Active, 0});
    sequence = 1; started = 0;
    End();
    Check(started == 5, "back-to-back kicks retain weapon identity even before renderer replaces foot");
    Start(); started = std::numeric_limits<float>::quiet_NaN(); ResetHumanKickAnimation();
    viewmodel.model = &weapon;
    HumanKickAnimationSnapshot({2, kick::Enabled | kick::Ready, 0}, {2, kick::Enabled | kick::Active, 0});
    End(3, true, 2);
    Check(started == 0, "nonfinite saved clocks never become a presentation override");
    symbols = false; InitializeHumanKickAnimation();
    Check(command == "setinfo csol_kick_phase 0\n", "unmatched engine removes any previous phase capability claim");
}
}
int main()
{
    try { Setup(); SwitchFrames(); Tests(); }
    catch (const std::exception& error) { std::cerr << "FAIL " << error.what() << '\n'; return 1; }
    std::cout << "kick animation host: " << checks << " checks passed\n";
}
