// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "raid_rules.hpp"
#include "../../../scenario/custom/phase.hpp"
#include <memory>

class CBasePlayer;
class CBasePlayerWeapon;
class CCSOLScenarioSession;
class CCSOLScenarioMonster;
class CSOLScenarioEntityAccess;
class Vector;
struct entity_state_s;

namespace csol::raid
{
void Precache(const std::shared_ptr<const CSOLScenarioEntityAccess> &access);
void Reset(CCSOLScenarioSession &session);
void RefreshLights(CBasePlayer *player);
bool OpenSite(const Vector &point);
void Frame(CCSOLScenarioSession &session, scenario::custom::Phase phase, int alive);
void Input(CBasePlayer &player);
bool SpecialBoost();
bool HasShield();
bool HasPurifier();
bool Purifies(CBasePlayer &player, const CBasePlayerWeapon &gun);
bool Modified(CBasePlayer &player);
bool Temporary(CBasePlayer &player, int hand, int id);
bool Horde();
bool Triple();
float Speed(CBasePlayer &player);
float Interval(CBasePlayer &player, const CBasePlayerWeapon &gun);
float Trigger(CBasePlayer &player);
float Damage(CCSOLScenarioMonster &victim, CBasePlayer *player, float amount, bool gun);
float Haste(CCSOLScenarioMonster &monster);
void Aura(CCSOLScenarioMonster &monster, entity_state_s &state);
bool Discharge(int bits);
void Glow(const Vector &position, int color, int size);
void Ring(const Vector &position, int color, float radius);
void Announce(const char *text);
void Salvage(CCSOLScenarioMonster &monster);
bool CanForge(int element);
int ElementFor(CBasePlayer &player, const CBasePlayerWeapon &weapon);
void AwardAwakening(CBasePlayer &player);
bool SpawnPair(CCSOLScenarioSession &session);
bool Site(CCSOLScenarioSession &session, Vector &at, float height, bool defense);
}
