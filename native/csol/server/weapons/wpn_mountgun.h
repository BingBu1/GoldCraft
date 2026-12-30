// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

class CBaseEntity;
class CBasePlayer;
class CBasePlayerWeapon;
struct edict_s;
struct weapon_data_s;

// The seat (mount_weapon) owns occupancy, bodygroup and the MPToCL 74 notice.
// Non-owning view over a GoldSrc entity; no deleting destructor.
class CSOLMountgunSeat
{
public:
    virtual void MountgunReleased(CBasePlayer& player) = 0;
protected:
    ~CSOLMountgunSeat() = default;
};

// mount_weapon Spawn: register weapon_mountgun and its "mountgun" ammo type.
bool CSOL_PrecacheMountgun();
bool CSOL_MountgunReady();
// Per-map: W_Precache clears the item and ammo registries.
void CSOL_ResetMountgun();
// GameDLL init: registers the csol_mountgun_info diagnostics command.
void CSOL_InitMountgun();
// MP 1114C230 tail: GiveNamedItem, switch to it, clip = player ammo.
CBasePlayerWeapon* CSOL_GiveMountgun(CBasePlayer& player, CBaseEntity& seat);
bool CSOL_MountgunEmptyMonsterKillCallbacks(const CBasePlayerWeapon& weapon);
void CSOL_PackMountgunWeapon(const CBasePlayerWeapon* weapon, weapon_data_s* data);
// MP 11410CC8: ClientCommand "dismount" -> player vt238 (SelectLastItem).
bool CSOL_MountgunCommand(edict_s* entity, const char* command);
// MP 114D7DF5: mode15 spawn equipment sets ammo["mountgun"] = 250.
void CSOL_GrantMountgunAmmo(CBasePlayer& player);
