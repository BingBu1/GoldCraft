// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "ammo_registry.h"
#include "wpn_balrog5.h"
#include "weapons.h"
#include "weapon_slots.h"
#include "weapon_service.h"
#include "weapon_damage_mode.h"
#include "weapon_call_guard.h"
#include "balrog_ballistics.h"
#include "../../weapons/balrog5_state.hpp"
#include "balrog_source_state.h"
#include "primary_purchase.h"
#include "../scenario/core/scenario_runtime.h"
#include "../scenario/core/scenario_session.h"
#include "../scenario/core/scenario_messages.h"
#include "../../../include/goldcraft/inventory_restore.hpp"
#include <cstring>
#include <typeinfo>

namespace {
namespace bg = csol::balrog;
namespace gun = bg::gun5;
bool precached{};
constexpr const char* resources[]{
    "models/v_balrog5.mdl", "models/p_balrog5.mdl", "models/w_balrog5.mdl",
    "models/v_balrog5b.mdl", "models/p_balrog5b.mdl", "models/w_balrog5b.mdl",
    "models/rshell.mdl", "sprites/balrog5stack.spr", "sprites/balrog5stack_blue.spr",
    "sound/weapons/balrog5-1.wav", "sound/weapons/balrog5-2.wav", "sound/weapons/balrog5-3.wav"
};
int ModeIndex()
{
    // MP10FF7D27: scenario modes take priority over the zombie family.
    const auto mode = CSOL_CurrentWeaponDamageMode(CSOL_ZombieMode() ?
        CSOLWeaponDamageMode::Zombie : CSOLWeaponDamageMode::Normal);
    return mode == CSOLWeaponDamageMode::Scenario ? 2 : mode == CSOLWeaponDamageMode::Zombie ? 1 : 0;
}
}

class CBalrog5 final : public CBasePlayerWeapon,
    public goldcraft::inventory::RestorableWeapon
{
public:
    int iItemSlot() override { return PRIMARY_WEAPON_SLOT; }
    BOOL UseDecrement() override { return TRUE; }
    BOOL CanDeploy() override { return CSOL_WeaponsReady() && CSOL_Balrog5Ready(); }
    float GetMaxSpeed() override { return m_pPlayer && m_pPlayer->m_iFOV != int(bg::Balrog5Base.normalFov) ? bg::Balrog5Base.maxSpeedZoom : gun::MaxSpeed; }
    void Spawn() override;
    void Precache() override;
    int GetItemInfo(ItemInfo* info) override;
    BOOL Deploy() override;
    void Holster(int skiplocal = 0) override { m_deployed = false; CBasePlayerWeapon::Holster(skiplocal); }
    void PrimaryAttack() override;
    void SecondaryAttack() override;
    void Reload() override;
    void WeaponIdle() override;
    int Restore(CRestore& restore) override;
    bool DeploymentComplete() const { return m_deployed; }
    void Pack(weapon_data_t& data) const;
    bool SaveInventorySnapshot(goldcraft::inventory::Snapshot&) const noexcept override;
    bool RestoreInventoryBinding(CBasePlayer&) noexcept override;
    bool RestoreInventorySnapshot(const goldcraft::inventory::Snapshot&) noexcept override;
private:
    bool UpdateStack(const Vector& source, const Vector& forward, const CSOLWeaponCall& call);
    bool m_deployed{};
    unsigned short m_event{};
    bg::Balrog5Stack m_stack;
};
LINK_ENTITY_TO_CLASS(weapon_balrog5, CBalrog5, CCSPlayerWeapon)
LINK_ENTITY_TO_CLASS(weapon_balrog5b, CBalrog5, CCSPlayerWeapon)

namespace {
const bg::gun5::Identity* IdentityFor(const CBasePlayerWeapon& weapon)
{
    if (typeid(weapon) != typeid(CBalrog5)) return nullptr;
    const auto* identity = bg::gun5::Find(weapon.m_iId);
    return identity && FClassnameIs(weapon.pev, identity->classname.data()) ? identity : nullptr;
}
const bg::gun5::Identity* IdentityForClassname(const char* name)
{
    return name ? bg::gun5::Find(name) : nullptr;
}
}

bool CSOL_IsBalrog5(const CBasePlayerWeapon& weapon)
{
    return IdentityFor(weapon) != nullptr;
}
bool CSOL_Balrog5DeploymentComplete(const CBasePlayerWeapon& weapon)
{
    return CSOL_IsBalrog5(weapon) && static_cast<const CBalrog5&>(weapon).DeploymentComplete();
}
int CSOL_Balrog5ItemId(const CBasePlayerWeapon& weapon)
{
    const auto* identity = IdentityFor(weapon);
    return identity ? identity->id : 0;
}
void CBalrog5::Precache()
{
    for (const char* path : resources)
    {
        const std::string_view resource(path);
        if (resource.starts_with("sound/")) PRECACHE_SOUND(const_cast<char*>(path + 6));
        else if (resource.ends_with(".sc") || resource.ends_with(".txt")) PRECACHE_GENERIC(const_cast<char*>(path));
        else PRECACHE_MODEL(const_cast<char*>(path));
    }
    // Host cold preparation for the original shared zoom sound.
    PRECACHE_SOUND("weapons/zoom.wav");
    m_event = PRECACHE_EVENT(1, gun::Event);
}
void CBalrog5::Spawn()
{
    if (!CanDeploy()) { UTIL_Remove(this); return; }
    const auto* identity = IdentityForClassname(STRING(pev->classname));
    if (!identity) { UTIL_Remove(this); return; }
    Precache();
    m_iId = identity->id;
    SET_MODEL(edict(), IdentityForClassname(STRING(pev->classname))->worldModel.data());
    m_iDefaultAmmo = gun::Clip;
    m_flAccuracy = bg::Balrog5Base.stackAccuracy[0];
    m_iShotsFired = m_iWeaponState = 0;
    m_bDelayFire = true;
    FallInit();
    CBasePlayerWeapon::Spawn();
}
int CBalrog5::GetItemInfo(ItemInfo* info)
{
    const auto* identity = IdentityForClassname(STRING(pev->classname));
    if (!identity) return 0;
    info->pszName = identity->classname.data();
    info->pszAmmo1 = gun::Ammo; info->iMaxAmmo1 = gun::Reserve;
    info->pszAmmo2 = nullptr; info->iMaxAmmo2 = -1;
    info->iMaxClip = gun::Clip;
    info->iSlot = 0; info->iPosition = 1;
    info->iId = m_iId = identity->id;
    info->iFlags = 0; info->iWeight = gun::Weight;
    return 1;
}
BOOL CBalrog5::Deploy()
{
    const CSOLWeaponCall call(*this);
    if (!call.Current() || !CSOL_BalrogPlayerConditions()) return FALSE;
    m_deployed = false;
    const auto* identity = IdentityFor(*this);
    if (!identity) return FALSE;
    m_iWeaponState = 0; m_stack = {};
    m_iShotsFired = 0; m_flAccuracy = bg::Balrog5Base.stackAccuracy[0]; m_bDelayFire = false;
    if (!DefaultDeploy(const_cast<char*>(identity->viewModel.data()), const_cast<char*>(identity->playerModel.data()),
        5, const_cast<char*>("carbine"), UseDecrement()) || !call.Current()) return FALSE;
    m_pPlayer->m_flNextAttack = UTIL_WeaponTimeBase() + .75f;
    m_flTimeWeaponIdle = UTIL_WeaponTimeBase() + 1.5f;
    m_deployed = true;
    return TRUE;
}
bool CBalrog5::UpdateStack(const Vector& source, const Vector& forward, const CSOLWeaponCall& call)
{
    // MP10FFD1A0..10FFD383: unspread direct trace, no team/alive gate.
    TraceResult trace{};
    UTIL_TraceLine(source, source + forward * 8192.f, dont_ignore_monsters, m_pPlayer->edict(), &trace);
    if (!call.Current() || trace.flFraction == 1.f) return false;
    auto* target = CBaseEntity::Instance(trace.pHit);
    if (!target) return false;
    const EHANDLE handle(target);
    const int player = target->IsPlayer();
    if (!call.Current() || handle.Get<CBaseEntity>() != target) return false;
    const int category = player ? 0 : target->Classify();
    if (!call.Current() || handle.Get<CBaseEntity>() != target || !gun::StackTarget(player, category)) return false;
    const int index = target->entindex();
    if (!call.Current() || handle.Get<CBaseEntity>() != target) return false;
    const auto token = (std::uint64_t(std::uint32_t(target->edict()->serialnumber)) << 32) |
        std::uint32_t(index);
    if (!m_stack.Hit(token)) return false;
    CSOLScenarioSdkScope scope;
    auto runtime = scope.Scenario() ? CSOL_ScenarioRuntimeForAccess(scope.EntityAccess().get()) : nullptr;
    if (!runtime || !runtime->session || !scope.Current() || !call.Current()) return false;
    CCSOLScenarioMessages::TempEmit effect;
    effect.sprite = m_iId == gun::BId ? "sprites/balrog5stack_blue.spr" : "sprites/balrog5stack.spr";
    effect.count = 1; effect.interval = .01f; effect.life = .4f;
    effect.flags = 0x30; effect.byte8 = 0; effect.byte9 = 10; effect.byte10 = 5;
    effect.alpha = 230; effect.red = 255; effect.green = effect.blue = 210;
    effect.offset = {trace.vecEndPos.x + 0.f, trace.vecEndPos.y + 0.f, trace.vecEndPos.z + 24.f};
    effect.velocity = {0.f, 0.f, 30.f};
    effect.spread = 0; effect.size = 28; effect.gravity = 0; effect.fade = 5.5f; effect.growth = 3;
    effect.attached = false;
    runtime->session->Messages().SendTempEmit(effect);
    return call.Current();
}
void CBalrog5::PrimaryAttack()
{
    const CSOLWeaponCall call(*this);
    if (!call.Current() || !m_pPlayer->IsAlive()) return;
    const auto conditions = CSOL_BalrogPlayerConditions();
    if (!conditions || !call.Current()) return;
    const auto primary = gun::Primary(bg::Balrog5Base, {m_flAccuracy, float(m_pPlayer->m_iFOV),
        m_pPlayer->pev->velocity.Length2D(), conditions->deadline, conditions->forceStand,
        (m_pPlayer->pev->flags & FL_ONGROUND) != 0, (m_pPlayer->pev->flags & FL_DUCKING) != 0});
    gun::State state; state.shots = m_iShotsFired; state.accuracy = m_flAccuracy;
    const bool fire = state.BeginTrigger(m_iClip);
    m_iShotsFired = state.shots; m_flAccuracy = state.accuracy; m_bDelayFire = true;
    if (!fire)
    {
        if (m_fFireOnEmpty) { PlayEmptySound(); if (call.Current()) m_flNextPrimaryAttack = UTIL_WeaponTimeBase() + .2f; }
        return;
    }
    --m_iClip;
    m_pPlayer->SetAnimation(PLAYER_ATTACK1);
    if (!call.Current()) return;
    UTIL_MakeVectors(m_pPlayer->pev->v_angle + m_pPlayer->pev->punchangle);
    if (!call.Current()) return;
    m_pPlayer->m_iWeaponVolume = 600; m_pPlayer->m_iWeaponFlash = 512;
    const Vector source = m_pPlayer->GetGunPosition(), forward = gpGlobals->v_forward;
    m_iWeaponState &= ~2;
    const bool critical = UpdateStack(source, forward, call);
    if (!call.Current()) return;
    if (critical) m_iWeaponState |= 2;
    const auto mode = ModeIndex();
    const float damage = bg::Balrog5Base.damage[mode] +
        bg::Balrog5Base.extraDamage[mode][std::min<std::size_t>(m_stack.level, 6)];
    const Vector direction = CSOL_FireBalrogBullet(*m_pPlayer, source, forward, primary.spread,
        8192.f, 2, int(damage), bg::Balrog5Base.rangeModifier, m_pPlayer->random_seed, bg::Bullet::Rifle);
    if (!call.Current()) return;
    m_pPlayer->pev->effects |= EF_MUZZLEFLASH;
    float zero[3]{};
    PLAYBACK_EVENT_FULL(FEV_NOTHOST, m_pPlayer->edict(), m_event, 0, zero, zero,
        direction.x, direction.y, int(m_pPlayer->pev->punchangle.x * 100),
        int(m_pPlayer->pev->punchangle.y * 100), critical, FALSE);
    if (!call.Current()) return;
    m_flNextPrimaryAttack = m_flNextSecondaryAttack = UTIL_WeaponTimeBase() + primary.interval;
    if (!m_iClip && CSOL_AmmoCount(*m_pPlayer, m_iPrimaryAmmoType) <= 0)
        m_pPlayer->SetSuitUpdate("!HEV_AMO0", SUIT_SENTENCE, SUIT_REPEAT_OK);
    if (!call.Current()) return;
    m_flTimeWeaponIdle = UTIL_WeaponTimeBase() + 1.5f;
    const auto& kick = gun::Recoil((m_pPlayer->pev->flags & FL_ONGROUND) != 0,
        m_pPlayer->pev->velocity.Length2D(), m_pPlayer->pev->fov == bg::Balrog5Base.zoomFov,
        (m_pPlayer->pev->flags & FL_DUCKING) != 0);
    KickBack(kick[0], kick[1], kick[2], kick[3], kick[4], kick[5], int(kick[6]));
}
void CBalrog5::SecondaryAttack()
{
    const CSOLWeaponCall call(*this);
    if (!call.Current()) return;
    const bool zoom = m_pPlayer->m_iFOV == int(bg::Balrog5Base.normalFov);
    m_pPlayer->m_iFOV = int(zoom ? bg::Balrog5Base.zoomFov : bg::Balrog5Base.normalFov);
    m_pPlayer->pev->fov = float(m_pPlayer->m_iFOV);
    if (zoom)
    {
        m_flTimeWeaponIdle = UTIL_WeaponTimeBase() + 9.4f;
        SendWeaponAnim(0, UseDecrement());
        if (!call.Current()) return;
    }
    m_pPlayer->ResetMaxSpeed();
    if (!call.Current()) return;
    // MP10FF9112..10FF9166: rate .3 follows the sound; entering zoom
    // separately writes its 9.4 idle clock and animation0.
    EMIT_SOUND_DYN(ENT(m_pPlayer->pev), CHAN_ITEM, "weapons/zoom.wav", .2f, 2.4f, 0, PITCH_NORM);
    if (call.Current()) m_flNextSecondaryAttack = UTIL_WeaponTimeBase() + .3f;
}
void CBalrog5::Reload()
{
    const CSOLWeaponCall call(*this);
    if (!call.Current() || !DefaultReload(gun::Clip, 4, bg::Balrog5Base.reloadTime) || !call.Current()) return;
    if (m_pPlayer->m_iFOV != int(bg::Balrog5Base.normalFov)) SecondaryAttack();
    if (!call.Current()) return;
    m_pPlayer->SetAnimation(PLAYER_RELOAD);
    if (!call.Current()) return;
    m_flAccuracy = bg::Balrog5Base.stackAccuracy[0]; m_iShotsFired = 0; m_bDelayFire = false;
}
void CBalrog5::WeaponIdle()
{
    const CSOLWeaponCall call(*this);
    if (!call.Current()) return;
    ResetEmptySound();
    m_pPlayer->GetAutoaimVector(AUTOAIM_10DEGREES);
    if (!call.Current() || m_flTimeWeaponIdle > UTIL_WeaponTimeBase()) return;
    m_flTimeWeaponIdle = UTIL_WeaponTimeBase() +
        (m_pPlayer->m_iFOV == int(bg::Balrog5Base.normalFov) ? 14.6f : 9.4f);
    SendWeaponAnim(0, UseDecrement());
}
int CBalrog5::Restore(CRestore& restore)
{
    if (!CBasePlayerWeapon::Restore(restore)) return 0;
    Precache(); m_deployed = false;
    return 1;
}
void CBalrog5::Pack(weapon_data_t& data) const
{
    data.fuser1 = m_flAccuracy;
    const auto count = bg::PackCount(m_iShotsFired);
    data.fuser2 = count.low; data.fuser3 = count.high;
    const auto accuracy = bg::PackAccuracy(m_flAccuracy);
    data.m_flPumpTime = accuracy.low; data.m_fNextAimBonus = accuracy.high;
    data.m_iWeaponState = (m_iWeaponState & 2) | (m_bDelayFire ? 4 : 0) | (m_iDirection ? 8 : 0);
    if (const auto conditions = CSOL_BalrogPlayerConditions()) data.iuser1 = bg::PackConditions(*conditions);
    data.m_fInZoom = int(m_stack.level);
}
void CSOL_PackBalrog5Weapon(const CBasePlayerWeapon* weapon, weapon_data_t* data)
{
    if (weapon && data && CSOL_IsBalrog5(*weapon)) static_cast<const CBalrog5*>(weapon)->Pack(*data);
}
bool CBalrog5::SaveInventorySnapshot(goldcraft::inventory::Snapshot& snapshot) const noexcept
{
    const std::array<std::uint64_t, 6> state{std::uint32_t(m_iWeaponState), std::uint32_t(m_iDirection), m_deployed, m_stack.target, m_stack.hits, m_stack.level};
    snapshot.kind = gun::Id; snapshot.bytes = sizeof(state);
    std::memcpy(snapshot.data.data(), state.data(), sizeof(state));
    return true;
}
bool CBalrog5::RestoreInventoryBinding(CBasePlayer& player) noexcept
{
    return m_pPlayer == &player && pev->owner == player.edict();
}
bool CBalrog5::RestoreInventorySnapshot(const goldcraft::inventory::Snapshot& snapshot) noexcept
{
    std::array<std::uint64_t, 6> state;
    if (snapshot.kind != gun::Id || snapshot.bytes != sizeof(state)) return false;
    std::memcpy(state.data(), snapshot.data.data(), sizeof(state));
    m_iWeaponState = int(state[0]); m_iDirection = int(state[1]); m_deployed = state[2] != 0;
    m_stack = {state[3], std::uint16_t(state[4]), std::uint16_t(state[5])};
    return true;
}
void CSOL_PrecacheBalrog5()
{
    precached = false;
    for (const auto& identity : gun::Identities)
    {
        UTIL_PrecacheOtherWeapon(identity.classname.data());
        const auto* info = CSOL_ItemInfo(identity.id);
        if (!info || !info->pszName || Q_strcmp(info->pszName, identity.classname.data())) return;
    }
    precached = true;
}
bool CSOL_Balrog5Ready() { return precached; }
bool CSOL_DeliverBalrog5(CBasePlayer& player, int id)
{
    const auto* identity = gun::Find(id);
    if (!identity) return false;
    const CSOLGunPurchaseAdapter adapter{id, PRIMARY_WEAPON_SLOT, identity->classname.data(),
        [](CBasePlayer&, int) noexcept { return CSOL_Balrog5Ready(); },
        [](const CBasePlayerWeapon& weapon, int expected) noexcept { return CSOL_Balrog5ItemId(weapon) == expected; },
        [](const CBasePlayerWeapon& weapon, int expected) noexcept { return CSOL_Balrog5ItemId(weapon) == expected && CSOL_Balrog5DeploymentComplete(weapon); }};
    return CSOL_DeliverAdaptedGun(player, adapter);
}
