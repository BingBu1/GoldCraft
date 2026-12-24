// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
class CBasePlayer;
class CBasePlayerWeapon;
class CBasePlayerItem;
struct edict_s;
struct weapon_data_s;
bool CSOL_CofPredicting(const CBasePlayerWeapon& weapon) noexcept;
void CSOL_PackCofPrediction(CBasePlayerWeapon& weapon, weapon_data_s& data) noexcept;
bool CSOL_SendCofAnimation(CBasePlayerWeapon& weapon, int sequence, int body);

// Optional host registration. Missing author configuration leaves the guest
// weapons disabled without changing ordinary CS/CSO map admission.
void CSOL_PrecacheGuestCof();
void CSOL_EndGuestCofMap() noexcept;
void CSOL_ShutdownGuestCof() noexcept;
void CSOL_GuestCofEntityRetiring(edict_s*) noexcept;
void CSOL_GuestCofSpawnStarted(CBasePlayer&) noexcept;
void CSOL_GuestCofSpawned(CBasePlayer&) noexcept;
void CSOL_GiveCofStarter(CBasePlayer&, bool includeMelee);
void CSOL_GuestCofModelChanging(CBasePlayer&) noexcept;
void CSOL_GuestCofModelChanged(CBasePlayer&) noexcept;
void CSOL_GuestCofUserInfoChanged(CBasePlayer&) noexcept;
void CSOL_GuestCofDied(CBasePlayer&) noexcept;
void CSOL_GuestCofDisconnected(CBasePlayer&) noexcept;
void CSOL_GuestCofPreThink(CBasePlayer&) noexcept;
void CSOL_GuestCofInput(CBasePlayer&) noexcept;
void CSOL_GuestCofAcceptedJump(CBasePlayer&) noexcept;
void CSOL_GuestCofAfterMovement(CBasePlayer&) noexcept;
void CSOL_GuestCofPostThink(CBasePlayer&) noexcept;
void CSOL_GuestCofClientSnapshot(CBasePlayer&) noexcept;
bool CSOL_GuestCofPreserveReload(CBasePlayer&,int playerAnimation,int& desiredSequence) noexcept;
bool CSOL_GuestCofCanUse(CBasePlayer&, int id) noexcept;
bool CSOL_DeliverGuestCof(CBasePlayer&,int id);
bool CSOL_IsGuestCof(const CBasePlayerWeapon&) noexcept;
const char* CSOL_GuestCofWorldModel(const CBasePlayerItem&) noexcept;
