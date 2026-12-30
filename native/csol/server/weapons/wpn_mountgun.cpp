// SPDX-License-Identifier: GPL-3.0-or-later
// weapon_mountgun (MP 39f962f3: factory 1114CD60, size 544, vtable 119453E4).
// Overrides relative to the CSO base 118310F0: Spawn 1114CB70, Precache
// 1114C8D0, Deploy 1114B8E0, Holster 1114B970, PrimaryAttack 1114C910,
// WeaponIdle 1114CBF0, data bind 1114BAE0; Fire 1114C5A0 is private.
// ItemInfo comes from HW record 37A7EB4F through the base 10A921F0.
#include "precompiled.h"
#include "ammo_registry.h"
#include "wpn_mountgun.h"
#include "weapons.h"
#include "weapon_slots.h"
#include "skull_ballistics.h"
#include "../../weapons/mountgun.hpp"

#include <cstring>
#include <typeinfo>

namespace mg = csol::mountgun;

void CSOL_SendMountgunDismount(CBasePlayer& player); // scenario_season2_entities.cpp

namespace
{
bool precached{};
// Diagnostics only (csol_mountgun_info); no behavior depends on them.
struct Counters
{
    unsigned mounts{}, holsters{}, dismountCommands{}, dismountReleased{}, dismountKept{}, seatChecks{};
    int lastActiveBefore{}, lastActiveAfter{}, lastLastItem{};
} counters;
int ItemId(const CBasePlayerItem* item) { return item ? item->m_iId : 0; }
void Info()
{
    // ServerPrint reaches RCON; ALERT(at_console) needs developer mode.
    char text[256];
    Q_snprintf(text, sizeof(text), "mountgun ready=%d mounts=%u holsters=%u dismount=%u released=%u kept=%u seatChecks=%u "
        "lastActiveBefore=%d lastLastItem=%d lastActiveAfter=%d\n", precached ? 1 : 0, counters.mounts,
        counters.holsters, counters.dismountCommands, counters.dismountReleased, counters.dismountKept,
        counters.seatChecks, counters.lastActiveBefore, counters.lastLastItem, counters.lastActiveAfter);
    SERVER_PRINT(text);
}
}

class CMountgun : public CBasePlayerWeapon
{
public:
    int iItemSlot() override { return PRIMARY_WEAPON_SLOT; }
    // HW +56 through base 10A924A0.
    float GetMaxSpeed() override { return mg::MaxSpeed; }
    // Base 1061CE20 returns 1.
    BOOL UseDecrement() override { return TRUE; }
    // Host adaptation: the seat-bound gun is removed by Holster and must not
    // be packed into a death weaponbox or a "drop" before that happens.
    BOOL CanDrop() override { return FALSE; }
    BOOL CanDeploy() override { return CSOL_WeaponsReady() && CSOL_MountgunReady(); }
    void Spawn() override;
    void Precache() override;
    int GetItemInfo(ItemInfo* info) override;
    BOOL Deploy() override;
    void Holster(int skiplocal = 0) override;
    void PrimaryAttack() override;
    void SecondaryAttack() override {}
    void Reload() override {}
    void WeaponIdle() override;
    void AttachSeat(CBaseEntity& seat) { m_seat = EHANDLE(&seat); }
private:
    void CheckSeat();
    void Fire(float spread, float cycle);
    EHANDLE m_seat; // player +0x302C in the original
    unsigned short m_fireEvent{};
};
LINK_ENTITY_TO_CLASS(weapon_mountgun, CMountgun, CCSPlayerWeapon)

bool CSOL_MountgunEmptyMonsterKillCallbacks(const CBasePlayerWeapon& weapon)
{
    // 119453E4 +138 107DCA50, +1E4/+1E8 10611B90 (ret 8), +230 105FFBE0
    // (xor al,al): identical to CK3 11929A34.
    return typeid(weapon) == typeid(CMountgun) && weapon.m_iId == mg::Id &&
        FClassnameIs(weapon.pev, mg::Classname);
}

void CSOL_PackMountgunWeapon(const CBasePlayerWeapon* weapon, weapon_data_t* data)
{
    if (!weapon || !data || !CSOL_MountgunEmptyMonsterKillCallbacks(*weapon)) return;
    data->fuser1 = weapon->m_flAccuracy;
    // The stock ItemPostFrame shot decay deadline, as a countdown (as K3).
    data->fuser2 = Q_max(-0.001f, weapon->m_flDecreaseShotsFired - gpGlobals->time);
    data->iuser1 = weapon->m_iShotsFired;
    data->iuser3 = weapon->m_bDelayFire ? 1 : 0;
}

void CMountgun::Precache()
{
    // 1114C8D0.
    PRECACHE_SOUND(const_cast<char*>(mg::FireSound));
    m_iShellId = PRECACHE_MODEL(const_cast<char*>(mg::ServerShellModel));
    m_fireEvent = PRECACHE_EVENT(1, const_cast<char*>(mg::Event));
    // Host adaptation: the CSO client ships these; GoldSrc clients download
    // them only from server precaches (v/p/w from the HW record, the client
    // event's shell, and the stock weapon HUD list and sprites).
    PRECACHE_MODEL(const_cast<char*>(mg::ViewModel));
    PRECACHE_MODEL(const_cast<char*>(mg::PlayerModel));
    PRECACHE_MODEL(const_cast<char*>(mg::WorldModel));
    PRECACHE_MODEL(const_cast<char*>(mg::ClientShellModel));
    PRECACHE_MODEL("sprites/640hud72.spr");
    // The CSO 640hud7 is installed as csol/640hud7_v2 (stock CS keeps its own).
    PRECACHE_MODEL("sprites/csol/640hud7_v2.spr");
    PRECACHE_GENERIC("sprites/weapon_mountgun.txt");
}

void CMountgun::Spawn()
{
    // 1114CB70: Precache, id 154, SET_MODEL(record+24), default ammo =
    // record+36, FallInit 1153F720, data bind, accuracy .2, shots 0.
    if (!CanDeploy()) { UTIL_Remove(this); return; }
    Precache();
    m_iId = mg::Id;
    SET_MODEL(edict(), mg::WorldModel);
    m_iDefaultAmmo = mg::Clip;
    FallInit();
    m_flAccuracy = mg::Accuracy;
    m_iShotsFired = 0;
    CBasePlayerWeapon::Spawn();
}

int CMountgun::GetItemInfo(ItemInfo* info)
{
    // 10A921F0 over HW record 154: slot = +44 - 1, position = +48.
    info->pszName = mg::Classname;
    info->pszAmmo1 = mg::AmmoName;
    info->iMaxAmmo1 = mg::Reserve;
    info->pszAmmo2 = nullptr;
    info->iMaxAmmo2 = -1;
    info->iMaxClip = mg::Clip;
    info->iSlot = mg::Slot;
    info->iPosition = mg::Position;
    info->iId = m_iId = mg::Id;
    info->iFlags = 0;
    info->iWeight = mg::Weight;
    return 1;
}

BOOL CMountgun::Deploy()
{
    // 1114B8E0 -> 1153D530(v, p, 4, "mountgun", UseDecrement, .3, 1.5).
    // The p model branch on player+0x203D bit0 is not mapped in the host;
    // that bit is set on the ordinary spawn path 114126D2 (p_mountgun).
    m_flAccuracy = mg::Accuracy;
    m_iShotsFired = 0;
    if (!DefaultDeploy(const_cast<char*>(mg::ViewModel), const_cast<char*>(mg::PlayerModel),
        mg::Draw, const_cast<char*>(mg::AnimationExtension), UseDecrement())) return FALSE;
    m_pPlayer->m_flNextAttack = UTIL_WeaponTimeBase() + mg::DeployTime;
    m_flTimeWeaponIdle = UTIL_WeaponTimeBase() + mg::DeployIdle;
    return TRUE;
}

void CMountgun::Holster(int skiplocal)
{
    // 1114B970: return the clip to the player's ammo, remove this item,
    // free the seat, MPToCL 74, then the base kill 1153E3B0 (FL_KILLME).
    CBasePlayer* player = m_pPlayer;
    if (!player) { CBasePlayerWeapon::Holster(skiplocal); return; }
    ++counters.holsters;
    if (m_iPrimaryAmmoType > 0 && m_iPrimaryAmmoType < CSOL_AmmoSlotCount())
        CSOL_SetAmmoCount(*player, m_iPrimaryAmmoType, m_iClip);
    player->RemovePlayerItem(this);
    // Host bookkeeping for the stock "has primary" flag (buy/drop rules).
    player->m_bHasPrimary = player->m_rgpPlayerItems[PRIMARY_WEAPON_SLOT] != nullptr;
    if (auto* seat = dynamic_cast<CSOLMountgunSeat*>(m_seat.Get<CBaseEntity>()))
        seat->MountgunReleased(*player);
    m_seat = nullptr;
    CSOL_SendMountgunDismount(*player);
    SetThink(nullptr);
    SetTouch(nullptr);
    pev->flags |= FL_KILLME;
}

void CMountgun::CheckSeat()
{
    // 1114C910 / 1114CBF0: no seat, (dy*dy + dx*dx) >= 118DB6A0 or off the
    // ground -> player vt238 SelectLastItem (1114C962).
    auto* seat = m_seat.Get<CBaseEntity>();
    const auto* pev_ = m_pPlayer->pev;
    if (!seat || mg::Displaced(pev_->origin.x - seat->pev->origin.x, pev_->origin.y - seat->pev->origin.y) ||
        !(pev_->flags & FL_ONGROUND))
    {
        ++counters.seatChecks;
        m_pPlayer->SelectLastItem();
    }
}

void CMountgun::PrimaryAttack()
{
    // 1114C910: Fire follows the seat check unconditionally, including after
    // SelectLastItem has holstered (and flagged for removal) this weapon.
    CheckSeat();
    Fire(mg::Spread(m_flAccuracy), mg::CycleTime);
}

void CMountgun::Fire(float spread, float cycle)
{
    // 1114C5A0.
    m_bDelayFire = true;
    ++m_iShotsFired;
    m_flAccuracy = mg::AccuracyAfterShot(m_iShotsFired);
    if (m_iClip <= 0)
    {
        if (m_fFireOnEmpty)
        {
            PlayEmptySound();
            m_flNextPrimaryAttack = UTIL_WeaponTimeBase() + mg::EmptyInterval;
        }
        return;
    }
    --m_iClip;
    m_pPlayer->pev->effects |= EF_MUZZLEFLASH;
    m_pPlayer->SetAnimation(PLAYER_ATTACK1);
    UTIL_MakeVectors(m_pPlayer->pev->v_angle + m_pPlayer->pev->punchangle);
    m_pPlayer->m_iWeaponVolume = 600;
    m_pPlayer->m_iWeaponFlash = BRIGHT_GUN_FLASH;
    const Vector source = m_pPlayer->GetGunPosition();
    const Vector direction = CSOL_FireBullet32(*m_pPlayer, source, gpGlobals->v_forward, spread,
        mg::Distance, mg::Penetration, static_cast<int>(mg::Damage), mg::RangeMod, m_pPlayer->random_seed);
    float zero[3]{};
    PLAYBACK_EVENT_FULL(FEV_NOTHOST, m_pPlayer->edict(), m_fireEvent, 0, zero, zero,
        direction.x, direction.y, static_cast<int>(m_pPlayer->pev->punchangle.x * 100),
        static_cast<int>(m_pPlayer->pev->punchangle.y * 100), FALSE, FALSE);
    m_flNextPrimaryAttack = m_flNextSecondaryAttack = UTIL_WeaponTimeBase() + cycle;
    // 1114C87A calls an empty suit-sentence stub (10611B80) here.
    m_flTimeWeaponIdle = UTIL_WeaponTimeBase() + mg::FireIdle;
    const auto& k = mg::Kickback;
    KickBack(k[0], k[1], k[2], k[3], k[4], k[5], static_cast<int>(k[6]));
}

void CMountgun::WeaponIdle()
{
    // 1114CBF0.
    ResetEmptySound();
    m_pPlayer->GetAutoaimVector(AUTOAIM_10DEGREES);
    CheckSeat();
    if (m_flTimeWeaponIdle > UTIL_WeaponTimeBase()) return;
    m_flTimeWeaponIdle = UTIL_WeaponTimeBase() + mg::IdleTime;
    SendWeaponAnim(mg::Idle, UseDecrement());
}

bool CSOL_PrecacheMountgun()
{
    if (precached) return true;
    UTIL_PrecacheOtherWeapon(mg::Classname);
    const auto* info = CSOL_ItemInfo(mg::Id);
    precached = info && info->pszName && !Q_strcmp(info->pszName, mg::Classname) &&
        CBasePlayer::GetAmmoIndex(mg::AmmoName) > 0;
    return precached;
}

bool CSOL_MountgunReady() { return precached; }

void CSOL_ResetMountgun() { precached = false; }
void CSOL_InitMountgun() { ADD_SERVER_COMMAND("csol_mountgun_info", Info); }

CBasePlayerWeapon* CSOL_GiveMountgun(CBasePlayer& player, CBaseEntity& seat)
{
    // 1114C230 after the seat checks: GiveNamedItem, take the primary slot
    // head, SwitchWeapon when it is not active, then clip = player ammo.
    if (!CSOL_MountgunReady()) return nullptr;
    const EHANDLE seatHandle(&seat);
    player.GiveNamedItem(mg::Classname);
    auto* weapon = dynamic_cast<CMountgun*>(player.m_rgpPlayerItems[PRIMARY_WEAPON_SLOT]);
    if (!weapon || !CSOL_MountgunEmptyMonsterKillCallbacks(*weapon) || weapon->m_pPlayer != &player ||
        seatHandle.Get<CBaseEntity>() != &seat) return nullptr;
    if (player.m_pActiveItem != weapon) player.SwitchWeapon(weapon);
    if (player.m_rgpPlayerItems[PRIMARY_WEAPON_SLOT] != weapon || weapon->m_pPlayer != &player) return nullptr;
    if (weapon->m_iPrimaryAmmoType > 0 && weapon->m_iPrimaryAmmoType < CSOL_AmmoSlotCount())
        weapon->m_iClip = CSOL_AmmoCount(player, weapon->m_iPrimaryAmmoType);
    weapon->AttachSeat(seat);
    ++counters.mounts;
    return weapon;
}

bool CSOL_MountgunCommand(edict_t* entity, const char* command)
{
    if (!command || std::strcmp(command, "dismount")) return false;
    ++counters.dismountCommands;
    if (auto* player = dynamic_cast<CBasePlayer*>(CBaseEntity::Instance(entity)))
    {
        const EHANDLE handle(player);
        const auto* before = dynamic_cast<CMountgun*>(player->m_pActiveItem);
        counters.lastActiveBefore = ItemId(player->m_pActiveItem);
        counters.lastLastItem = ItemId(player->m_pLastItem);
        player->SelectLastItem();
        if (handle.Get<CBaseEntity>() != player) return true;
        counters.lastActiveAfter = ItemId(player->m_pActiveItem);
        if (before) ++(player->m_pActiveItem == before ? counters.dismountKept : counters.dismountReleased);
    }
    return true;
}

void CSOL_GrantMountgunAmmo(CBasePlayer& player)
{
    // 114D7DF5..114D7E02: ammo index of "mountgun" = 250. The host registers
    // that ammo only on maps with mount_weapon; elsewhere nothing changes.
    if (!CSOL_MountgunReady()) return;
    const int index = CBasePlayer::GetAmmoIndex(mg::AmmoName);
    if (index > 0 && index < CSOL_AmmoSlotCount()) CSOL_SetAmmoCount(player, index, mg::Reserve);
}
