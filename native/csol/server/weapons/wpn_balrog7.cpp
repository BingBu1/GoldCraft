// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "../ammo_enchant_effects.h"
#include "ammo_registry.h"
#include "wpn_balrog7.h"
#include "weapons.h"
#include "weapon_slots.h"
#include "weapon_service.h"
#include "weapon_damage_mode.h"
#include "weapon_call_guard.h"
#include "balrog_ballistics.h"
#include "../../weapons/balrog7_state.hpp"
#include "balrog_source_state.h"
#include "../../weapons/balrog7_blast.hpp"
#include "primary_purchase.h"
#include "../scenario/core/scenario_runtime.h"
#include "../scenario/core/scenario_session.h"
#include "../scenario/core/scenario_messages.h"
#include "../../../include/goldcraft/inventory_restore.hpp"
#include <cstring>
#include <typeinfo>

namespace {
namespace bg = csol::balrog;
namespace gun = bg::gun7;
bool precached{};
constexpr const char* resources[]{
    "models/v_balrog7.mdl", "models/p_balrog7.mdl", "models/w_balrog7.mdl",
    "models/v_balrog7b.mdl", "models/p_balrog7b.mdl", "models/w_balrog7b.mdl",
    "models/rshell.mdl", "sprites/eexplo.spr", "sprites/balrogcritical.spr", "sprites/balrogcritical_blue.spr",
    "sound/weapons/balrog7-1.wav", "sound/weapons/balrog7-2.wav"
};
int ModeIndex()
{
    // MP10FF7D27: scenario modes take priority over the zombie family.
    const auto mode = CSOL_CurrentWeaponDamageMode(CSOL_ZombieMode() ?
        CSOLWeaponDamageMode::Zombie : CSOLWeaponDamageMode::Normal);
    return mode == CSOLWeaponDamageMode::Scenario ? 2 : mode == CSOLWeaponDamageMode::Zombie ? 1 : 0;
}
}

class CBalrog7 final : public CBasePlayerWeapon,
    public goldcraft::inventory::RestorableWeapon
{
public:
    int iItemSlot() override { return PRIMARY_WEAPON_SLOT; }
    BOOL UseDecrement() override { return TRUE; }
    BOOL CanDeploy() override { return CSOL_WeaponsReady() && CSOL_Balrog7Ready(); }
    float GetMaxSpeed() override { return m_pPlayer && m_pPlayer->pev->fov != bg::Balrog7Base.normalFov ? bg::Balrog7Base.maxSpeedZoom : gun::MaxSpeed; }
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
    Vector Blast(const Vector& source, const Vector& forward, float spread, const CSOLWeaponCall& call);
    bool m_deployed{};
    unsigned short m_event{};
    bg::Balrog7Charge m_charge;
    int m_explosion{};
};
LINK_ENTITY_TO_CLASS(weapon_balrog7, CBalrog7, CCSPlayerWeapon)
LINK_ENTITY_TO_CLASS(weapon_balrog7b, CBalrog7, CCSPlayerWeapon)

namespace {
const bg::gun7::Identity* IdentityFor(const CBasePlayerWeapon& weapon)
{
    if (typeid(weapon) != typeid(CBalrog7)) return nullptr;
    const auto* identity = bg::gun7::Find(weapon.m_iId);
    return identity && FClassnameIs(weapon.pev, identity->classname.data()) ? identity : nullptr;
}
const bg::gun7::Identity* IdentityForClassname(const char* name)
{
    return name ? bg::gun7::Find(name) : nullptr;
}
}

bool CSOL_IsBalrog7(const CBasePlayerWeapon& weapon)
{
    return IdentityFor(weapon) != nullptr;
}
bool CSOL_Balrog7DeploymentComplete(const CBasePlayerWeapon& weapon)
{
    return CSOL_IsBalrog7(weapon) && static_cast<const CBalrog7&>(weapon).DeploymentComplete();
}
int CSOL_Balrog7ItemId(const CBasePlayerWeapon& weapon)
{
    const auto* identity = IdentityFor(weapon);
    return identity ? identity->id : 0;
}
void CBalrog7::Precache()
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
    m_explosion = PRECACHE_MODEL("sprites/eexplo.spr");
    // MP11003F60 calls the base precache before replacing this model.
    // Spawn has not assigned the item ID yet; classname is already bound.
    if (FClassnameIs(pev, "weapon_balrog7b"))
        m_explosion = PRECACHE_MODEL("sprites/ef_hwater.spr");
}
void CBalrog7::Spawn()
{
    if (!CanDeploy()) { UTIL_Remove(this); return; }
    const auto* identity = IdentityForClassname(STRING(pev->classname));
    if (!identity) { UTIL_Remove(this); return; }
    Precache();
    m_iId = identity->id;
    SET_MODEL(edict(), IdentityForClassname(STRING(pev->classname))->worldModel.data());
    m_iDefaultAmmo = gun::Clip;
    m_flAccuracy = bg::Balrog7Base.balrog7Accuracy[0];
    m_iShotsFired = m_iWeaponState = 0;
    m_bDelayFire = true;
    FallInit();
    CBasePlayerWeapon::Spawn();
}
int CBalrog7::GetItemInfo(ItemInfo* info)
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
BOOL CBalrog7::Deploy()
{
    const CSOLWeaponCall call(*this);
    if (!call.Current() || !CSOL_BalrogPlayerConditions()) return FALSE;
    m_deployed = false;
    const auto* identity = IdentityFor(*this);
    if (!identity) return FALSE;
    m_iWeaponState = 0; const int nextThreshold = RANDOM_LONG(7, 11);
    if (!call.Current()) return FALSE;
    m_charge.Reset(nextThreshold);
    m_iShotsFired = 0; m_flAccuracy = bg::Balrog7Base.balrog7Accuracy[0]; m_bDelayFire = false;
    if (!DefaultDeploy(const_cast<char*>(identity->viewModel.data()), const_cast<char*>(identity->playerModel.data()),
        5, const_cast<char*>("m249"), UseDecrement()) || !call.Current()) return FALSE;
    m_pPlayer->m_flNextAttack = UTIL_WeaponTimeBase() + .75f;
    m_flTimeWeaponIdle = UTIL_WeaponTimeBase() + 1.5f;
    m_deployed = true;
    return TRUE;
}
Vector CBalrog7::Blast(const Vector& source, const Vector& forward, float spread, const CSOLWeaponCall& call)
{
    // MP114221F0: one spread trace, effect messages, then a local sphere
    // traversal without per-target visibility tests or team prefiltering.
    const auto seed = m_pPlayer->random_seed;
    const float x1 = UTIL_SharedRandomFloat(seed + 1, -.5f, .5f);
    const float x = UTIL_SharedRandomFloat(seed, -.5f, .5f) + x1;
    const float y1 = UTIL_SharedRandomFloat(seed + 3, -.5f, .5f);
    const float y = UTIL_SharedRandomFloat(seed + 2, -.5f, .5f) + y1;
    const Vector direction = forward + gpGlobals->v_right * (x * spread) + gpGlobals->v_up * (y * spread);
    TraceResult trace{};
    UTIL_TraceLine(source, source + direction * 8192.f, dont_ignore_monsters, m_pPlayer->edict(), &trace);
    const Vector center = trace.vecEndPos;
    if (!call.Current()) return center;
    const int mode = ModeIndex();
    const int damage = int(bg::Balrog7Base.explosionDamage[mode]);
    const float radius = bg::Balrog7Base.explosionRadius[mode];
    const CSOLAmmoEnchantShot enchantShot(m_pPlayer, source, this);
    enchantShot.Trace(trace.flFraction == 1 ? nullptr : CBaseEntity::Instance(trace.pHit), damage, direction, &trace);
    if (!call.Current()) return center;
    // HW37858860 selector0 is the native random explode3/4/5 path. Stock
    // TE3 ends at flags; the extra CSO zero is deliberately not sent.
    MESSAGE_BEGIN(MSG_PAS, SVC_TEMPENTITY, center);
    WRITE_BYTE(TE_EXPLOSION);
    WRITE_COORD(center.x); WRITE_COORD(center.y); WRITE_COORD(center.z);
    WRITE_SHORT(m_explosion); WRITE_BYTE(csol::balrog7_blast::Scale(radius));
    WRITE_BYTE(30); WRITE_BYTE(0);
    MESSAGE_END();
    if (!call.Current()) return center;
    CSOLScenarioSdkScope scope;
    auto runtime = scope.Scenario() ? CSOL_ScenarioRuntimeForAccess(scope.EntityAccess().get()) : nullptr;
    if (!runtime || !runtime->session || !scope.Current() || !call.Current()) return center;
    CCSOLScenarioMessages::TempEmit effect;
    effect.sprite = m_iId == gun::BId ? "sprites/balrogcritical_blue.spr" : "sprites/balrogcritical.spr";
    effect.count = 1; effect.interval = .01f; effect.life = .75f;
    effect.flags = 0x30; effect.byte8 = 0; effect.byte9 = 25; effect.byte10 = 5;
    effect.alpha = 230; effect.red = 255; effect.green = effect.blue = 210;
    effect.offset = {center.x + 0.f, center.y + 0.f, center.z + 24.f};
    effect.velocity = {0.f, 0.f, 30.f};
    effect.spread = 0; effect.size = 40; effect.gravity = 0; effect.fade = 3.5f; effect.growth = 3;
    effect.attached = false;
    runtime->session->Messages().SendTempEmit(effect);
    if (!call.Current()) return center;
    const int contents = UTIL_PointContents(center);
    if (!call.Current()) return center;
    CBaseEntity* target{};
    while ((target = UTIL_FindEntityInSphere(target, center, radius)) != nullptr)
    {
        if (!call.Current()) return center;
        const EHANDLE lifetime(target);
        if (!csol::balrog7_blast::AcceptTarget(target->pev->takedamage, target->pev->waterlevel,
            contents, target == m_pPlayer)) continue;
        const float amount = csol::balrog7_blast::Damage({center.x, center.y, center.z},
            {target->pev->origin.x, target->pev->origin.y, target->pev->origin.z}, damage, radius);
        if (amount != 0.f)
            target->TakeDamage(m_pPlayer->pev, m_pPlayer->pev, amount, DMG_EXPLOSION);
        // The original 32-byte descriptor is exactly the host's default
        // CSOLMonsterDeathContext. Damage services retain their real reward
        // and source-recording stages; no duplicate synthetic hit is added.
        if (!call.Current() || lifetime.Get<CBaseEntity>() != target) return center;
    }
    return center;
}
void CBalrog7::PrimaryAttack()
{
    const CSOLWeaponCall call(*this);
    if (!call.Current() || !m_pPlayer->IsAlive()) return;
    const auto conditions = CSOL_BalrogPlayerConditions();
    if (!conditions || !call.Current()) return;
    const auto primary = gun::Primary(bg::Balrog7Base, {m_flAccuracy, float(m_pPlayer->m_iFOV),
        m_pPlayer->pev->velocity.Length2D(), conditions->deadline, conditions->forceStand,
        (m_pPlayer->pev->flags & FL_ONGROUND) != 0, (m_pPlayer->pev->flags & FL_DUCKING) != 0});
    gun::State state{m_iShotsFired, m_flAccuracy, m_charge};
    const auto shot = state.BeginTrigger(m_iClip);
    m_iShotsFired = state.shots; m_flAccuracy = state.accuracy; m_bDelayFire = true;
    if (!shot.fire)
    {
        if (m_fFireOnEmpty) { PlayEmptySound(); if (call.Current()) m_flNextPrimaryAttack = UTIL_WeaponTimeBase() + .2f; }
        return;
    }
    --m_iClip;
    m_pPlayer->pev->effects |= EF_MUZZLEFLASH;
    m_pPlayer->SetAnimation(PLAYER_ATTACK1);
    if (!call.Current()) return;
    UTIL_MakeVectors(m_pPlayer->pev->v_angle + m_pPlayer->pev->punchangle);
    if (!call.Current()) return;
    m_pPlayer->m_iWeaponVolume = 600; m_pPlayer->m_iWeaponFlash = 512;
    const Vector source = m_pPlayer->GetGunPosition(), forward = gpGlobals->v_forward;
    const auto range = m_pPlayer->m_iFOV == int(bg::Balrog7Base.zoomFov) ?
        bg::Balrog7Base.zoomRangeModifier : bg::Balrog7Base.rangeModifier;
    const Vector direction = shot.explosion ? Blast(source, forward, 0.f, call) :
        CSOL_FireBalrogBullet(*m_pPlayer, source, forward, primary.spread, 8192.f, 3,
            int(bg::Balrog7Base.damage[ModeIndex()]), range, m_pPlayer->random_seed, bg::Bullet::MachineGun);
    if (!call.Current()) return;
    // MP11003686: ballistics uses THIS armed state. Threshold crossing
    // prepares the following shot; the event's two boolean arguments stay0.
    if (m_charge.ShotCompleted())
    {
        const int next = RANDOM_LONG(7, 11);
        if (!call.Current()) return;
        m_charge.threshold = next;
    }
    if (!call.Current()) return;
    float zero[3]{};
    PLAYBACK_EVENT_FULL(FEV_NOTHOST, m_pPlayer->edict(), m_event, 0, zero, zero,
        direction.x, direction.y, int(m_pPlayer->pev->punchangle.x * 100),
        int(m_pPlayer->pev->punchangle.y * 100), FALSE, FALSE);
    if (!call.Current()) return;
    m_flNextPrimaryAttack = m_flNextSecondaryAttack = UTIL_WeaponTimeBase() + primary.interval;
    if (!m_iClip && CSOL_AmmoCount(*m_pPlayer, m_iPrimaryAmmoType) <= 0)
        m_pPlayer->SetSuitUpdate("!HEV_AMO0", SUIT_SENTENCE, SUIT_REPEAT_OK);
    if (!call.Current()) return;
    m_flTimeWeaponIdle = UTIL_WeaponTimeBase() + 1.6f;
    const auto& kick = gun::Recoil(bg::Balrog7Base, (m_pPlayer->pev->flags & FL_ONGROUND) != 0,
        m_pPlayer->pev->velocity.Length2D(), m_pPlayer->pev->fov == bg::Balrog7Base.zoomFov,
        (m_pPlayer->pev->flags & FL_DUCKING) != 0);
    KickBack(kick[0], kick[1], kick[2], kick[3], kick[4], kick[5], int(kick[6]));
}
void CBalrog7::SecondaryAttack()
{
    const CSOLWeaponCall call(*this);
    if (!call.Current()) return;
    m_pPlayer->m_iFOV = int(m_pPlayer->m_iFOV == int(bg::Balrog7Base.normalFov) ?
        bg::Balrog7Base.zoomFov : bg::Balrog7Base.normalFov);
    m_pPlayer->pev->fov = float(m_pPlayer->m_iFOV);
    m_pPlayer->ResetMaxSpeed();
    if (!call.Current()) return;
    EMIT_SOUND_DYN(ENT(m_pPlayer->pev), CHAN_ITEM, "weapons/zoom.wav", .2f, 2.4f, 0, PITCH_NORM);
    if (call.Current()) m_flNextSecondaryAttack = UTIL_WeaponTimeBase() + .3f;
}
void CBalrog7::Reload()
{
    const CSOLWeaponCall call(*this);
    if (!call.Current() || !DefaultReload(gun::Clip, 4, bg::Balrog7Base.reloadTime) || !call.Current()) return;
    m_pPlayer->SetAnimation(PLAYER_RELOAD);
    if (!call.Current()) return;
    if (m_pPlayer->m_iFOV != int(bg::Balrog7Base.normalFov)) SecondaryAttack();
    if (!call.Current()) return;
    m_flAccuracy = bg::Balrog7Base.balrog7Accuracy[0]; m_iShotsFired = 0; m_bDelayFire = false;
    // MP10FFE580..10FFE5D9: only a successful reload clears the armed
    // shot and charge count, then replaces the inclusive 7..11 threshold.
    m_charge.Reset(0);
    const int nextThreshold = RANDOM_LONG(7, 11);
    if (call.Current()) m_charge.threshold = nextThreshold;
}
void CBalrog7::WeaponIdle()
{
    const CSOLWeaponCall call(*this);
    if (!call.Current()) return;
    const int nextThreshold = RANDOM_LONG(7, 11);
    if (!call.Current()) return;
    m_charge.Reset(nextThreshold);
    if (!call.Current()) return;
    ResetEmptySound();
    m_pPlayer->GetAutoaimVector(AUTOAIM_10DEGREES);
    if (!call.Current() || m_flTimeWeaponIdle > UTIL_WeaponTimeBase()) return;
    m_flTimeWeaponIdle = UTIL_WeaponTimeBase() + 20.f;
    SendWeaponAnim(0, UseDecrement());
}
int CBalrog7::Restore(CRestore& restore)
{
    if (!CBasePlayerWeapon::Restore(restore)) return 0;
    Precache(); m_deployed = false;
    return 1;
}
void CBalrog7::Pack(weapon_data_t& data) const
{
    data.fuser1 = m_flAccuracy;
    const auto count = bg::PackCount(m_iShotsFired);
    data.fuser2 = count.low; data.fuser3 = count.high;
    const auto accuracy = bg::PackAccuracy(m_flAccuracy);
    data.m_flPumpTime = accuracy.low; data.m_fNextAimBonus = accuracy.high;
    data.m_iWeaponState = (m_charge.armed ? 2 : 0) | (m_bDelayFire ? 4 : 0) | (m_iDirection ? 8 : 0);
    if (const auto conditions = CSOL_BalrogPlayerConditions()) data.iuser1 = bg::PackConditions(*conditions);
    data.m_fInZoom = (m_charge.threshold << 4) | m_charge.shots;
}
void CSOL_PackBalrog7Weapon(const CBasePlayerWeapon* weapon, weapon_data_t* data)
{
    if (weapon && data && CSOL_IsBalrog7(*weapon)) static_cast<const CBalrog7*>(weapon)->Pack(*data);
}
bool CBalrog7::SaveInventorySnapshot(goldcraft::inventory::Snapshot& snapshot) const noexcept
{
    const std::array<int, 6> state{m_iWeaponState, m_iDirection, m_deployed, m_charge.shots, m_charge.threshold, m_charge.armed};
    snapshot.kind = gun::Id; snapshot.bytes = sizeof(state);
    std::memcpy(snapshot.data.data(), state.data(), sizeof(state));
    return true;
}
bool CBalrog7::RestoreInventoryBinding(CBasePlayer& player) noexcept
{
    return m_pPlayer == &player && pev->owner == player.edict();
}
bool CBalrog7::RestoreInventorySnapshot(const goldcraft::inventory::Snapshot& snapshot) noexcept
{
    std::array<int, 6> state;
    if (snapshot.kind != gun::Id || snapshot.bytes != sizeof(state)) return false;
    std::memcpy(state.data(), snapshot.data.data(), sizeof(state));
    m_iWeaponState = int(state[0]); m_iDirection = int(state[1]); m_deployed = state[2] != 0;
    m_charge = {state[3], state[4], state[5] != 0};
    return true;
}
void CSOL_PrecacheBalrog7()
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
bool CSOL_Balrog7Ready() { return precached; }
bool CSOL_DeliverBalrog7(CBasePlayer& player, int id)
{
    const auto* identity = gun::Find(id);
    if (!identity) return false;
    const CSOLGunPurchaseAdapter adapter{id, PRIMARY_WEAPON_SLOT, identity->classname.data(),
        [](CBasePlayer&, int) noexcept { return CSOL_Balrog7Ready(); },
        [](const CBasePlayerWeapon& weapon, int expected) noexcept { return CSOL_Balrog7ItemId(weapon) == expected; },
        [](const CBasePlayerWeapon& weapon, int expected) noexcept { return CSOL_Balrog7ItemId(weapon) == expected && CSOL_Balrog7DeploymentComplete(weapon); }};
    return CSOL_DeliverAdaptedGun(player, adapter);
}
