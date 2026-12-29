// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "../ammo_enchant_weapon.h"
#include "ammo_registry.h"
#include "wpn_balrog3.h"
#include "weapons.h"
#include "weapon_slots.h"
#include "weapon_service.h"
#include "weapon_damage_mode.h"
#include "weapon_call_guard.h"
#include "balrog_ballistics.h"
#include "balrog_source_state.h"
#include "../../weapons/balrog3_resources.hpp"
#include "primary_purchase.h"
#include "../scenario/core/scenario_runtime.h"
#include "../scenario/core/scenario_session.h"
#include "../scenario/core/scenario_messages.h"
#include "../../../include/goldcraft/inventory_restore.hpp"
#include <cstring>
#include <typeinfo>

namespace {
namespace bg = csol::balrog;
namespace gun = bg::gun3;
bool precached{};
constexpr auto& resources = csol::Balrog3Resources;
int ModeIndex()
{
    // MP10FF7D27: scenario modes take priority over the zombie family.
    const auto mode = CSOL_CurrentWeaponDamageMode(CSOL_ZombieMode() ?
        CSOLWeaponDamageMode::Zombie : CSOLWeaponDamageMode::Normal);
    return mode == CSOLWeaponDamageMode::Scenario ? 2 : mode == CSOLWeaponDamageMode::Zombie ? 1 : 0;
}
}

class CBalrog3 final : public CBasePlayerWeapon,
    public goldcraft::inventory::RestorableWeapon
{
public:
    int iItemSlot() override { return PRIMARY_WEAPON_SLOT; }
    BOOL UseDecrement() override { return TRUE; }
    BOOL CanDeploy() override { return CSOL_WeaponsReady() && CSOL_Balrog3Ready(); }
    float GetMaxSpeed() override { return 250.f; }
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
    void BcsImpact(const Vector& source, const Vector& forward, const CSOLWeaponCall& call);
    bool m_deployed{};
    unsigned short m_event{};
};
LINK_ENTITY_TO_CLASS(weapon_balrog3, CBalrog3, CCSPlayerWeapon)
LINK_ENTITY_TO_CLASS(weapon_balrog3b, CBalrog3, CCSPlayerWeapon)

namespace {
const bg::gun3::Identity* IdentityFor(const CBasePlayerWeapon& weapon)
{
    if (typeid(weapon) != typeid(CBalrog3)) return nullptr;
    const auto* identity = bg::gun3::Find(weapon.m_iId);
    return identity && FClassnameIs(weapon.pev, identity->classname.data()) ? identity : nullptr;
}
const bg::gun3::Identity* IdentityForClassname(const char* name)
{
    return name ? bg::gun3::Find(name) : nullptr;
}
}

bool CSOL_IsBalrog3(const CBasePlayerWeapon& weapon)
{
    return IdentityFor(weapon) != nullptr;
}
bool CSOL_Balrog3DeploymentComplete(const CBasePlayerWeapon& weapon)
{
    return CSOL_IsBalrog3(weapon) && static_cast<const CBalrog3&>(weapon).DeploymentComplete();
}
int CSOL_Balrog3ItemId(const CBasePlayerWeapon& weapon)
{
    const auto* identity = IdentityFor(weapon);
    return identity ? identity->id : 0;
}
void CBalrog3::Precache()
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
void CBalrog3::Spawn()
{
    if (!CanDeploy()) { UTIL_Remove(this); return; }
    const auto* identity = IdentityForClassname(STRING(pev->classname));
    if (!identity) { UTIL_Remove(this); return; }
    Precache();
    m_iId = identity->id;
    SET_MODEL(edict(), IdentityForClassname(STRING(pev->classname))->worldModel.data());
    m_iDefaultAmmo = gun::Clip;
    m_flAccuracy = bg::Balrog3Base.accuracy;
    m_iShotsFired = m_iWeaponState = 0;
    m_bDelayFire = false;
    FallInit();
    CBasePlayerWeapon::Spawn();
}
int CBalrog3::GetItemInfo(ItemInfo* info)
{
    const auto* identity = IdentityForClassname(STRING(pev->classname));
    if (!identity) return 0;
    info->pszName = identity->classname.data();
    info->pszAmmo1 = "9mm"; info->iMaxAmmo1 = gun::Reserve;
    info->pszAmmo2 = nullptr; info->iMaxAmmo2 = -1;
    info->iMaxClip = gun::Clip;
    info->iSlot = 0; info->iPosition = 1;
    info->iId = m_iId = identity->id;
    info->iFlags = 0; info->iWeight = gun::Weight;
    return 1;
}
BOOL CBalrog3::Deploy()
{
    const CSOLWeaponCall call(*this);
    if (!call.Current()) return FALSE;
    m_deployed = false;
    const auto* identity = IdentityFor(*this);
    if (!identity) return FALSE;
    m_iWeaponState &= ~gun::BcsFlag;
    m_iShotsFired = 0; m_flAccuracy = bg::Balrog3Base.accuracy; m_bDelayFire = false;
    if (!DefaultDeploy(const_cast<char*>(identity->viewModel.data()), const_cast<char*>(identity->playerModel.data()),
        2, const_cast<char*>("mp5"), UseDecrement()) || !call.Current()) return FALSE;
    m_pPlayer->m_flNextAttack = UTIL_WeaponTimeBase() + .75f;
    m_flTimeWeaponIdle = UTIL_WeaponTimeBase() + 1.5f;
    m_deployed = true;
    return TRUE;
}
void CBalrog3::BcsImpact(const Vector& source, const Vector& forward, const CSOLWeaponCall& call)
{
    // MP10FF7DD7 traces the unspread direction, before the ordinary bullet.
    TraceResult trace{};
    UTIL_TraceLine(source, source + forward * 8192.f, dont_ignore_monsters, m_pPlayer->edict(), &trace);
    if (!call.Current() || trace.flFraction == 1.f) return;
    auto* target = CBaseEntity::Instance(trace.pHit);
    if (!target) return;
    const EHANDLE handle(target);
    const auto current = [&] {
        return call.Current() && handle.Get<CBaseEntity>() == target &&
            !(target->pev->flags & FL_KILLME);
    };
    // MP10FF7EB5 compares every entity's team before its type vcalls.
    // Host adaptation: player teams live in m_iTeam; monsters use pev.team.
    const auto* playerTarget = dynamic_cast<const CBasePlayer*>(target);
    const int team = playerTarget ? static_cast<int>(playerTarget->m_iTeam) : target->pev->team;
    const bool sameTeam = team == static_cast<int>(m_pPlayer->m_iTeam);
    // The original callback is HW SharedData vC4, not MP GameRules v120.
    // Native ReGameDLL exposes the same-team exception as IsFreeForAll().
    const auto* rules = dynamic_cast<const CHalfLifeMultiplay*>(g_pGameRules);
    const auto sameTeamRule = static_cast<std::uint8_t>(rules && rules->IsFreeForAll());
    if (sameTeam && sameTeamRule != 1) return;
    const int isPlayer = target->IsPlayer();
    if (!current()) return;
    const int classification = isPlayer ? 0 : target->Classify();
    if (!current() || !bg::Balrog3BcsTarget(sameTeam,sameTeamRule,isPlayer,classification)) return;
    CSOLScenarioSdkScope scope;
    auto runtime = scope.Scenario() ? CSOL_ScenarioRuntimeForAccess(scope.EntityAccess().get()) : nullptr;
    if (!runtime || !runtime->session || !scope.Current() || !call.Current()) return;
    CCSOLScenarioMessages::TempEmit effect;
    const auto emission = bg::Balrog3ImpactEmission(static_cast<std::uint16_t>(m_iId),
        {trace.vecEndPos.x,trace.vecEndPos.y,trace.vecEndPos.z});
    effect.sprite = emission.sprite.data();
    effect.count = 1; effect.interval = .01f; effect.life = .4f;
    effect.flags = 0x30; effect.byte8 = 0; effect.byte9 = 10; effect.byte10 = 5;
    effect.alpha = 230; effect.red = 255; effect.green = effect.blue = 210;
    effect.offset = {trace.vecEndPos.x, trace.vecEndPos.y, trace.vecEndPos.z + 24.f};
    effect.velocity = {0.f, 0.f, 30.f};
    effect.spread = 0; effect.size = 10; effect.gravity = 0; effect.fade = 5.5f; effect.growth = 3;
    effect.attached = false;
    runtime->session->Messages().SendTempEmit(effect);
}
void CBalrog3::PrimaryAttack()
{
    const CSOLWeaponCall call(*this);
    if (!call.Current() || !m_pPlayer->IsAlive()) return;
    const auto conditions = CSOL_BalrogPlayerConditions();
    if (!conditions || !call.Current()) return;
    const float spread = bg::Balrog3PrimarySpread(bg::Balrog3Base, (m_iWeaponState & gun::BcsFlag) != 0,
        m_flAccuracy, conditions->deadline, conditions->forceStand,
        (m_pPlayer->pev->flags & FL_ONGROUND) != 0);
    bg::Balrog3State state{m_iShotsFired, (m_iWeaponState & gun::BcsFlag) != 0};
    auto* stock = CSOL_AmmoSlot(*m_pPlayer, m_iPrimaryAmmoType);
    if (!stock) return;
    int& reserve = *stock;
    // BCS consumes reserve instead of clip. A pact allows entering BCS
    // at zero stock without minting real inventory or charging the clip.
    const bool freeReload = CSOL_FreeReload(*this);
    const auto shot = state.BeginTrigger(m_iClip, freeReload ? gun::Clip : reserve);
    m_iShotsFired = state.shots;
    m_iWeaponState = state.bcs ? gun::BcsFlag : 0;
    if (!shot.fire) return;
    m_bDelayFire = true; m_flAccuracy = shot.accuracy;
    if (!shot.bcs || !freeReload) state.Consume(m_iClip, reserve);
    // Host adaptation: refresh engine globals before using the original
    // global forward/right/up inputs; no stale vector from another callback.
    UTIL_MakeVectors(m_pPlayer->pev->v_angle + m_pPlayer->pev->punchangle);
    if (!call.Current()) return;
    const Vector source = m_pPlayer->GetGunPosition(), forward = gpGlobals->v_forward;
    if (shot.bcs) BcsImpact(source, forward, call);
    if (!call.Current()) return;
    const auto& values = shot.bcs ? bg::Balrog3Base.bcsDamage : bg::Balrog3Base.damage;
    const Vector direction = CSOL_FireBalrogBullet(*m_pPlayer, source, forward, spread, 8192.f, 1,
        int(values[ModeIndex()]), bg::Balrog3Base.rangeModifier, m_pPlayer->random_seed, bg::Bullet::Smg, shot.bcs ? 0 : 1);
    if (!call.Current()) return;
    m_pPlayer->pev->effects |= EF_MUZZLEFLASH;
    m_pPlayer->SetAnimation(PLAYER_ATTACK1);
    if (!call.Current()) return;
    float zero[3]{};
    // The source passes 0x100; GoldSrc transports bparams as booleans. Explicit
    // normalization preserves that state instead of truncating its low byte.
    PLAYBACK_EVENT_FULL(FEV_NOTHOST, m_pPlayer->edict(), m_event, 0, zero, zero,
        direction.x, direction.y, int(m_pPlayer->pev->punchangle.x * 100),
        int(m_pPlayer->pev->punchangle.y * 100), shot.bcs, FALSE);
    if (!call.Current()) return;
    m_pPlayer->m_iWeaponVolume = 600; m_pPlayer->m_iWeaponFlash = 128;
    m_flNextPrimaryAttack = m_flNextSecondaryAttack = UTIL_WeaponTimeBase() + shot.cycleTime;
    if (!m_iClip && reserve <= 0) m_pPlayer->SetSuitUpdate("!HEV_AMO0", SUIT_SENTENCE, SUIT_REPEAT_OK);
    if (!call.Current()) return;
    m_flTimeWeaponIdle = UTIL_WeaponTimeBase() + 2.f;
    const auto& kick = gun::Recoil((m_pPlayer->pev->flags & FL_ONGROUND) != 0,
        m_pPlayer->pev->velocity.Length2D() > 0, (m_pPlayer->pev->flags & FL_DUCKING) != 0);
    KickBack(kick[0], kick[1], kick[2], kick[3], kick[4], kick[5], int(kick[6]));
}
void CBalrog3::SecondaryAttack()
{
    const CSOLWeaponCall call(*this);
    if (!call.Current()) return;
    m_pPlayer->m_iFOV = m_pPlayer->m_iFOV == 90 ? int(bg::Balrog3Base.zoomFov) : 90;
    m_pPlayer->pev->fov = float(m_pPlayer->m_iFOV);
    m_pPlayer->ResetMaxSpeed();
    if (!call.Current()) return;
    // MP10FF4471..10FF449D: server sound, also heard by the owner.
    EMIT_SOUND_DYN(ENT(m_pPlayer->pev), CHAN_ITEM, "weapons/zoom.wav", .2f, 2.4f, 0, PITCH_NORM);
    if (call.Current()) m_flNextSecondaryAttack = UTIL_WeaponTimeBase() + .3f;
}
void CBalrog3::Reload()
{
    const CSOLWeaponCall call(*this);
    if (!call.Current() || !DefaultReload(gun::Clip, 1, bg::Balrog3Base.reloadTime) || !call.Current()) return;
    m_pPlayer->SetAnimation(PLAYER_RELOAD);
    if (!call.Current()) return;
    if (m_pPlayer->m_iFOV != 90) SecondaryAttack();
    if (!call.Current()) return;
    m_flAccuracy = bg::Balrog3Base.accuracy; m_iShotsFired = 0;
}
void CBalrog3::WeaponIdle()
{
    const CSOLWeaponCall call(*this);
    if (!call.Current()) return;
    m_iShotsFired = 0;
    ResetEmptySound();
    m_pPlayer->GetAutoaimVector(AUTOAIM_10DEGREES);
    if (!call.Current() || m_flTimeWeaponIdle > UTIL_WeaponTimeBase()) return;
    m_flTimeWeaponIdle = UTIL_WeaponTimeBase() + 25.f;
    SendWeaponAnim(0, UseDecrement());
}
int CBalrog3::Restore(CRestore& restore)
{
    if (!CBasePlayerWeapon::Restore(restore)) return 0;
    Precache(); m_deployed = false;
    return 1;
}
void CBalrog3::Pack(weapon_data_t& data) const
{
    data.fuser1 = m_flAccuracy;
    if (const auto conditions = CSOL_BalrogPlayerConditions()) data.iuser1 = bg::PackConditions(*conditions);
    const auto count = bg::PackCount(m_iShotsFired);
    data.fuser2 = count.low; data.fuser3 = count.high;
    const auto accuracy = bg::PackAccuracy(m_flAccuracy);
    data.m_flPumpTime = accuracy.low; data.m_fNextAimBonus = accuracy.high;
    data.m_iWeaponState = ((m_iWeaponState & gun::BcsFlag) ? 1 : 0) | (m_bDelayFire ? 2 : 0) | (m_iDirection ? 4 : 0);
}
void CSOL_PackBalrog3Weapon(const CBasePlayerWeapon* weapon, weapon_data_t* data)
{
    if (weapon && data && CSOL_IsBalrog3(*weapon)) static_cast<const CBalrog3*>(weapon)->Pack(*data);
}
bool CBalrog3::SaveInventorySnapshot(goldcraft::inventory::Snapshot& snapshot) const noexcept
{
    const std::array<int, 3> state{m_iWeaponState, m_iDirection, m_deployed};
    snapshot.kind = gun::Id; snapshot.bytes = sizeof(state);
    std::memcpy(snapshot.data.data(), state.data(), sizeof(state));
    return true;
}
bool CBalrog3::RestoreInventoryBinding(CBasePlayer& player) noexcept
{
    return m_pPlayer == &player && pev->owner == player.edict();
}
bool CBalrog3::RestoreInventorySnapshot(const goldcraft::inventory::Snapshot& snapshot) noexcept
{
    std::array<int, 3> state;
    if (snapshot.kind != gun::Id || snapshot.bytes != sizeof(state)) return false;
    std::memcpy(state.data(), snapshot.data.data(), sizeof(state));
    m_iWeaponState = state[0]; m_iDirection = state[1]; m_deployed = state[2] != 0;
    return true;
}
void CSOL_PrecacheBalrog3()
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
bool CSOL_Balrog3Ready() { return precached; }
bool CSOL_DeliverBalrog3(CBasePlayer& player)
{
    const CSOLGunPurchaseAdapter adapter{gun::Id, PRIMARY_WEAPON_SLOT, gun::Classname,
        [](CBasePlayer&, int) noexcept { return CSOL_Balrog3Ready(); },
        [](const CBasePlayerWeapon& weapon, int) noexcept { return CSOL_IsBalrog3(weapon); },
        [](const CBasePlayerWeapon& weapon, int) noexcept { return CSOL_Balrog3DeploymentComplete(weapon); }};
    return CSOL_DeliverAdaptedGun(player, adapter);
}
