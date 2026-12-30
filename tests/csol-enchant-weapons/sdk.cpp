// SPDX-License-Identifier: GPL-3.0-or-later
// Weapon boundary fixture. Link with the actual SDK server objects and
// ammo_enchant_weapon.cpp, replacing the host switch and effect observers.
// The effect formulas, wallet, networking and visual rendering are separate tests.
#include "../csol-scenario-rules-session/sdk_engine.hpp"
#include "pm_math.h"
#include <cmath>
#include <string_view>
#include "../../native/csol/server/custom/weapon_mastery.h"
#include "../../native/csol/server/weapons/weapon_slots.h"
#include "../../native/guest/cof/arsenal.hpp"
#include "../../native/guest/cof/catalog.hpp"
#include "../../native/guest/cof/light_equipment.hpp"
#include "../../native/guest/cof/server/glock_weapon.hpp"
#include "../../native/guest/cof/server/p345_weapon.hpp"
#include "../../native/guest/cof/server/revolver_weapon.hpp"
#include "../../native/guest/cof/server/vp70_weapon.hpp"
#include "../../native/guest/cof/server/automatic_weapon.hpp"
#include "../../native/guest/cof/server/m16_weapon.hpp"
#include "../../native/guest/cof/server/g43_weapon.hpp"
#include "../../native/guest/cof/server/shotgun_weapon.hpp"
#include "../../native/guest/cof/server/famas_weapon.hpp"
#include "../../native/csol/server/ammo_enchant.h"
#include "../../native/csol/server/ammo_enchant_effects.h"
#include "../../native/csol/server/ammo_enchant_weapon.h"
#include "../../native/csol/server/weapons/ammo_registry.h"
#include "../../native/csol/weapons/machineguns.hpp"
#include "../../native/csol/weapons/balrog11.hpp"

namespace
{
using sdk_test::Engine;
using sdk_test::Require;
using sdk_test::Check;
unsigned behaviorChecks{};
void Expect(bool ok, const char* label) { ++behaviorChecks; Check(ok, label); }

// The map host, authored models and effects have their own integration suites.
// Use the stock SDK rules and a controlled animation edge here, preserving
// player ItemPostFrame, AK47, FireBullets3 and the real ammunition registry.
struct Case
{
    std::unique_ptr<Engine> engine = std::make_unique<Engine>();
    CBasePlayer& player;
    CBasePlayerWeapon* weapon{};

    static CBasePlayer& Player(Engine& e)
    {
        e.Prepare("0");
        g_pGameRules = InstallGameRules();
        Require(g_pGameRules && !CSOL_RulesRejected(), "native SDK rules installed");
        auto* owner = e.Reserve(1, "player");
        return *GetClassPtr<CCSPlayer>(reinterpret_cast<CBasePlayer*>(&owner->v));
    }
    static void Animation(IReGameHook_CBasePlayer_SetAnimation*, CBasePlayer*, PLAYER_ANIM) {}
    Case() : player(Player(*engine))
    {
        player.pev->flags = FL_CLIENT | FL_ONGROUND;
        player.pev->health = 100;
        player.pev->deadflag = DEAD_NO;
        player.m_iTeam = CT;
        player.m_iJoiningState = JOINED;
        player.m_iNumSpawns = 1;
        player.m_bJustConnected = false;
        player.has_disconnected = false;
        player.m_iFOV = 90;
        player.pev->fov = 90;
        auto* ed = Engine::Create(Engine::String("weapon_ak47"));
        auto* ak = dynamic_cast<CAK47*>(CBaseEntity::Instance(ed));
        ItemInfo info{};
        Require(ak && ak->GetItemInfo(&info) && info.iId == WEAPON_AK47 &&
            CSOL_RegisterItemInfo(info), "real AK47 export and registration");
        weapon = ak;
        ak->Spawn();
        Require(ak->iMaxClip() == info.iMaxClip && ak->iMaxClip() > 1, "Spawn sets the AK47 API item record");
        ak->m_pPlayer = &player;
        ak->AttachToPlayer(&player);
        CSOL_RegisterAmmoName(1, info.pszAmmo1);
        ak->m_iPrimaryAmmoType = 1;
        player.m_pActiveItem = ak;
        player.m_rgpPlayerItems[PRIMARY_WEAPON_SLOT] = ak;
        g_engfuncs.pfnCanSkipPlayer = [](const edict_t*) { return 0; };
        g_engfuncs.pfnMakeVectors = [](const float* angles)
        { AngleVectors(angles, gpGlobals->v_forward, gpGlobals->v_right, gpGlobals->v_up); };
        g_engfuncs.pfnTraceTexture = [](edict_t*, const float*, const float*) -> const char* { return "CONCRETE"; };
        g_ReGameHookchains.m_CBasePlayer_SetAnimation.registerHook(Animation, 192);
    }
    ~Case()
    {
        g_ReGameHookchains.m_CBasePlayer_SetAnimation.unregisterHook(Animation);
        player.m_pActiveItem = nullptr;
        player.m_rgpPlayerItems[PRIMARY_WEAPON_SLOT] = nullptr;
        weapon->m_pPlayer = nullptr;
        weapon->pev->owner = nullptr;
    }
};
bool Near(float value, float expected) { return std::fabs(value - expected) < .0001f; }
void Equipped(Case& c)
{
    g_engfuncs.pfnPlaybackEvent = [](int, const edict_t*, unsigned short, float, float*, float*,
        float, float, int, int, int, int) {};
    g_engfuncs.pfnTraceLine = [](const float*, const float* end, int, edict_t*, TraceResult* trace)
    { *trace = {}; trace->flFraction = 1; trace->vecEndPos = Vector(end); };
    static_cast<CHalfLifeMultiplay*>(g_pGameRules)->m_bFreezePeriod = FALSE;
    c.player.m_bCanShoot = true;
}
float Shoot(Case& c, int clip)
{
    c.player.m_flNextAttack = 0;
    c.player.pev->button = IN_ATTACK;
    c.weapon->m_flNextPrimaryAttack = c.weapon->m_flNextSecondaryAttack = -.01f;
    c.weapon->m_iClip = clip;
    c.player.ItemPostFrame();
    Require(!CSOL_RulesRejected() && c.weapon->m_iClip == std::max(0, clip - 1), "native AK47 ammunition transfer");
    return c.weapon->m_flNextPrimaryAttack;
}
struct Probe
{
    bool enabled{}, free{}, refund{};
    float shotTime{1}, reloadTime{1};
    int started{}, finished{}, fired{}, traced{}, returned{};
    const CSOLAmmoEnchantShot* current{};
} probe;
}

// A catalog-only build links all shipping objects, including the host and effects.
// The independent frame tests below deliberately supply their own observers.
#ifndef CSOL_ENCHANT_FULL_CATALOG
namespace csol::scenario::enchant
{
bool Enabled() noexcept { return probe.enabled; }
void LinkMessage() {}
namespace fx
{
Hud Status(CBasePlayer&, const CBasePlayerWeapon&)
{
    Hud status;
    status.shotTime = probe.shotTime;
    status.reloadTime = probe.reloadTime;
    return status;
}
bool FreeReload(CBasePlayer&, const CBasePlayerWeapon&) { return probe.free; }
void ReloadStarted(CBasePlayer&, const CBasePlayerWeapon&) { ++probe.started; }
void Reloaded(CBasePlayer&, CBasePlayerWeapon&) { ++probe.finished; }
}
}

CSOLAmmoEnchantShot::CSOLAmmoEnchantShot(CBaseEntity* shooter, const Vector&, const CBasePlayerWeapon* weapon, int consumed)
{
    previous_ = probe.current;
    probe.current = this;
    if (!probe.enabled || !shooter) return;
    auto* owner = dynamic_cast<CBasePlayer*>(shooter);
    if (!owner) return;
    if (!weapon) weapon = dynamic_cast<CBasePlayerWeapon*>(owner->m_pActiveItem);
    if (!weapon || !csol::scenario::enchant::ClassifyScenarioEnchantWeapon(*weapon).hand) return;
    csol::scenario::enchant::MarkShot(*weapon);
    ++probe.fired;
    if (probe.refund && consumed > 0)
    {
        const_cast<CBasePlayerWeapon*>(weapon)->m_iClip += consumed;
        probe.returned += consumed;
    }
}
CSOLAmmoEnchantShot::CSOLAmmoEnchantShot(CBaseEntity*, const Vector&, const csol::scenario::enchant::fx::Projectile&)
{
    previous_ = probe.current;
    probe.current = this;
}
CSOLAmmoEnchantShot::~CSOLAmmoEnchantShot() { probe.current = previous_; }
const CSOLAmmoEnchantShot* CSOLAmmoEnchantShot::Current() { return probe.current; }
csol::scenario::enchant::fx::Projectile CSOLAmmoEnchantShot::Capture() const { return {}; }
void CSOLAmmoEnchantShot::Trace(CBaseEntity*, float, const Vector&, const TraceResult*) const
{
    Require(probe.current == this, "contacts belong to the active volley");
    if (probe.enabled) ++probe.traced;
}
#endif

namespace
{
using csol::scenario::enchant::ClassifyScenarioEnchantWeapon;

void WeaponCatalog()
{
    auto engine = std::make_unique<Engine>();
    CSOL_ResetWeaponRegistry();
    int count{};
    const auto verify = [&](const char* name, int hand, int category)
    {
        auto* entity = Engine::Create(Engine::String(name));
        auto* weapon = dynamic_cast<CBasePlayerWeapon*>(CBaseEntity::Instance(entity));
        ItemInfo info{};
        Require(weapon && weapon->GetItemInfo(&info), name);
        // Cannon, knife, throwing knife and melee exports set m_iId only in Spawn.
        // Bind the exact ID returned by its GetItemInfo without spawning it.
        if (!weapon->m_iId) weapon->m_iId = info.iId;
        Require(info.iId == weapon->m_iId && info.pszName && !std::strcmp(info.pszName, name), name);
        Require(CSOL_RegisterItemInfo(info), name);
        const auto received = ClassifyScenarioEnchantWeapon(*weapon);
        if (received.hand != hand || (hand && received.category != category))
            std::cerr << name << " id=" << info.iId << " slot=" << info.iSlot << " class="
                << received.hand << '/' << received.category << '\n';
        Expect(received.hand == hand && (!hand || received.category == category), name);
        Engine::Remove(entity);
        ++count;
    };

    for (const auto* name : {"weapon_awp", "weapon_scout", "weapon_sg550", "weapon_g3sg1",
        "weapon_skull5", "weapon_sfsniper", "weapon_svdex"}) verify(name, 1, 0);
    for (const auto* name : {"weapon_glock18", "weapon_deagle", "weapon_p228", "weapon_usp",
        "weapon_elite", "weapon_fiveseven", "weapon_skull1", "weapon_skull2", "weapon_janus1",
        "weapon_balrog1", "weapon_balrog1b"}) verify(name, 2, 1);
    for (const auto* name : {"weapon_ak47", "weapon_m4a1", "weapon_galil", "weapon_famas",
        "weapon_aug", "weapon_sg552", "weapon_ak47l", "weapon_balrog5", "weapon_balrog5b",
        "weapon_soulreaperex"}) verify(name, 1, 2);
    for (const auto* name : {"weapon_mp5navy", "weapon_p90", "weapon_tmp", "weapon_ump45",
        "weapon_mac10", "weapon_skull3", "weapon_skull3d", "weapon_balrog3", "weapon_balrog3b",
        "weapon_mp7a1d", "weapon_watergun"}) verify(name, 1, 3);
    for (const auto* name : {"weapon_m249", "weapon_k3", "weapon_m249ex",
        "weapon_beamgun", "weapon_beamgunle", "weapon_balrog7", "weapon_balrog7b"}) verify(name, 1, 4);
    for (const auto& mg : csol::machineguns::Variants) verify(mg.classname, 1, 4);
    for (const auto* name : {"weapon_m3", "weapon_xm1014", "weapon_cannon", "weapon_balrog11"})
        verify(name, 1, 5);
    for (const auto* name : {"weapon_knife", "weapon_c4", "weapon_hegrenade", "weapon_smokegrenade",
        "weapon_flashbang", "weapon_tknifeex2", "weapon_chainsaw", "weapon_dragonsword", "weapon_skullaxe",
        "weapon_balrog9", "weapon_balrog9b"})
        verify(name, 0, 0);
    for (const auto& item : guest::cof::arsenal::Items)
        verify(item.classname, item.Melee() ? 0 : item.hudSlot + 1, item.hudSlot);
    verify(guest::cof::light::Flare.classname, 0, 0);
    verify(guest::cof::light::Lantern.classname, 0, 0);

    // These cold factories need a map-bound model backend. Their real
    // GetItemInfo functions are available before any resource binding.
    using namespace guest::cof::server;
    const auto guestWeapon = [&]<class T>(guest::cof::Firearm id, int hand, int category)
    {
        T weapon{};
        ItemInfo info{};
        const auto& expected = guest::cof::Firearms[unsigned(id)];
        const auto* name = expected.classname.data();
        Require(weapon.GetItemInfo(&info) && info.iId == expected.hostId &&
            info.iId == weapon.m_iId && info.pszName && info.pszName == expected.classname &&
            CSOL_RegisterItemInfo(info), name);
        const auto actual = ClassifyScenarioEnchantWeapon(weapon);
        Expect(actual.hand == hand && actual.category == category, name);
        ++count;
    };
    using guest::cof::Firearm;
    guestWeapon.operator()<GlockWeapon>(Firearm::Glock, 2, 1);
    guestWeapon.operator()<P345Weapon>(Firearm::P345, 2, 1);
    guestWeapon.operator()<RevolverWeapon>(Firearm::Revolver, 2, 1);
    guestWeapon.operator()<VP70Weapon>(Firearm::VP70, 2, 1);
    guestWeapon.operator()<TMPWeapon>(Firearm::TMP, 1, 3);
    guestWeapon.operator()<MP5Weapon>(Firearm::MP5, 1, 3);
    guestWeapon.operator()<M16Weapon>(Firearm::M16, 1, 2);
    guestWeapon.operator()<G43Weapon>(Firearm::G43, 1, 0);
    guestWeapon.operator()<ShotgunWeapon>(Firearm::Shotgun, 1, 5);
    guestWeapon.operator()<FamasWeapon>(Firearm::Famas, 1, 2);
    CAK47 sample{};
    for (int id : {-1, 0, 31, 99, 1023, 1024})
    {
        sample.m_iId = id;
        Expect(!ClassifyScenarioEnchantWeapon(sample).hand, "reject invalid or unregistered IDs");
    }
    std::cout << "weapon classifications=" << count << '\n';
}

#ifndef CSOL_ENCHANT_FULL_CATALOG
void NativeFrames()
{
    Case c;
    Equipped(c);
    auto& player = c.player;
    auto& gun = *c.weapon;
    const auto attempt = [&](int reserve)
    {
        player.m_flNextAttack = 0;
        gun.m_flNextPrimaryAttack = gun.m_flNextSecondaryAttack = -.01f;
        gun.m_fInReload = false;
        gun.m_iClip = 1;
        CSOL_SetAmmoCount(player, gun.m_iPrimaryAmmoType, reserve);
        player.pev->button = IN_RELOAD;
        player.ItemPostFrame();
        return player.m_flNextAttack;
    };
    const auto commit = [&]()
    {
        player.pev->button = 0;
        player.m_flNextAttack = -.01f;
        player.ItemPostFrame();
        Require(!gun.m_fInReload && !CSOL_RulesRejected(), "real AK47 reload committed");
    };
    const auto reserve = [&]() { return CSOL_AmmoCount(player, gun.m_iPrimaryAmmoType); };
    probe.free = true;
    attempt(0);
    Expect(!gun.m_fInReload && !probe.started, "disabled integration leaves zero-reserve reload inaccessible");
    const float baseReload = attempt(6);
    Require(gun.m_fInReload && baseReload > 0, "ordinary AK47 reload starts");
    commit();
    Expect(gun.m_iClip == 7 && reserve() == 0 && !probe.finished, "ordinary partial ammunition transfer");
    const float baseShot = Shoot(c, 3);
    Require(baseShot > 0, "native AK47 has a positive shot interval");
    probe.enabled = true;
    probe.shotTime = probe.reloadTime = .5f;
    const float adjusted = attempt(0);
    Require(gun.m_fInReload && probe.started == 1 && Near(adjusted, baseReload * .5f),
        "zero-reserve reload starts at the combined interval");
    commit();
    Expect(gun.m_iClip == gun.iMaxClip() && reserve() == 0 && probe.finished == 1,
        "free transfer fills without inventing reserve");
    player.ItemPostFrame();
    Expect(probe.finished == 1, "no duplicate completion on later frames");
    attempt(5);
    probe.free = false;
    commit();
    Expect(gun.m_iClip == 6 && reserve() == 0 && probe.finished == 2, "revocation before reload completion");
    attempt(4);
    probe.free = true;
    commit();
    Expect(gun.m_iClip == gun.iMaxClip() && reserve() == 4 && probe.finished == 3, "allowance acquired in flight");
    attempt(0);
    probe.free = false;
    commit();
    Expect(gun.m_iClip == 1 && reserve() == 0 && probe.finished == 3,
        "revocation with no remaining ammunition gives no completion bonus");
    const float normal = Shoot(c, 3);
    Expect(probe.fired == 1 && probe.traced == 1 && !probe.current && Near(normal, baseShot * .5f),
        "one native shot and trace, with a scaled recovery");
    probe.refund = true;
    gun.m_iClip = 3;
    gun.m_flNextPrimaryAttack = gun.m_flNextSecondaryAttack = -.01f;
    player.pev->button = IN_ATTACK;
    player.m_flNextAttack = 0;
    player.ItemPostFrame();
    Expect(gun.m_iClip == 3 && probe.fired == 2 && probe.returned == 1 &&
        probe.traced == 2 && !probe.current && Near(gun.m_flNextPrimaryAttack, normal),
        "refunded live shot keeps accelerated recovery even with the same final clip");
    probe.free = false;
    const int shots = probe.fired;
    Shoot(c, 0);
    Expect(probe.fired == shots && !probe.current, "dry trigger emits no shot");
}
void ExpandedAndShellFrames()
{
    Case c;
    Equipped(c);
    // The stock test engine always returns the low bound, outside the buckshot unit disk.
    g_engfuncs.pfnRandomFloat = [](float low, float high) { return (low + high) * .5f; };
    g_engfuncs.pfnPointContents = [](const float*) { return CONTENTS_EMPTY; };
    probe = {};
    probe.enabled = true;
    auto& player = c.player;
    const auto ready = [&](CBasePlayerWeapon& gun)
    {
        player.m_flNextAttack = -.01f;
        gun.m_flNextPrimaryAttack = gun.m_flNextSecondaryAttack = gun.m_flTimeWeaponIdle = -.01f;
        player.pev->button = 0;
    };

    auto& ak = *c.weapon;
    const int expanded = ak.iMaxClip() * 5;
    const auto reserve = [&]() { return CSOL_AmmoCount(player, ak.m_iPrimaryAmmoType); };
    for (bool free : {false, true})
    {
        probe.free = free;
        ready(ak);
        ak.m_iClip = expanded;
        CSOL_SetAmmoCount(player, ak.m_iPrimaryAmmoType, 6);
        ak.Reload();
        Expect(!ak.m_fInReload && ak.m_iClip == expanded && reserve() == 6,
            "overfull AK47 cannot begin another physical reload");
        ak.m_fInReload = false;
        ready(ak);
        ak.m_iClip = 1;
        ak.Reload();
        Require(ak.m_fInReload, "AK47 starts below capacity");
        ak.m_iClip = expanded; // The host skill replenishes the active gun before commit.
        ready(ak);
        player.ItemPostFrame();
        Expect(!ak.m_fInReload && ak.m_iClip == expanded && reserve() == 6 && !probe.finished,
            "in-flight expansion does not move rounds back to reserve or trigger a completion");
    }

    const auto exercise = [&](const char* name, int id, int pellets)
    {
        auto* ed = Engine::Create(Engine::String(name));
        auto* weapon = dynamic_cast<CBasePlayerWeapon*>(CBaseEntity::Instance(ed));
        ItemInfo info{};
        Require(weapon && weapon->GetItemInfo(&info) && info.iId == id && CSOL_RegisterItemInfo(info), name);
        auto& gun = *weapon;
        // BALROG-11's map resource guard is separate. Populate the SDK item record
        // from its real GetItemInfo and run its actual reload, idle and primary attack.
        if (id == csol::balrog11::Id) gun.CBasePlayerWeapon::Spawn();
        else gun.Spawn();
        gun.m_pPlayer = &player;
        gun.AttachToPlayer(&player);
        player.m_pActiveItem = player.m_rgpPlayerItems[PRIMARY_WEAPON_SLOT] = weapon;
        CSOL_RegisterAmmoName(2, info.pszAmmo1);
        gun.m_iPrimaryAmmoType = 2;
        const int capacity = gun.iMaxClip();
        Require(capacity > 3, "valid native shotgun magazine");
        const auto stock = [&]() { return CSOL_AmmoCount(player, gun.m_iPrimaryAmmoType); };
        const auto start = [&](int clip, int ammo, bool free = false)
        {
            probe = {};
            probe.enabled = true;
            probe.free = free;
            gun.m_fInSpecialReload = 0;
            gun.m_iClip = clip;
            CSOL_SetAmmoCount(player, gun.m_iPrimaryAmmoType, ammo);
            player.ammo_buckshot = ammo;
            ready(gun);
            gun.Reload();
        };
        const auto idle = [&]() { ready(gun); gun.WeaponIdle(); };
        const auto insert = [&]()
        {
            const int before = gun.m_iClip;
            idle();
            Require(gun.m_fInSpecialReload == 2 && gun.m_iClip == before,
                "shell animation precedes insertion");
            idle();
            Require(gun.m_fInSpecialReload == 1 && gun.m_iClip == before + 1,
                "actual shell inserted");
        };

        start(1, 0, true);
        Require(gun.m_fInSpecialReload == 1 && probe.started == 1, "free shotgun reload begins");
        probe.free = false;
        idle();
        Expect(!gun.m_fInSpecialReload && gun.m_iClip == 1 && !stock() && !probe.finished,
            "no shotgun completion when allowance disappears before first shell");
        start(1, 1);
        idle();
        Require(gun.m_fInSpecialReload == 2, "shell animation started");
        CSOL_SetAmmoCount(player, gun.m_iPrimaryAmmoType, 0);
        idle();
        Expect(!gun.m_fInSpecialReload && gun.m_iClip == 1 && !probe.finished,
            "reserve depletion before shell transfer gives no completion");
        start(1, 1);
        insert();
        Expect(!stock() && !probe.finished, "insertion alone does not finish a reload");
        idle();
        idle();
        Expect(!gun.m_fInSpecialReload && gun.m_iClip == 2 && probe.finished == 1,
            "last reserve shell and pump trigger exactly once");
        start(capacity - 2, 0, true);
        insert();
        insert();
        idle();
        Expect(!gun.m_fInSpecialReload && gun.m_iClip == capacity && !stock() && probe.finished == 1,
            "two free shells and pump trigger exactly once");
        start(1, 2);
        insert();
        ready(gun);
        gun.PrimaryAttack();
        Expect(!gun.m_fInSpecialReload && !probe.finished && probe.fired == 1 &&
            probe.traced == pellets && !probe.current, "one interrupted reload and a single multi-pellet volley");
        start(1, 0, true);
        probe.free = false;
        idle();
        Expect(!probe.finished, "interrupted shell does not credit the next reload");
        start(1, 1);
        insert();
        ++player.m_iNumSpawns;
        idle();
        Expect(!probe.finished, "a previous spawn cannot credit the next life");
        start(1, 1);
        insert();
        ++ed->serialnumber;
        idle();
        Expect(!probe.finished, "a reused weapon slot cannot inherit a shell");
        start(1, 1);
        insert();
        player.m_pActiveItem = &ak;
        idle();
        Expect(!probe.finished, "inactive shotgun cannot credit another weapon");
        player.m_pActiveItem = weapon;
        for (bool free : {false, true})
        {
            start(capacity * 3, 1, free);
            Expect(!gun.m_fInSpecialReload && !probe.started && stock() == 1,
                "overfull shotgun rejects reload");
            start(1, 1, free);
            idle();
            Require(gun.m_fInSpecialReload == 2, "expansion can occur mid-animation");
            gun.m_iClip = capacity * 3;
            idle();
            Expect(!gun.m_fInSpecialReload && gun.m_iClip == capacity * 3 && stock() == 1 && !probe.finished,
                "in-flight expansion leaves shotgun stock intact without completing a virtual insertion");
        }
        player.m_pActiveItem = player.m_rgpPlayerItems[PRIMARY_WEAPON_SLOT] = &ak;
        gun.m_pPlayer = nullptr;
        gun.pev->owner = nullptr;
        Engine::Remove(ed);
    };
    exercise("weapon_m3", WEAPON_M3, 9);
    exercise("weapon_xm1014", WEAPON_XM1014, 6);
    exercise(csol::balrog11::Classname, csol::balrog11::Id, csol::balrog11::Pellets);
}
#endif
}

int main(int argc, char** argv)
{
    try
    {
        Require(argc == 2, "catalog, attack or shells fixture");
        if (std::string_view(argv[1]) == "catalog") WeaponCatalog();
#ifndef CSOL_ENCHANT_FULL_CATALOG
        else if (std::string_view(argv[1]) == "attack") NativeFrames();
        else if (std::string_view(argv[1]) == "shells") ExpandedAndShellFrames();
#endif
        else throw std::runtime_error("unknown weapon group");
    }
    catch (const std::exception& error)
    { ++sdk_test::failures; std::cerr << "ERROR " << error.what() << '\n'; }
    std::cout << "behaviorChecks=" << behaviorChecks << " checks=" << sdk_test::checks
        << " failures=" << sdk_test::failures << '\n';
    return sdk_test::failures ? 1 : 0;
}
