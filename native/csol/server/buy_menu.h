// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
struct edict_s;
class CBasePlayer;
namespace csol::scenario::custom { class Snapshot; }
void CSOL_PrepareBlindBoxPools(const csol::scenario::custom::Snapshot& settings);
// Call during scenario precache; sends capability in the sign-on stream only
// after the original presentation resources are present and precached.
bool CSOL_PrecacheBuyMenu();
bool CSOL_BuyMenuCommand(edict_s* entity,const char* command);
void CSOL_ResetBuyMenu();
bool CSOL_BlocksDirectWeaponPurchase(int weaponId);
bool CSOL_CanBuyScenarioNativeWeapon(int playerTeam,int weaponId);
// Original buy-zone enter/leave callbacks send ZBSVer2 opcode 16/17.
void CSOL_BuyZoneHint(CBasePlayer* player,bool inside);
// Original scenario snapshot/replay replace the stock configurable-order
// rebuy only under scenario rules. False retains the ordinary CS path.
bool CSOL_BuildRebuyStruct(CBasePlayer* player);
bool CSOL_Rebuy(CBasePlayer* player);
// Independent successful knife-selection setter, including during replay.
void CSOL_RebuyMeleeSelected(CBasePlayer& player,int weaponId);
// Original MP+192C: programmatic item grants suppress the purchase snapshot
// independently of Rebuy. Synchronous, main-thread callback; never buys,
// debits or replaces a slot. False also reports a callback-invalidated life.
// Nested grants restore their previous delivery state only for the same life.
bool CSOL_WithInternalWeaponGrant(CBasePlayer& player,
    bool (*grant)(void* context), void* context);
