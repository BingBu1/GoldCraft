// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the real linked ReGameDLL entities. The engine is an in-memory SDK fixture.
#include "../csol-scenario-rules-session/sdk_engine.hpp"
#include "../../native/csol/server/weapons/wpn_machineguns.h"
#include "../../native/csol/server/weapons/weapon_call_guard.h"
#include "../../native/csol/server/weapons/ammo_registry.h"
#include "../../native/csol/weapons/machinegun_control.hpp"
#include "../../native/csol/weapons/machinegun_flash.hpp"
#include "../../native/csol/weapons/machinegun_prediction.hpp"
#include "../../native/include/goldcraft/inventory_restore.hpp"
#include "studio.h"
#include <cmath>

namespace fixture
{
namespace mg = csol::machineguns;
using sdk_test::Engine;
using sdk_test::Require;
using sdk_test::Check;

struct Packet
{
    int slot;
    std::vector<int> data;
};
std::vector<Packet> spin;
std::vector<int> playback;
int spinId{}, activeMessage{}, deploys{}, reloads{}, attacks{}, rays{};
CBasePlayer* owner{};
float eventX{}, eventY{};
Vector rayEnd;
const mg::Variant* current{};
bool cancelSpin{}, cancelShot{}, rejectDeploy{};

bool Near(float a, float b) { return std::abs(a - b) < .00002f; }

CBasePlayer& Player(Engine& engine, int slot)
{
    auto* ed = engine.Reserve(slot, "player");
    auto* p = GetClassPtr<CCSPlayer>(reinterpret_cast<CBasePlayer*>(&ed->v));
    p->pev->flags = FL_CLIENT | FL_ONGROUND;
    p->pev->health = 100;
    p->pev->deadflag = DEAD_NO;
    p->pev->view_ofs = Vector(0,0,28);
    p->m_iTeam = CT;
    p->m_iJoiningState = JOINED;
    p->m_iNumSpawns = 1;
    p->m_bCanShoot = true;
    p->has_disconnected = false;
    return *p;
}

BOOL Deploy(IReGameHook_CBasePlayerWeapon_DefaultDeploy*, CBasePlayerWeapon* weapon,
    char* view, char* player, int anim, char* pose, int skip)
{
    ++deploys;
    const bool rotary = mg::Rotary(*current);
    Check(weapon == owner->m_pActiveItem && skip == TRUE, "active player owns deploy");
    Check(!std::strcmp(view,current->viewModel) && !std::strcmp(player,current->playerModel),
        "deploy passes variant models");
    Check(anim == (rotary ? 1 : 4) && !std::strcmp(pose,rotary ? "m134" : "m249"), "draw animation and pose");
    return !rejectDeploy;
}

void Animate(IReGameHook_CBasePlayer_SetAnimation*, CBasePlayer* p, PLAYER_ANIM action)
{
    Check(p == owner, "player animation belongs to owner");
    if (action == PLAYER_ATTACK1) ++attacks;
    else if (action == PLAYER_RELOAD) ++reloads;
    else Check(false,"unexpected player action");
}

void Hooks(Engine& e)
{
    g_ReGameHookchains.m_CBasePlayerWeapon_DefaultDeploy.registerHook(Deploy,192);
    g_ReGameHookchains.m_CBasePlayer_SetAnimation.registerHook(Animate,192);
    g_engfuncs.pfnCanSkipPlayer = [](const edict_t*) { return 0; };
    g_engfuncs.pfnMakeVectors = [](const float*) {
        gpGlobals->v_forward = Vector(1,0,0);
        gpGlobals->v_right = Vector(0,-1,0);
        gpGlobals->v_up = Vector(0,0,1);
    };
    g_engfuncs.pfnRegUserMsg = [](const char* name,int size) {
        const int id = Engine::Message(name, size);
        if (!std::strcmp(name,"CSOLMGSpin"))
        {
            Check(size == 3,"spin message length");
            spinId = id;
        }
        return id;
    };
    g_engfuncs.pfnPrecacheEvent = [](int type,const char* path) -> unsigned short {
        Check(type == 1, "event type");
        if (!std::strcmp(path,"events/mg3.sc")) return 31;
        if (!std::strcmp(path,"events/m134.sc")) return 32;
        if (!std::strcmp(path,"events/m134fa.sc")) return 33;
        return 0;
    };
    g_engfuncs.pfnMessageBegin = [](int mode,int id,const float*,edict_t* to) {
        activeMessage = id;
        if (id == spinId && spinId)
        {
            Check(mode == MSG_ONE, "spin is directed");
            spin.push_back({Engine::Index(to),{}});
        }
    };
    g_engfuncs.pfnWriteByte = [](int value) {
        if (spinId && activeMessage == spinId) spin.back().data.push_back(value);
    };
    g_engfuncs.pfnMessageEnd = [] {
        if (spinId && activeMessage == spinId && cancelSpin) owner->m_pActiveItem = nullptr;
        activeMessage = 0;
    };
    g_engfuncs.pfnPlaybackEvent = [](int flags,const edict_t* from,unsigned short event,float delay,
        float*,float*,float x,float y,int,int,int bparam1,int bparam2) {
        Check(flags == FEV_NOTHOST && from == owner->edict() && delay == 0,"owner and prediction exclusion");
        Check(std::isfinite(x) && std::isfinite(y), "finite event spread");
        Check(!bparam1 && !bparam2, "original firing and stop events have both booleans clear");
        eventX = x; eventY = y;
        playback.push_back(event);
        if (cancelShot) owner->m_pActiveItem = nullptr;
    };
    e.onTrace = [](edict_t* ignored,TraceResult& result) {
        Check(ignored == owner->edict() && result.flFraction == 1, "shot misses in empty world");
        rayEnd = result.vecEndPos;
        ++rays;
    };
}

// No model is written or rendered. Only the server file and header checks see these bytes.
void Supply(Engine& e, const mg::Variant& v)
{
    auto model = [&](const char* path) {
        studiohdr_t h{};
        h.id = 0x54534449;
        h.version = 10;
        h.length = sizeof(h);
        std::snprintf(h.name,sizeof(h.name),"%s",path);
        e.files[path].assign(reinterpret_cast<const char*>(&h),sizeof(h));
    };
    model(v.viewModel); model(v.playerModel); model(v.worldModel);
    for (const auto& flash : mg::FlashSprites(mg::Rotary(v))) e.files[flash.path] = "x";
    e.files[v.hudFile] = e.files[v.hudAtlas] = e.files[v.selectedAtlas] = e.files[mg::AmmoAtlas] = "x";
    auto sound = [&](const char* name) { e.files[std::string("sound/") + name] = "x"; };
    if (mg::Rotary(v))
    {
        model(mg::M134Shell); model(mg::M134SecondShell);
        e.files[mg::M134Event] = e.files[mg::M134StopEvent] = "x";
        sound(mg::M134Fire); sound(mg::SpinUpSound); sound(mg::SpinDownSound);
        for (auto* name : mg::M134ReloadSounds) sound(name);
    }
    else
    {
        model(mg::Mg3Shell);
        e.files[mg::Mg3Event] = e.files[mg::CrosshairAtlas] = "x";
        sound(mg::Mg3Fire);
        for (auto* name : mg::Mg3ReloadSounds) sound(name);
    }
}

void Register(Engine& e)
{
    const auto& variants = mg::Variants;
    for (const auto& v : variants) Supply(e,v);
    auto& mg3 = e.files.at(variants[1].viewModel);
    auto& m134 = e.files.at(variants[3].worldModel);
    for (int mask : {0,1,2,3})
    {
        mg3[4] = (mask & 1) ? 10 : 20;
        m134[4] = (mask & 2) ? 10 : 21;
        CSOL_PrecacheMachineguns();
        Check(CSOL_MachinegunReady(45) && CSOL_MachinegunReady(59),"ordinary resources stay available");
        Check(CSOL_MachinegunReady(77) == bool(mask & 1),"independent MG3 Christmas readiness");
        Check(CSOL_MachinegunReady(76) == bool(mask & 2),"independent M134 Christmas readiness");
        Check(e.buffers.empty(), "all model buffers returned");
    }
    Require(spinId && !e.unknownExports && !CSOL_MachinegunReady(0),"message, entity exports and invalid id");
}

weapon_data_s Pack(CBasePlayerWeapon& weapon)
{
    weapon_data_s value{};
    value.m_fInReload = weapon.m_fInReload;
    value.m_flNextPrimaryAttack = std::max(-.001f,weapon.m_flNextPrimaryAttack);
    CSOL_PackMachinegunWeapon(&weapon,&value);
    return value;
}

void ExpectSpin(std::size_t offset, int slot, int level, bool down)
{
    Require(spin.size() > offset,"spin packet present");
    const auto& msg = spin[offset];
    Check(msg.slot == slot, "spin recipient");
    Check(msg.data == std::vector<int>{level,int(down),1}, "attenuation, direction and owner bytes");
}

void CheckDirection(const CBasePlayer& player, float spread)
{
    const auto seed = player.random_seed;
    const auto pair = [](unsigned i) {
        return UTIL_SharedRandomFloat(i,-.5f,.5f) + UTIL_SharedRandomFloat(i+1,-.5f,.5f);
    };
    const float x = pair(seed)*spread, y = pair(seed+2)*spread;
    Check(x != 0 && y != 0 && eventX == x && eventY == y,"exact seeded movement spread in event");
    const auto source = player.pev->origin + player.pev->view_ofs;
    Check(rayEnd == source + Vector(1,-x,y)*8192.f,"authoritative bullet uses the same seeded spread");
}

void Exercise(Engine& e,const mg::Variant& v,CBasePlayer& nearby,CBasePlayer& edge,CBasePlayer& excluded,
    bool scenario)
{
    current = &v;
    const auto start = sdk_test::checks;
    const bool rotary = v.id == 59 || v.id == 76;
    const bool christmas = v.id == 76 || v.id == 77;
    std::cout << "start " << v.classname << std::endl;
    auto& p = *owner;
    p.pev->origin = p.pev->velocity = p.pev->punchangle = g_vecZero;
    p.pev->button = 0;
    p.m_flNextAttack = 0;
    p.random_seed = 17;
    p.m_iFOV = 90; p.pev->fov = 90;
    nearby.pev->origin = Vector(0,0,256);
    edge.pev->origin = Vector(0,512,0);
    excluded.pev->origin = Vector(0,0,0);
    excluded.pev->flags = FL_CLIENT | FL_FAKECLIENT;
    auto* ed = Engine::Create(Engine::String(v.classname));
    auto* base = dynamic_cast<CBasePlayerWeapon*>(CBaseEntity::Instance(ed));
    Require(base != nullptr, "real export creates a weapon");
    auto& w = *base;
    // The exported instance needs its ReGameDLL API copy of ItemInfo. Full
    // scenario spawn also requires the world and a live negotiated session.
    w.CBasePlayerWeapon::Spawn();
    Require(w.iMaxClip() == 200 && w.pszAmmo1() && !std::strcmp(w.pszAmmo1(),"762NatoBox"),
        "instance metadata used by DefaultReload and ItemPostFrame");
    ItemInfo info{};
    Require(w.GetItemInfo(&info) && info.iId == v.id && !std::strcmp(info.pszName,v.classname),
        "exact entity id and classname");
    Check(info.iMaxClip == 200 && info.iMaxAmmo1 == 200 && !std::strcmp(info.pszAmmo1,"762NatoBox") &&
        info.iSlot == 0 && info.iPosition == 1 && info.iWeight == 25, "item and ammo metadata");
    w.m_pPlayer = &p; w.pev->owner = p.edict();
    p.m_pActiveItem = &w; p.m_rgpPlayerItems[PRIMARY_WEAPON_SLOT] = &w;
    w.m_iPrimaryAmmoType = 1; w.m_iClip = 200;
    CSOL_SetAmmoCount(p,1,100);
    Check(CSOL_MachinegunIdentity(w) == &v && CSOL_Skull3CallWeapon(&w) == &w, "real variant and lifecycle guard");
    CBasePlayerWeapon foreign;
    foreign.pev = w.pev; foreign.m_iId = v.id;
    Check(!CSOL_MachinegunIdentity(foreign),"foreign class cannot claim a variant");
    w.m_iId = rotary ? 45 : 59;
    Check(!CSOL_MachinegunIdentity(w),"variant id mismatch rejected");
    w.m_iId = v.id;
    auto* snapshots = dynamic_cast<goldcraft::inventory::RestorableWeapon*>(&w);
    Require(snapshots && snapshots->RestoreInventoryBinding(p) && !snapshots->RestoreInventoryBinding(nearby),
        "restore binding uses actual owner");
    const auto oldDeploys = deploys;
    rejectDeploy = true;
    Check(!w.Deploy(),"native deploy refusal propagated");
    rejectDeploy = false;
    Require(w.Deploy() && deploys == oldDeploys + 2, "native deploy accepted");
    Check(Near(p.m_flNextAttack, rotary ? 1.f : .75f) && Near(w.m_flTimeWeaponIdle,rotary ? 1.f : 1.5f),
        "player and weapon draw clocks");
    p.m_flNextAttack = 0;
    w.m_flNextPrimaryAttack = w.m_flNextSecondaryAttack = 0;
    Check(Pack(w).iuser1 == int(rotary) && Near(Pack(w).fuser1,rotary ? 0.f : .2f),
        "initial animation and accuracy");
    const bool movingShot = scenario && !rotary;
    Check(bool(Pack(w).m_iWeaponState & 16) == movingShot,"movement flag uses installed rules on draw");
    spin.clear(); playback.clear();
    attacks = reloads = rays = 0;
    if (rotary)
    {
        w.WeaponIdle();
        Check(Pack(w).iuser1 == 0 && w.GetMaxSpeed() == 160, "draw returns to idle");
        p.pev->button = IN_ATTACK;
        w.PrimaryAttack();
        Check(w.m_iClip == 200 && Pack(w).iuser1 == 3 && Near(Pack(w).fuser3,1) && w.GetMaxSpeed() == 60,
            "start does not spend ammo");
        Check(spin.size() == 1, "exclude owner, bot and exact radius");
        ExpectSpin(0,2,127,false);
        gpGlobals->time += .5f;
        w.PrimaryAttack();
        Check(w.m_iClip == 200 && spin.size() == 1 && !rays,"held start does not restart");
        p.pev->button = 0;
        nearby.pev->origin = g_vecZero;
        edge.pev->origin = Vector(511,0,0);
        excluded.pev->flags = FL_CLIENT | FL_DORMANT;
        w.WeaponIdle();
        Check(Pack(w).iuser1 == 7 && spin.size() == 3 && playback.empty() && w.GetMaxSpeed() == 160,
            "early release has no stop event and skips dormant client");
        ExpectSpin(1,2,255,true);
        ExpectSpin(2,3,0,true);
        w.m_iClip = 197;
        w.Reload();
        Check(!w.m_fInReload && Near(w.m_flNextPrimaryAttack,1) && !reloads,"reload locked during abort");
        w.m_iClip = 200;
        gpGlobals->time += 1.f;
        w.m_flNextPrimaryAttack = 0;
        w.WeaponIdle();
        Check(Pack(w).iuser1 == 0,"abort expires");
        nearby.pev->origin = Vector(0,0,513);
        edge.pev->origin = Vector(0,0,512);
        p.pev->button = IN_ATTACK;
        w.PrimaryAttack();
        goldcraft::inventory::Snapshot snapshot{};
        Require(snapshots->SaveInventorySnapshot(snapshot) && snapshot.kind == unsigned(v.id),"capture start state");
        auto invalid = snapshot;
        ++invalid.kind;
        Check(!snapshots->RestoreInventorySnapshot(invalid),"wrong variant snapshot refused");
        invalid = snapshot;
        --invalid.bytes;
        Check(!snapshots->RestoreInventorySnapshot(invalid),"truncated snapshot refused");
        gpGlobals->time += .5f;
        w.PrimaryAttack();
        Check(!rays && w.m_iClip == 200 && spin.size() == 3, "distant players receive nothing");
        Check(snapshots->RestoreInventorySnapshot(snapshot) && Near(Pack(w).fuser3,.5f),
            "restored deadline keeps elapsed time");
        gpGlobals->time += .5f;
    }
    p.pev->button = IN_ATTACK;
    p.pev->velocity = Vector(141,0,0);
    w.PrimaryAttack();
    CheckDirection(p,rotary ? .04f : movingShot ? .04f*.2f : .045f+.095f*.2f);
    Require(playback.size() == 1 && rays == 1 && attacks == 1 && w.m_iClip == 199,
        "first live shot consumes exactly one round, trace and event");
    Check(playback[0] == (rotary ? 32 : 31), "both variants share the family event");
    Check(Near(w.m_flNextPrimaryAttack,rotary ? .06f : .09f) &&
        Near(w.m_flNextSecondaryAttack,w.m_flNextPrimaryAttack), "cycle clocks");
    auto state = Pack(w);
    Check(state.m_fInZoom == 1 && state.iuser1 == (rotary ? 4 : 0) &&
        Near(state.fuser1,rotary ? .4f : .4f+1.f/170.f) && (state.m_iWeaponState & 1), "first shot network state");
    Check((p.pev->effects & EF_MUZZLEFLASH) && p.m_iWeaponVolume == NORMAL_GUN_VOLUME &&
        p.m_iWeaponFlash == BRIGHT_GUN_FLASH, "server fire effects");
    gpGlobals->time += .1f;
    w.m_flNextPrimaryAttack = 0;
    Check(bool(state.m_iWeaponState & 16) == movingShot,"movement flag survives delayed fire");
    p.pev->flags &= ~FL_ONGROUND;
    w.PrimaryAttack();
    CheckDirection(p,rotary ? .05f+.1f*state.fuser1 :
        movingShot ? .04f*state.fuser1 : .065f+.75f*state.fuser1);
    p.pev->flags |= FL_ONGROUND;
    p.pev->velocity = g_vecZero;
    Check(w.m_iClip == 198 && playback.size() == 2 && rays == 2 && Pack(w).m_fInZoom == 2, "second shot");
    p.pev->button = 0;
    if (rotary)
    {
        w.WeaponIdle();
        Require(Pack(w).iuser1 == 5 && playback.size() == 3 && playback.back() == 33,
            "release after firing emits one stop");
        w.WeaponIdle();
        Check(playback.size() == 3, "repeated idle does not duplicate stop");
        w.m_flNextPrimaryAttack = 0;
        p.pev->button = IN_ATTACK;
        w.PrimaryAttack();
        Check(Pack(w).iuser1 == 6 && Near(Pack(w).fuser3,.75f) && w.m_iClip == 198,
            "restart while coasting");
        gpGlobals->time += .75f;
        w.PrimaryAttack();
        Check(w.m_iClip == 197 && Pack(w).iuser1 == 4 && rays == 3,"restart deadline fires");
        p.pev->button = 0;
        w.WeaponIdle();
        gpGlobals->time += 1.f;
        w.WeaponIdle();
    }
    else Check(spin.empty() && w.GetMaxSpeed() == 220,"MG3 has no barrel spin");
    w.m_flNextPrimaryAttack = 0;
    p.m_flNextAttack = 0;
    const int partial = w.m_iClip;
    CSOL_SetAmmoCount(p,1,0);
    w.Reload();
    Check(!w.m_fInReload && !reloads,"empty reserve refuses reload");
    CSOL_SetAmmoCount(p,1,100);
    w.Reload();
    Require(w.m_fInReload && reloads == 1 && w.m_iClip == partial, "reload started without immediate refill");
    Check(Near(p.m_flNextAttack,rotary ? 5.f : 4.7f) && Near(w.m_flTimeWeaponIdle,p.m_flNextAttack + .5f),
        "reload uses family clocks");
    Check(w.GetMaxSpeed() == (rotary ? (christmas ? 38.f : 80.f) : 220.f), "variant reload speed");
    Check(bool(Pack(w).m_iWeaponState & 16) == movingShot,"reload retains only the applicable movement rule");
    Check(Pack(w).m_fInZoom == 0 && !(Pack(w).m_iWeaponState & 1),"reload clears shot counter");
    gpGlobals->time += p.m_flNextAttack;
    p.m_flNextAttack = w.m_flNextPrimaryAttack = w.m_flNextSecondaryAttack = 0;
    w.m_flTimeWeaponIdle = .5f;
    w.ItemPostFrame();
    std::cout << "reload " << v.classname << " from=" << partial << " clip=" << w.m_iClip
              << " reserve=" << CSOL_AmmoCount(p,1) << " active=" << (p.m_pActiveItem == &w)
              << " pending=" << w.m_fInReload << std::endl;
    Check(!w.m_fInReload && w.m_iClip == 200 && CSOL_AmmoCount(p,1) == 100 - (200-partial),
        "actual SDK post frame transfers only missing rounds");
    Check(Pack(w).iuser1 == 0,"idle state after transfer");
    // A partial magazine can exhaust the reserve before reaching capacity.
    // The next ammo pack must fill only the remaining two spaces.
    w.m_iClip = 189;
    for (int pass = 0; pass < 2; ++pass)
    {
        const int clip = pass ? 198 : 189;
        const int reserve = pass ? 30 : 9;
        const int amount = pass ? 2 : 9;
        CSOL_SetAmmoCount(p,1,reserve);
        w.Reload();
        Require(w.m_fInReload && w.m_iClip == clip && CSOL_AmmoCount(p,1) == reserve,
            "start from a nonempty magazine without transferring ammunition");
        const auto deadline = gpGlobals->time + p.m_flNextAttack;
        w.ItemPostFrame();
        Check(w.m_fInReload && w.m_iClip == clip && CSOL_AmmoCount(p,1) == reserve,
            "early post frame cannot transfer ammunition");
        // At a 20 ms step both reload durations leave a positive
        // residue after the nominal last frame. The next command is locked.
        for (int i=0; i<(rotary ? 250 : 235); ++i)
        {
            p.m_flNextAttack -= mg::StepSeconds(20);
            w.m_flNextPrimaryAttack = std::max(-1.f,w.m_flNextPrimaryAttack-mg::StepSeconds(20));
        }
        auto lock = Pack(w);
        float received = 0;
        Check(p.m_flNextAttack>0 && p.m_flNextAttack<.001f &&
              (lock.m_iWeaponState & mg::PreciseReload) && mg::UnpackTimers(lock,&received) &&
              received==p.m_flNextAttack,"active reload carries its positive sub-millisecond lock");
        w.ItemPostFrame();
        Check(w.m_fInReload && w.m_iClip==clip && CSOL_AmmoCount(p,1)==reserve,
              "last positive command keeps the original clip and reserve");
        gpGlobals->time = deadline;
        p.m_flNextAttack = w.m_flNextPrimaryAttack = w.m_flNextSecondaryAttack = 0;
        w.m_flTimeWeaponIdle = .5f;
        w.ItemPostFrame();
        Check(!w.m_fInReload && w.m_iClip == clip + amount && CSOL_AmmoCount(p,1) == reserve - amount &&
            Pack(w).iuser1 == 0 && !(Pack(w).m_iWeaponState & mg::PreciseReload), "transfer the lesser of reserve and missing rounds");
        w.ItemPostFrame();
        Check(w.m_iClip == clip + amount && CSOL_AmmoCount(p,1) == reserve - amount,
            "a completed reload cannot transfer twice");
    }
    w.Holster();
    Check(!w.m_fInReload && Pack(w).iuser1 == 0 && Pack(w).fuser3 <= 0, "holster clears clocks");
    Require(w.Deploy(),"redeploy");
    p.m_flNextAttack = 0;
    if (rotary)
    {
        w.WeaponIdle();
        nearby.pev->origin = edge.pev->origin = g_vecZero;
        const auto count = spin.size();
        cancelSpin = true;
        w.PrimaryAttack();
        cancelSpin = false;
        Check(!p.m_pActiveItem && spin.size() == count + 1 && w.m_iClip == 200,
            "owner switch in first spin callback aborts recipient loop");
        p.m_pActiveItem = &w;
        gpGlobals->time += 1.f;
    }
    cancelShot = true;
    p.pev->punchangle = g_vecZero;
    w.PrimaryAttack();
    cancelShot = false;
    Check(!p.m_pActiveItem && p.pev->punchangle == g_vecZero && w.m_iClip == 199,
        "switch in playback prevents later kick");
    w.PrimaryAttack();
    Check(w.m_iClip == 199, "inactive weapon cannot fire");
    p.m_pActiveItem = &w;
    w.Holster();
    p.m_pActiveItem = nullptr;
    p.m_rgpPlayerItems[PRIMARY_WEAPON_SLOT] = nullptr;
    std::cout << "finish " << v.classname << " checks=" << (sdk_test::checks - start)
              << " messages=" << spin.size() << " events=" << playback.size() << std::endl;
}

void Run(Engine& e)
{
    Hooks(e);
    for (const char* mode : {"0","2","1"})
    {
        const bool scenario = mode[0] == '2';
        e.Prepare(mode);
        g_pGameRules = InstallGameRules();
        Require(g_pGameRules && !CSOL_RulesRejected() && CSOL_UsesScenarioRules() == scenario,
            "install native, standard scenario and native again");
        e.Set("csol_game_mode",scenario ? "0" : "2");
        owner = &Player(e,1);
        auto& nearby = Player(e,2);
        auto& edge = Player(e,3);
        auto& excluded = Player(e,4);
        Register(e);
        Check(!CSOL_DeliverMachinegun(*owner,0),"unknown purchase id denied");
        for (const auto& v : mg::Variants) Exercise(e,v,nearby,edge,excluded,scenario);
        e.Clear();
        owner = nullptr;
    }
    g_ReGameHookchains.m_CBasePlayerWeapon_DefaultDeploy.unregisterHook(Deploy);
    g_ReGameHookchains.m_CBasePlayer_SetAnimation.unregisterHook(Animate);
}
}

int main()
{
    try
    {
        auto engine = std::make_unique<sdk_test::Engine>();
        fixture::Run(*engine);
        std::cout << "checks=" << sdk_test::checks << " failures=" << sdk_test::failures << std::endl;
        return sdk_test::failures ? 1 : 0;
    }
    catch (const std::exception& e)
    {
        std::cerr << e.what() << '\n';
        return 2;
    }
}
