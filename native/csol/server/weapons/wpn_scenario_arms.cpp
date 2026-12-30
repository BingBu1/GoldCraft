// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "../ammo_enchant_weapon.h"
#include "../ammo_enchant_effects.h"
#include "wpn_scenario_arms.h"
#include "weapons.h"
#include "weapon_slots.h"
#include "weapon_call_guard.h"
#include "weapon_damage_mode.h"
#include "weapon_service.h"
#include "ammo_registry.h"
#include "primary_purchase.h"
#include "skull_ballistics.h"
#include "../scenario/core/scenario_runtime.h"
#include "../scenario/core/scenario_session.h"
#include "../scenario/monsters/scenario_monster_pool.h"
#include "../../weapons/machinegun_prediction.hpp"
#include "../../weapons/scenario_arms_hud.hpp"
#include "../../scenario/custom/road_supply.hpp"
#include "goldcraft/inventory_restore.hpp"
#include "goldcraft/resource_sync_hash.hpp"
#include "studio.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <string>

namespace
{
namespace arm = csol::scenario_arms;
struct ArmEvents { unsigned short primary{}, secondary{}; };
std::array<ArmEvents, std::size(arm::Weapons)> events;
bool ready{}, waterReady{};
int trail{}, blast{}, secondBlast{};
constexpr const char* Debris[]{"weapons/debris1.wav","weapons/debris2.wav","weapons/debris3.wav"};
constexpr const char* OtherSounds[]{
    "weapons/ak47_boltpull.wav", "weapons/ak47_clipin.wav", "weapons/ak47_clipout.wav",
    "weapons/Dmp7_draw.wav", "weapons/Dmp7_drop.wav", "weapons/mp7_foley2.wav", "weapons/mp7_foley4.wav",
    "weapons/svdex_clipin.wav", "weapons/svdex_clipon.wav", "weapons/svdex_clipout.wav",
    "weapons/svdex_draw.wav", "weapons/svdex_foley1.wav", "weapons/svdex_foley2.wav",
    "weapons/svdex_foley3.wav", "weapons/svdex_foley4.wav", "weapons/svdex_Exp.wav", arm::LauncherSound
};
constexpr const char* HudAtlases[]{
    arm::AmmoAtlas, "sprites/csol/640hud21.spr", "sprites/csol/640hud32.spr",
    "sprites/csol/640hud36.spr", "sprites/csol/640hud41.spr", "sprites/scope_vip_grenade.spr"
};
struct Model { const char* path; int version; const char* digest; };
constexpr Model Models[]{
#include "../../weapons/scenario_arms_models.inc"
};

constexpr Model WaterModels[]{
#include "../../weapons/watergun_models.inc"
};
constexpr const char* WaterFiles[]{
    "sprites/csol/640hud40.spr", "sprites/csol/640hud16.spr", "sprites/csol/crosshairs.spr",
    "models/p_watergun.json", "models/texture/#252242watergun_p.bmp"
};
constexpr const char* WaterEffects[]{
    arm::WaterMuzzleSprite, "models/pshell.mdl", "sprites/pistol_smoke1.spr", "sprites/pistol_smoke2.spr",
    "sprites/wall_puff1.spr", "sprites/wall_puff2.spr", "sprites/wall_puff3.spr", "sprites/wall_puff4.spr"
};
constexpr const char* WaterSounds[]{
    "weapons/water_clipout.wav", "weapons/water_clipin.wav", "weapons/water_pump.wav", "weapons/water_draw.wav"
};

bool VerifiedFile(const char* path, const char* expected, int studioVersion = 0)
{
    if (!g_engfuncs.pfnLoadFileForMe || !g_engfuncs.pfnFreeFile) return false;
    int length{};
    auto* data = LOAD_FILE_FOR_ME(path, &length);
    if (!data) return false;
    bool valid = length > 0;
    if (studioVersion)
    {
        studiohdr_t header{};
        if (length >= int(sizeof(header))) std::memcpy(&header, data, sizeof(header));
        valid = header.id == 0x54534449 && header.length == length && header.version == studioVersion;
    }
    goldcraft::resource_sync::Hasher hash;
    goldcraft::resource_sync::Digest digest{};
    valid = valid && std::strlen(expected) == 2 * digest.size() && hash.Update(data, length) && hash.Finish(digest);
    FREE_FILE(data);
    if (!valid) return false;
    constexpr char hex[] = "0123456789abcdef";
    for (std::size_t i = 0; i < digest.size(); ++i)
        if (expected[2*i] != hex[digest[i] >> 4] || expected[2*i + 1] != hex[digest[i] & 15]) return false;
    return true;
}
bool ModelMatches(const Model& model)
{
    return VerifiedFile(model.path, model.digest, model.version);
}
bool File(const char* path)
{
    if (g_engfuncs.pfnGetFileSize && GET_FILE_SIZE(path) > 0) return true;
    ALERT(at_warning, "[CSOL] Missing scenario weapon resource %s\n", path);
    return false;
}
bool WeaponResourcesPresent(bool water)
{
    for (const auto& gun : arm::Weapons)
    {
        if ((gun.id == arm::WaterGun) != water) continue;
        if (!File(gun.hud) || !File(gun.event) || (gun.secondEvent && !File(gun.secondEvent)) ||
            !File((std::string("sound/") + arm::FireSounds[&gun - arm::Weapons]).c_str())) return false;
    }
    for (const auto& row : arm::Cards)
    {
        if ((row.id == arm::WaterGun) != water) continue;
        for (const auto* path : {row.normal, row.selected, row.primary, row.secondary})
            if (*path && !File(path)) return false;
    }
    if (!water) return true;
    for (auto* path : WaterFiles) if (!File(path)) return false;
    for (auto* path : WaterEffects) if (!File(path)) return false;
    for (auto* name : WaterSounds) if (!File((std::string("sound/") + name).c_str())) return false;
    if (!File("gfx/tattoo/MaleShort.tga")) return false;
    for (const auto& model : WaterModels) if (!ModelMatches(model)) return false;
    return VerifiedFile("models/p_watergun.json", "ad66f67b8494e5eb2c366f6b7f388d015287cc74555ddb7a79895265ce254440") &&
        VerifiedFile("models/texture/#252242watergun_p.bmp", "8bb6efffc83b0ccd8faba25d2d0b59ab21ddcecd84102c6c5e3a5cdfcea53afb") &&
        VerifiedFile(arm::WaterMuzzleSprite, "08e7ad2daa01e59f9c0b4c3fcea2e0fc023246ffc8f5a91cd405521ab95c9b21");
}
bool ResourcesPresent()
{
    for (const auto& model : Models)
    {
        if (!std::strcmp(model.path, "models/supplybox.mdl")) continue;
        if (!ModelMatches(model))
        {
            ALERT(at_warning, "[CSOL] Invalid scenario weapon model %s\n", model.path);
            return false;
        }
    }
    for (auto* path : HudAtlases) if (!File(path)) return false;
    for (auto* path : {arm::SvdSmokeSprite, arm::SvdMuzzleSprite, "sprites/fexplo.spr", "sprites/eexplo.spr"})
        if (!File(path)) return false;
    for (auto* name : Debris) if (!File((std::string("sound/") + name).c_str())) return false;
    // These dependencies are registered by the model material collector.
    // Missing sidecars must fail the entire group before the first grant.
    for (auto* path : {"models/p_svdex.json", "models/texture/#256257svdex_p.bmp",
             "models/texture/#116127ak_02_p.BMP", "models/texture/#128124ak_01_p.BMP",
             "models/texture/#128125MP7A1_PW.bmp", "models/texture/#256252hand.BMP",
             "models/texture/#508506CSO_Girl_Hand.bmp", "gfx/tattoo/FemaleShort.tga",
             "gfx/tattoo/MaleLong.tga", "gfx/tattoo/MaleOrg.tga", "gfx/tattoo/tattoo.cso"})
        if (!File(path)) return false;
    for (auto* name : OtherSounds) if (!File((std::string("sound/") + name).c_str())) return false;
    return true;
}
}

class CScenarioArm : public CBasePlayerWeapon, public goldcraft::inventory::RestorableWeapon
{
public:
    explicit CScenarioArm(const arm::Weapon& gun) : spec(gun) {}
    int iItemSlot() override { return PRIMARY_WEAPON_SLOT; }
    float GetMaxSpeed() override { return spec.speed; }
    BOOL UseDecrement() override { return TRUE; }
    BOOL CanDeploy() override { return CSOL_WeaponsReady() && CSOL_ScenarioArmReady(spec.id) && CSOL_UsesScenarioRules(); }
    BOOL IsUseable() override { return grenades > 0 || CBasePlayerWeapon::IsUseable(); }
    void Precache() override;
    void Spawn() override;
    int GetItemInfo(ItemInfo*) override;
    BOOL Deploy() override;
    void Holster(int skip = 0) override;
    void PrimaryAttack() override;
    void SecondaryAttack() override;
    void Reload() override;
    void WeaponIdle() override;
    bool SaveInventorySnapshot(goldcraft::inventory::Snapshot&) const noexcept override;
    bool RestoreInventorySnapshot(const goldcraft::inventory::Snapshot&) noexcept override;
    bool RestoreInventoryBinding(CBasePlayer& player) noexcept override
    { return m_pPlayer == &player && pev->owner == player.edict(); }

    const arm::Weapon& spec;
    int grenades{-1};
    bool deployed{};
private:
    bool Launch(const CSOLWeaponCall& call, EHANDLE& rocket, EHANDLE& contact, bool& blocked);
    const ArmEvents& Events() const { return events[&spec - arm::Weapons]; }
    struct State { int grenades; bool deployed; };
};
template<int Index>
class CScenarioGun final : public CScenarioArm
{
public:
    CScenarioGun() : CScenarioArm(arm::Weapons[Index]) {}
};
using CScenarioAK = CScenarioGun<0>;
using CScenarioDual = CScenarioGun<1>;
using CScenarioSvd = CScenarioGun<2>;
using CWaterGun = CScenarioGun<3>;
static_assert(arm::Weapons[3].id == arm::WaterGun);
LINK_ENTITY_TO_CLASS(weapon_watergun, CWaterGun, CCSPlayerWeapon)
LINK_ENTITY_TO_CLASS(weapon_ak47l, CScenarioAK, CCSPlayerWeapon)
LINK_ENTITY_TO_CLASS(weapon_mp7a1d, CScenarioDual, CCSPlayerWeapon)
LINK_ENTITY_TO_CLASS(weapon_svdex, CScenarioSvd, CCSPlayerWeapon)

const arm::Weapon* CSOL_ScenarioArm(const CBasePlayerWeapon& weapon) noexcept
{
    const auto* spec = arm::Find(weapon.m_iId);
    if (!spec) return nullptr;
    const auto* gun = dynamic_cast<const CScenarioArm*>(&weapon);
    return gun && &gun->spec == spec && FClassnameIs(weapon.pev, spec->classname) ? spec : nullptr;
}

bool CSOL_SupplyResourcesReady() noexcept
{
    namespace road = csol::scenario::supply;
    for (const auto& model : Models)
        if (!std::strcmp(model.path, road::BoxModel))
            return ModelMatches(model) && VerifiedFile(road::SoundFile, road::SoundDigest);
    return false;
}

bool CSOL_ScenarioArmsReady() noexcept { return ready; }
bool CSOL_ScenarioArmReady(int id) noexcept
{
    return id == arm::WaterGun ? waterReady : ready && arm::Find(id);
}

void CSOL_PrecacheScenarioArms()
{
    ready = waterReady = false;
    events = {};
    if (!ResourcesPresent() || !WeaponResourcesPresent(false)) return;
    const bool water = WeaponResourcesPresent(true);
    for (auto* path : HudAtlases) PRECACHE_GENERIC(const_cast<char*>(path));
    for (const auto& row : arm::Cards)
    {
        if (!water && row.id == arm::WaterGun) continue;
        for (const auto* path : {row.normal, row.selected, row.primary, row.secondary})
            if (*path && !(row.id == arm::Svd && path == arm::RifleAmmo)) PRECACHE_GENERIC(const_cast<char*>(path));
    }
    for (auto* sound : OtherSounds) PRECACHE_SOUND(const_cast<char*>(sound));
    for (auto* sound : Debris) PRECACHE_SOUND(const_cast<char*>(sound));
    PRECACHE_GENERIC("models/p_svdex.json");
    PRECACHE_GENERIC("models/texture/#256257svdex_p.bmp");
    if (!PRECACHE_MODEL(const_cast<char*>(arm::SvdMuzzleSprite))) return;
    trail = PRECACHE_MODEL(const_cast<char*>(arm::SvdSmokeSprite));
    blast = PRECACHE_MODEL("sprites/fexplo.spr");
    secondBlast = PRECACHE_MODEL("sprites/eexplo.spr");
    if (!trail || !blast || !secondBlast) return;
    const auto cacheWeapon = [](const arm::Weapon& spec) {
        UTIL_PrecacheOtherWeapon(spec.classname);
        const auto* info = CSOL_ItemInfo(spec.id);
        const auto& indices = events[&spec - arm::Weapons];
        return info && info->pszName && !std::strcmp(info->pszName, spec.classname) &&
            indices.primary && (!spec.secondEvent || indices.secondary);
    };
    for (const auto& spec : arm::Weapons)
        if (spec.id != arm::WaterGun && !cacheWeapon(spec)) return;
    ready = true;
    if (!water) return;
    for (auto* path : WaterFiles) PRECACHE_GENERIC(const_cast<char*>(path));
    for (auto* path : WaterEffects) if (!PRECACHE_MODEL(const_cast<char*>(path))) return;
    for (auto* path : WaterSounds) PRECACHE_SOUND(const_cast<char*>(path));
    waterReady = cacheWeapon(*arm::Find(arm::WaterGun));
}

void CScenarioArm::Precache()
{
    for (auto* path : {spec.viewModel, spec.playerModel, spec.worldModel})
        if (!PRECACHE_MODEL(const_cast<char*>(path))) return;
    if (spec.id != arm::WaterGun)
        PRECACHE_MODEL(const_cast<char*>(spec.id == arm::Svd ? arm::HeavyShell : arm::Shell));
    if (spec.id == arm::Svd) PRECACHE_MODEL(const_cast<char*>(arm::SvdGrenadeModel));
    const auto index = &spec - arm::Weapons;
    PRECACHE_GENERIC(spec.hud);
    PRECACHE_SOUND(const_cast<char*>(arm::FireSounds[index]));
    events[index].primary = PRECACHE_EVENT(1, spec.event);
    if (spec.secondEvent) events[index].secondary = PRECACHE_EVENT(1, spec.secondEvent);
}

void CScenarioArm::Spawn()
{
    if (!CanDeploy()) { UTIL_Remove(this); return; }
    m_iId = spec.id;
    SET_MODEL(edict(), spec.worldModel);
    m_iDefaultAmmo = spec.clip;
    m_flAccuracy = arm::InitialAccuracy(spec.id);
    if (spec.id == arm::Svd) grenades = arm::SvdGrenadeCapacity;
    FallInit();
    CBasePlayerWeapon::Spawn();
}
int CScenarioArm::GetItemInfo(ItemInfo* info)
{
    info->pszName = spec.classname;
    info->pszAmmo1 = spec.ammo;
    info->iMaxAmmo1 = spec.reserve;
    info->pszAmmo2 = spec.id == arm::Svd ? arm::SecondaryAmmo : nullptr;
    info->iMaxAmmo2 = spec.id == arm::Svd ? arm::SvdGrenadeCapacity : -1;
    info->iMaxClip = spec.clip;
    info->iSlot = 0;
    info->iPosition = spec.position;
    info->iId = m_iId = spec.id;
    info->iFlags = 0;
    info->iWeight = 25;
    return 1;
}
BOOL CScenarioArm::Deploy()
{
    const CSOLWeaponCall call(*this);
    if (!call.Current()) return FALSE;
    deployed = false;
    m_flAccuracy = arm::InitialAccuracy(spec.id);
    m_iShotsFired = 0;
    m_bDelayFire = false;
    if (spec.id == arm::DualMP7) m_iWeaponState = (m_iClip & 1) ? 0 : arm::Left;
    const char* extension = spec.id == arm::AK ? "ak47" : spec.id == arm::DualMP7 ? "dualpistols" :
        spec.id == arm::WaterGun ? "m249" : "rifle";
    if (!DefaultDeploy(const_cast<char*>(spec.viewModel), const_cast<char*>(spec.playerModel),
            spec.drawAnim, const_cast<char*>(extension), UseDecrement()) || !call.Current()) return FALSE;
    m_pPlayer->m_flNextAttack = UTIL_WeaponTimeBase() + arm::DrawTime(spec.id);
    m_flTimeWeaponIdle = UTIL_WeaponTimeBase() + 1.5f;
    deployed = true;
    return TRUE;
}
void CScenarioArm::Holster(int skip)
{
    const CSOLWeaponCall call(*this);
    if (!call.Current(false)) return;
    deployed = false;
    CBasePlayerWeapon::Holster(skip);
}

void CScenarioArm::PrimaryAttack()
{
    const CSOLWeaponCall call(*this);
    if (!call.Current() || !m_pPlayer->IsAlive()) return;
    const float now = UTIL_WeaponTimeBase();
    const auto previousAccuracy = m_flAccuracy;
    if (spec.id != arm::Svd)
    {
        m_bDelayFire = true;
        m_iShotsFired = std::min(255, m_iShotsFired + 1);
        m_flAccuracy = arm::Accuracy(spec.id, m_iShotsFired);
    }
    if (m_iClip <= 0)
    {
        if (m_fFireOnEmpty)
        {
            m_flNextPrimaryAttack = now + arm::Empty(spec.id);
            PlayEmptySound();
        }
        if (call.Current() && TheBots) TheBots->OnEvent(EVENT_WEAPON_FIRED_ON_EMPTY, m_pPlayer);
        return;
    }
    const bool dual = spec.id == arm::DualMP7;
    const bool right = dual && !(m_iWeaponState & arm::Left);
    if (dual) m_iWeaponState ^= arm::Left;
    --m_iClip;
    m_flNextPrimaryAttack = m_flNextSecondaryAttack = now + spec.cycle;
    m_flTimeWeaponIdle = now + arm::FireIdle(spec.id);
    m_pPlayer->pev->effects |= EF_MUZZLEFLASH;
    m_pPlayer->SetAnimation(right ? PLAYER_ATTACK2 : PLAYER_ATTACK1);
    if (!call.Current()) return;
    m_pPlayer->m_iWeaponVolume = (spec.id == arm::AK || spec.id == arm::WaterGun) ? 600 : 2048;
    m_pPlayer->m_iWeaponFlash = spec.id == arm::WaterGun ? 128 : spec.id == arm::AK ? 512 : 256;
    const auto& player = *m_pPlayer->pev;
    const auto punch = player.punchangle;
    const arm::Motion motion{(player.flags & FL_ONGROUND) != 0, (player.flags & FL_DUCKING) != 0, player.velocity.Length2D()};
    const auto seed = m_pPlayer->random_seed;
    UTIL_MakeVectors(player.v_angle + punch);
    if (!call.Current()) return;
    const auto origin = m_pPlayer->GetGunPosition();
    if (!call.Current()) return;
    const auto mode = CSOL_CurrentWeaponDamageMode(CSOLWeaponDamageMode::Normal);
    const int damage = mode == CSOLWeaponDamageMode::Scenario ? spec.scenarioDamage :
        mode == CSOLWeaponDamageMode::Zombie ? spec.zombieDamage : spec.normalDamage;
    const auto dir = CSOL_FireScenarioBullet(*m_pPlayer, origin, gpGlobals->v_forward,
        arm::Spread(spec.id, previousAccuracy, motion, mode == CSOLWeaponDamageMode::Scenario), damage, seed, spec);
    if (!call.Current()) return;
    float zero[3]{};
    PLAYBACK_EVENT_FULL(FEV_NOTHOST, m_pPlayer->edict(), right ? Events().secondary : Events().primary,
        0, zero, zero, dir.x, dir.y, int(punch.x * 100), int(punch.y * 100), dual && m_iClip <= 1, FALSE);
    if (!call.Current()) return;
    if (!m_iClip && CSOL_ReloadAvailable(*this, CSOL_AmmoCount(*m_pPlayer, m_iPrimaryAmmoType)) <= 0)
        m_pPlayer->SetSuitUpdate("!HEV_AMO0", SUIT_SENTENCE, SUIT_REPEAT_OK);
    if (!call.Current()) return;
    if (spec.id == arm::Svd)
    {
        auto& angle = m_pPlayer->pev->punchangle;
        angle.x -= angle.x * .25f + UTIL_SharedRandomFloat(seed + 4, .55f, 1.f);
        angle.y += UTIL_SharedRandomFloat(seed + 5, -.65f, .95f);
    }
    else
    {
        const auto k = arm::Recoil(spec.id, motion);
        KickBack(k.pitch, k.yaw, k.pitchGrowth, k.yawGrowth, k.pitchLimit, k.yawLimit, k.change);
    }
}

void CScenarioArm::Reload()
{
    const CSOLWeaponCall call(*this);
    if (!call.Current() || m_fInReload || m_iClip >= spec.clip ||
        CSOL_ReloadAvailable(*this, CSOL_AmmoCount(*m_pPlayer, m_iPrimaryAmmoType)) <= 0) return;
    if (!DefaultReload(spec.clip, spec.reloadAnim, spec.reload) || !call.Current()) return;
    if (spec.id == arm::AK || spec.id == arm::WaterGun)
    {
        if (spec.id == arm::AK) m_pPlayer->pev->fov = m_pPlayer->m_iFOV = 90;
        m_flAccuracy = arm::InitialAccuracy(spec.id);
        m_bDelayFire = false;
        m_iShotsFired = 0;
    }
    m_pPlayer->SetAnimation(PLAYER_RELOAD);
}

void CScenarioArm::WeaponIdle()
{
    const CSOLWeaponCall call(*this);
    if (!call.Current()) return;
    ResetEmptySound();
    m_pPlayer->GetAutoaimVector(AUTOAIM_10DEGREES);
    if (!call.Current() || m_flTimeWeaponIdle > UTIL_WeaponTimeBase() ||
        (spec.id == arm::DualMP7 && !m_iClip)) return;
    m_flTimeWeaponIdle = UTIL_WeaponTimeBase() + arm::Idle(spec.id);
    SendWeaponAnim(arm::IdleAnimation(spec.id, m_iClip), UseDecrement());
}

bool CScenarioArm::SaveInventorySnapshot(goldcraft::inventory::Snapshot& out) const noexcept
{
    const State state{grenades, deployed};
    out.kind = spec.id;
    out.bytes = sizeof(state);
    std::memcpy(out.data.data(), &state, sizeof(state));
    return true;
}
bool CScenarioArm::RestoreInventorySnapshot(const goldcraft::inventory::Snapshot& in) noexcept
{
    if (in.kind != static_cast<unsigned>(spec.id) || in.bytes != sizeof(State)) return false;
    State state{};
    std::memcpy(&state, in.data.data(), sizeof(state));
    if (spec.id == arm::Svd ? !arm::ValidGrenades(state.grenades) : state.grenades != -1) return false;
    grenades = state.grenades;
    deployed = state.deployed;
    return true;
}
int CSOL_SvdGrenades(const CBasePlayerWeapon& weapon) noexcept
{
    if (weapon.m_iId != arm::Svd || !CSOL_ScenarioArm(weapon)) return -1;
    return static_cast<const CScenarioArm&>(weapon).grenades;
}
bool CSOL_RestoreSvdGrenades(CBasePlayerWeapon& weapon, int count) noexcept
{
    if (!arm::ValidGrenades(count) || weapon.m_iId != arm::Svd || !CSOL_ScenarioArm(weapon)) return false;
    static_cast<CScenarioArm&>(weapon).grenades = count;
    return true;
}
bool CSOL_RefillSvdGrenades(CBasePlayerWeapon& weapon) noexcept
{
    return CSOL_RestoreSvdGrenades(weapon, arm::SvdGrenadeCapacity);
}
bool CSOL_GiveScenarioArm(CBasePlayer& player, int id, bool starting)
{
    const auto* gun = arm::Find(id);
    if (!gun || !CSOL_ScenarioArmReady(id) || !CSOL_UsesScenarioRules() ||
        (starting && player.m_rgpPlayerItems[PRIMARY_WEAPON_SLOT])) return false;
    const CSOLGunPurchaseAdapter adapter{id, PRIMARY_WEAPON_SLOT, gun->classname,
        [](CBasePlayer&, int requested) noexcept { return CSOL_ScenarioArmReady(requested) && CSOL_UsesScenarioRules(); },
        [](const CBasePlayerWeapon& w, int requested) noexcept
        { return w.m_iId == requested && CSOL_ScenarioArm(w); },
        [](const CBasePlayerWeapon& w, int requested) noexcept
        { return w.m_iId == requested && CSOL_ScenarioArm(w) && static_cast<const CScenarioArm&>(w).deployed; }};
    return starting ? CSOL_GrantStartingGun(player, adapter) : CSOL_DeliverAdaptedGun(player, adapter);
}
void CSOL_PackScenarioArm(const CBasePlayerWeapon* weapon, weapon_data_s* data)
{
    if (!weapon || !data || !CSOL_ScenarioArm(*weapon)) return;
    data->fuser1 = weapon->m_flAccuracy;
    data->fuser2 = std::max(-.001f, weapon->m_flDecreaseShotsFired - gpGlobals->time);
    data->m_fInZoom = weapon->m_iShotsFired;
    data->iuser1 = std::max(0, static_cast<const CScenarioArm*>(weapon)->grenades);
    data->m_iWeaponState = (weapon->m_iWeaponState & arm::Left) |
        (weapon->m_bDelayFire ? arm::Delayed : 0) | (weapon->m_iDirection ? arm::Direction : 0);
    const float lock = weapon->m_fInReload && weapon->m_pPlayer ? weapon->m_pPlayer->m_flNextAttack : 0.f;
    csol::machineguns::PackAttackClock(*data, weapon->m_flNextPrimaryAttack, lock);
    // Paired attack deadlines must survive the millisecond delta truncation.
    if (weapon->m_flNextPrimaryAttack == weapon->m_flNextSecondaryAttack) data->m_iWeaponState |= arm::Paired;
}

class CScenarioSvdRocket final : public CBaseEntity, public CSOLWeaponDamageSource
{
public:
    int DamageWeaponId() const override { return arm::Svd; }
    void Spawn() override;
    void OnDestroy() override
    {
        runtime.reset();
        access.reset();
        CBaseEntity::OnDestroy();
    }
    void Impact(CBaseEntity* other);
    void Ignite();
    void Follow();
    EHANDLE owner;
    csol::scenario::enchant::fx::Projectile enchant{};
    Vector launchPoint;
    int life{};
    std::uint64_t round{};
    std::shared_ptr<const CSOLScenarioEntityAccess> access;
    std::shared_ptr<CCSOLScenarioRuntime> runtime;
private:
    bool Current(const EHANDLE& self, const CSOLScenarioSdkScope& scope) const;
    void Blast(const Vector& center, const EHANDLE& self, const CSOLScenarioSdkScope& scope);
    bool exploded{};
};
LINK_ENTITY_TO_CLASS(svd_rocket, CScenarioSvdRocket, CCSEntity)

bool CScenarioArm::Launch(const CSOLWeaponCall& call, EHANDLE& launched, EHANDLE& contact, bool& blocked)
{
    CSOLScenarioSdkScope scope;
    const auto access = scope.EntityAccess();
    if (!scope.Current() || !access || !access->Allowed()) return false;
    const auto runtime = CSOL_ScenarioRuntimeForAccess(access.get());
    if (!runtime || !runtime->session || runtime->Closing()) return false;
    const auto angles = m_pPlayer->pev->v_angle;
    const auto eye = m_pPlayer->GetGunPosition();
    if (!call.Current()) return false;
    Vector forward, right, up;
    UTIL_MakeVectorsPrivate(angles, forward, right, up);
    if (!call.Current()) return false;
    const Vector muzzle = eye + forward * 16.f + right * 8.f - up * 8.f;
    TraceResult hit{};
    UTIL_TraceLine(eye, muzzle, dont_ignore_monsters, m_pPlayer->edict(), &hit);
    if (!call.Current() || hit.fAllSolid || hit.fStartSolid) return false;
    blocked = hit.flFraction < 1.f;
    if (blocked && hit.pHit) contact = hit.pHit;
    Vector loft;
    UTIL_MakeVectorsPrivate(angles - Vector(30,0,0), loft, right, up);
    if (!call.Current()) return false;
    const auto velocity = loft * 300.f + forward * 800.f;
    auto* ed = CREATE_NAMED_ENTITY(MAKE_STRING(arm::SvdGrenadeClassname));
    if (!ed || FNullEnt(ed) || !scope.Current()) return false;
    auto* rocket = dynamic_cast<CScenarioSvdRocket*>(CBaseEntity::Instance(ed));
    if (!rocket || !call.Current()) { REMOVE_ENTITY(ed); return false; }
    launched = rocket;
    rocket->access = access;
    rocket->runtime = runtime;
    rocket->round = runtime->session->Map().RoundGeneration();
    rocket->life = m_pPlayer->m_iNumSpawns;
    rocket->owner = m_pPlayer;
    rocket->pev->owner = m_pPlayer->edict();
    rocket->pev->dmg = arm::SvdGrenadeDamage;
    rocket->launchPoint = rocket->pev->origin = hit.vecEndPos;
    rocket->pev->angles = Vector(-angles.x, angles.y, angles.z);
    rocket->pev->velocity = velocity;
    rocket->Spawn();
    if (!scope.Current() || launched.Get<CBaseEntity>() != rocket || (rocket->pev->flags & FL_KILLME)) return false;
    if (!call.Current() || !rocket->pev->modelindex || !rocket->pev->nextthink)
    {
        UTIL_Remove(rocket);
        return false;
    }
    return true;
}

void CScenarioArm::SecondaryAttack()
{
    const CSOLWeaponCall call(*this);
    if (!call.Current() || !m_pPlayer->IsAlive() || m_fInReload) return;
    const float now = UTIL_WeaponTimeBase();
    if (spec.id == arm::AK)
    {
        m_pPlayer->m_iFOV = m_pPlayer->m_iFOV == 90 ? 55 : 90;
        m_pPlayer->pev->fov = float(m_pPlayer->m_iFOV);
        m_flNextSecondaryAttack = now + .3f;
        return;
    }
    if (spec.id != arm::Svd || !m_pPlayer->m_bCanShoot || m_pPlayer->m_bIsDefusing ||
        !g_pGameRules || g_pGameRules->IsFreezePeriod() || !call.Current()) return;
    if (grenades <= 0)
    {
        m_flNextSecondaryAttack = now + arm::Empty(spec.id);
        PlayEmptySound();
        return;
    }
    EHANDLE launched, contact;
    bool blocked{};
    if (!Launch(call, launched, contact, blocked) || !call.Current()) return;
    if (!arm::ConsumeGrenade(grenades, true))
    {
        if (auto* rocket = launched.Get<CBaseEntity>()) UTIL_Remove(rocket);
        return;
    }
    if (auto* rocket = launched.Get<CScenarioSvdRocket>())
    {
        const CSOLAmmoEnchantShot shot(m_pPlayer, rocket->launchPoint, this, 0);
        if (!call.Current() || launched.Get<CScenarioSvdRocket>() != rocket) return;
        rocket->enchant = shot.Capture();
    }
    if (!call.Current()) return;
    m_flNextPrimaryAttack = m_flNextSecondaryAttack = now + arm::SvdGrenadeCycle;
    m_flTimeWeaponIdle = now + arm::FireIdle(spec.id);
    m_pPlayer->m_iWeaponVolume = 600;
    m_pPlayer->m_iWeaponFlash = 512;
    m_pPlayer->m_iExtraSoundTypes = 32;
    m_pPlayer->SetAnimation(PLAYER_ATTACK1);
    if (!call.Current()) return;
    const Vector punch = m_pPlayer->pev->punchangle;
    float zero[3]{};
    PLAYBACK_EVENT_FULL(FEV_NOTHOST, m_pPlayer->edict(), Events().secondary, 0, zero, zero,
        0, 0, int(punch.x * 100), int(punch.y * 100), grenades, FALSE);
    if (!call.Current()) return;
    EMIT_SOUND_DYN(m_pPlayer->edict(), CHAN_ITEM, arm::LauncherSound, .7f, .8f, 0, 100);
    if (blocked && call.Current(false))
        if (auto* rocket = launched.Get<CScenarioSvdRocket>()) rocket->Impact(contact.Get<CBaseEntity>());
}

bool CScenarioSvdRocket::Current(const EHANDLE& self, const CSOLScenarioSdkScope& scope) const
{
    if (!scope.Current() || self.Get<CBaseEntity>() != this || (pev->flags & FL_KILLME) ||
        !access || access != scope.EntityAccess() || !access->Allowed() ||
        !runtime || runtime->Closing() || !runtime->session ||
        runtime->session->Map().RoundGeneration() != round) return false;
    const auto* player = owner.Get<CBasePlayer>();
    return player && !player->has_disconnected && player->m_iNumSpawns == life &&
        !(player->pev->flags & (FL_DORMANT | FL_KILLME)) && player->m_iTeam == CT;
}
void CScenarioSvdRocket::Spawn()
{
    const EHANDLE self(this);
    CSOLScenarioSdkScope scope;
    if (!Current(self, scope)) { UTIL_Remove(this); return; }
    pev->movetype = MOVETYPE_BOUNCE;
    pev->solid = SOLID_BBOX;
    pev->gravity = .5f;
    SET_MODEL(edict(), arm::SvdGrenadeModel);
    if (!Current(self, scope)) return;
    UTIL_SetSize(pev, g_vecZero, g_vecZero);
    if (!Current(self, scope)) return;
    UTIL_SetOrigin(pev, pev->origin);
    if (!Current(self, scope)) return;
    SetTouch(&CScenarioSvdRocket::Impact);
    SetThink(&CScenarioSvdRocket::Ignite);
    pev->nextthink = float(double(gpGlobals->time) + .1);
}
void CScenarioSvdRocket::Ignite()
{
    const EHANDLE self(this);
    CSOLScenarioSdkScope scope;
    if (!Current(self, scope))
    {
        if (scope.Current() && self.Get<CBaseEntity>() == this) UTIL_Remove(this);
        return;
    }
    MESSAGE_BEGIN(MSG_BROADCAST, SVC_TEMPENTITY);
    WRITE_BYTE(TE_BEAMFOLLOW);
    WRITE_SHORT(entindex());
    WRITE_SHORT(trail);
    WRITE_BYTE(40);
    WRITE_BYTE(5);
    WRITE_BYTE(224);
    WRITE_BYTE(224);
    WRITE_BYTE(255);
    WRITE_BYTE(255);
    MESSAGE_END();
    if (!scope.Current() || self.Get<CBaseEntity>() != this) return;
    SetThink(&CScenarioSvdRocket::Follow);
    Follow();
}
void CScenarioSvdRocket::Follow()
{
    const EHANDLE self(this);
    CSOLScenarioSdkScope scope;
    if (!Current(self, scope) || !IsInWorld())
    {
        if (scope.Current() && self.Get<CBaseEntity>() == this) UTIL_Remove(this);
        return;
    }
    pev->nextthink = float(double(gpGlobals->time) + .1);
}
void CScenarioSvdRocket::Impact(CBaseEntity* other)
{
    if (exploded || (other && other == owner.Get<CBasePlayer>())) return;
    const EHANDLE self(this);
    CSOLScenarioSdkScope scope;
    const bool valid = Current(self, scope);
    if (valid)
    {
        exploded = true;
        SetTouch(nullptr);
        SetThink(nullptr);
        pev->solid = SOLID_NOT;
        pev->effects |= EF_NODRAW;
        const EHANDLE contact(other);
        const auto point = pev->origin;
        const auto direction = pev->velocity.Normalize();
        pev->velocity = g_vecZero;
        TraceResult tr{};
        UTIL_TraceLine(point - direction * 32.f, point + direction * 32.f, ignore_monsters, edict(), &tr);
        if (Current(self, scope))
        {
            const Vector center = tr.flFraction < 1.f && !tr.fStartSolid ?
                tr.vecEndPos + tr.vecPlaneNormal * (76.f * .6f) : point;
            const CSOLAmmoEnchantShot shot(owner.Get<CBasePlayer>(), launchPoint, enchant);
            if (auto* target = contact.Get<CBaseEntity>())
            {
                tr.vecEndPos = point;
                tr.pHit = target->edict();
                tr.flFraction = 0;
                shot.Trace(target, pev->dmg, direction, &tr);
            }
            else shot.Trace(CBaseEntity::Instance(tr.pHit), pev->dmg, direction, &tr);
            if (Current(self, scope)) Blast(center, self, scope);
        }
    }
    if (scope.Current() && self.Get<CBaseEntity>() == this && !(pev->flags & FL_KILLME)) UTIL_Remove(this);
}

void CScenarioSvdRocket::Blast(const Vector& center, const EHANDLE& self, const CSOLScenarioSdkScope& scope)
{
    const auto current = [&] { return Current(self, scope); };
    auto* shooter = owner.Get<CBasePlayer>();
    const float damage = pev->dmg;
    for (int layer = 0; layer < 2; ++layer)
    {
        Vector point = center;
        if (!layer) point.z += 20.f;
        else
        {
            point.x += RANDOM_FLOAT(-64,64);
            if (!current()) return;
            point.y += RANDOM_FLOAT(-64,64);
            if (!current()) return;
            point.z += RANDOM_FLOAT(30,35);
            if (!current()) return;
        }
        MESSAGE_BEGIN(MSG_PAS, SVC_TEMPENTITY, center);
        WRITE_BYTE(TE_EXPLOSION);
        WRITE_COORD(point.x);
        WRITE_COORD(point.y);
        WRITE_COORD(point.z);
        WRITE_SHORT(layer ? secondBlast : blast);
        WRITE_BYTE(layer ? 30 : 25);
        WRITE_BYTE(30);
        WRITE_BYTE(0);
        MESSAGE_END();
        if (!current()) return;
    }
    const bool water = UTIL_PointContents(center) == CONTENTS_WATER;
    if (!current()) return;
    const Vector source = center + Vector(0,0,1);
    edict_t* cursor{};
    while ((cursor = FIND_ENTITY_IN_SPHERE(cursor, source, arm::BlastRadius)) != nullptr && !FNullEnt(cursor))
    {
        if (!current()) return;
        auto* target = CBaseEntity::Instance(cursor);
        if (!target || target == this || target->pev->takedamage == DAMAGE_NO ||
            (target->pev->flags & FL_KILLME) || (water ? !target->pev->waterlevel : target->pev->waterlevel == 3)) continue;
        auto* player = dynamic_cast<CBasePlayer*>(target);
        if (player && player != shooter && player->m_iTeam == shooter->m_iTeam) continue;
        const EHANDLE handle(target);
        auto* monster = dynamic_cast<CCSOLScenarioMonster*>(target);
        auto* pool = monster ? monster->Pool() : nullptr;
        const auto generation = pool ? pool->Generation() : 0;
        const auto lease = pool ? pool->Lease(*monster) : 0;
        const auto slot = monster ? monster->Slot() : 0;
        const auto sameTarget = [&] {
            return handle.Get<CBaseEntity>() == target && !(target->pev->flags & FL_KILLME) &&
                (!monster || (pool && monster->Pool() == pool && pool->Generation() == generation &&
                    pool->At(slot) == monster && pool->Lease(*monster) == lease));
        };
        const auto spot = target->BodyTarget(source);
        if (!current()) return;
        if (!sameTarget()) continue;
        TraceResult hit{};
        UTIL_TraceLine(source, spot, dont_ignore_monsters, edict(), &hit);
        if (!current()) return;
        if (!sameTarget() || (hit.flFraction < 1.f && hit.pHit != cursor)) continue;
        const float amount = arm::BlastDamage(damage, (target->pev->origin - source).Length(), target == shooter);
        if (amount <= 0) continue;
        target->TakeDamage(pev, shooter->pev, amount, 0x01000000);
        if (!current()) return;
    }
    if (!current()) return;
    const auto sound = RANDOM_LONG(0, 2);
    if (current() && sound >= 0 && sound <= 2)
        EMIT_SOUND_DYN(edict(), CHAN_VOICE, Debris[sound], .55f, .8f, 0, 100);
}
