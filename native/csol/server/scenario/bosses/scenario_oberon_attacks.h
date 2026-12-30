// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../monsters/scenario_monster_factory.h"
#include "../../../scenario/bosses/oberon_combat.hpp"

class CCSOLScenarioRuntime;
// The projectile supplies its round/entity guard; an expired creator does
// not cancel a bomb already in flight. Melee supplies the live spawn guard.
struct CSOLOberonAttackGuard
{
    CBaseEntity* (*resolve)(const void*);
    const void* context;
    CBaseEntity* Current() const { return resolve ? resolve(context) : nullptr; }
    CBaseEntity* (*attacker)(const void*){};
    CBaseEntity* Attacker() const { return attacker ? attacker(context) : Current(); }
};
bool CSOL_OberonSector(const std::shared_ptr<CCSOLScenarioRuntime>&,
    CSOLMonsterSpawnCall&, const csol::scenario::BossSkillRow&, csol::scenario::ConfigError&);
// 113E6670(hitEffect, 0, 0, 0.0f, 0, -1.0f): Oberon/ZombiBoss pass 0; Dione
// and TeddyBear pass 1, which adds 113E7AE0 after each hit's impact messages.
bool CSOL_BossSector(const std::shared_ptr<CCSOLScenarioRuntime>&, CSOLMonsterSpawnCall&,
    const csol::scenario::BossSkillRow&, bool hitEffect, csol::scenario::ConfigError&);
// 113B8760 and 113B8A50 share the guarded player and impact path, with
// their own attack volume, damage bits and ground-dependent disarm.
bool CSOL_AngraImpact(const std::shared_ptr<CCSOLScenarioRuntime>&, CSOLMonsterSpawnCall&,
    const csol::scenario::BossSkillRow&, bool quake, csol::scenario::ConfigError&);
bool CSOL_OberonCylinder(const std::shared_ptr<CCSOLScenarioRuntime>&,
    CSOLMonsterSpawnCall&, const csol::scenario::BossSkillRow&, float launchZ,
    bool landing, csol::scenario::ConfigError&);
// Original CZombiBossImprov helper 113E8A30(minZ, maxZ, hostOrigin, sprite,
// dropChance, suppressBelowFeetKill), mode15 player stage then (sprite != -1)
// its TE_BEAMCYLINDER. Shared by Oberon type6/landing and ZombiBoss type0.
bool CSOL_BossCylinder(const std::shared_ptr<CCSOLScenarioRuntime>&,
    CSOLMonsterSpawnCall&, const csol::scenario::BossSkillRow&, float minimumZ, float maximumZ,
    int sprite, int dropChance, bool suppressBelowFeetKill, csol::scenario::ConfigError&);
bool CSOL_OberonBombDamage(const std::shared_ptr<CCSOLScenarioRuntime>&,
    const CSOLOberonAttackGuard&, float damage, float radius,
    float kickSide, float kickUp, csol::scenario::ConfigError&);
