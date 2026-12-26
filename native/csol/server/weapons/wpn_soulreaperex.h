// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../weapons/soulreaperex.hpp"
#include <cstdint>

class CBasePlayer;
class CBasePlayerWeapon;
class CBaseEntity;
class CCSOLScenarioMonster;
struct weapon_data_s;

bool CSOL_IsSoul(const CBasePlayerWeapon&);
void CSOL_PrecacheSoul();
bool CSOL_SoulReady();
bool CSOL_DeliverSoul(CBasePlayer&);
void CSOL_PackSoul(CBasePlayerWeapon&, weapon_data_s&);
void CSOL_ResetSoul(CBasePlayerWeapon&, bool detached = false);
bool CSOL_SoulGuardBlocks(CBasePlayer&, float);

// SDK-only hosts and maps without this optional weapon have no observer.
// Health commits, unlike trace hits, exclude blocked and zero damage.
namespace csol::soul
{
using HitObserver = void (*)(CBasePlayer&, CCSOLScenarioMonster&, CBaseEntity*);
using KillObserver = void (*)(CBasePlayer&, CCSOLScenarioMonster&, int);
using PostThinkObserver = void (*)(CBasePlayer&, float, std::uint64_t);
inline PostThinkObserver OnPostThink{};
inline HitObserver OnHit{};
inline KillObserver OnKill{};
}
