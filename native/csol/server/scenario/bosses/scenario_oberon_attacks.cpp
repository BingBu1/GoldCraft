// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "scenario_oberon_attacks.h"
#include "../../../scenario/bosses/angra.hpp"
#include <cmath>
#include "../core/scenario_runtime.h"
#include "../core/scenario_session.h"
#include "../core/scenario_player_runtime.h"
#include "../core/scenario_player_impulse.h"
#include "../core/scenario_equipment.h"
#include "../core/game_rules_gate.h"
#include "scenario_boss_hit_effect.h"
#include <cstdlib>
#include <functional>

namespace
{
using csol::scenario::oberon::Position;
Position Coordinates(const Vector& vector) { return {vector.x, vector.y, vector.z}; }
struct PlayerCall
{
    std::shared_ptr<CCSOLScenarioRuntime> runtime;
    std::shared_ptr<CCSOLScenarioSession> session;
    std::shared_ptr<CCSOLScenarioPlayerRuntime> players;
    const CSOLOberonAttackGuard& source;
    const CSOLScenarioSdkScope& sdk;
    EHANDLE target;
    std::optional<std::pair<std::uint64_t, std::uint64_t>> life;
    std::uint64_t round;
    bool OwnerCurrent() const
    {
        return sdk.Current() && runtime && !runtime->Closing() && runtime->session == session &&
            runtime->players == players && session->Map().RoundGeneration() == round && source.Current();
    }
    CBasePlayer* Current() const
    {
        if (!OwnerCurrent() || !life || players->MonsterSkillLife(target) != life) return nullptr;
        auto* player = dynamic_cast<CBasePlayer*>(target.Get<CBaseEntity>());
        return player && !player->has_disconnected && !(player->pev->flags & FL_KILLME) ? player : nullptr;
    }
};
bool Impulse(PlayerCall& call, const csol::scenario::oberon::Hit& hit, csol::scenario::ConfigError& error)
{
    if (!call.Current()) return true;
    bool applied{};
    const bool result = CSOL_ApplyScenarioPlayerImpulse(call.session, call.target,
        Vector(hit.impulse.data()), applied, error);
    return !call.OwnerCurrent() || !call.Current() || result;
}
bool Impact(PlayerCall& call, bool stun, bool shakeFirst, csol::scenario::ConfigError& error)
{
    auto* player = call.Current();
    if (!player) return true;
    if (shakeFirst)
    {
        if (!call.session->Messages().SendMonsterSkillShake(player->edict()))
        { error.message = "Oberon screen-shake message failed"; return false; }
        player = call.Current();
        if (!player) return true;
    }
    if (!call.session->Messages().SendOberonImpact(player->edict(), false))
    { error.message = "Oberon view-kick message failed"; return false; }
    player = call.Current();
    if (!player) return true;
    if (!shakeFirst && !call.session->Messages().SendMonsterSkillShake(player->edict()))
    { error.message = "Oberon screen-shake message failed"; return false; }
    player = call.Current();
    if (stun && player && !call.session->Messages().SendOberonImpact(player->edict(), true))
    { error.message = "Oberon stun sound message failed"; return false; }
    return true;
}
bool ShockDrop(PlayerCall& call, int chance, csol::scenario::ConfigError& error)
{
    // 113E8C40: rand()%100 >= cylinder argument +18 skips (Oberon 25, ZombiBoss type0 50).
    auto* player = call.Current();
    if (!player || (chance >= 0 && std::rand() % 100 >= chance)) return true;
    const auto tables = call.session->Equipment();
    const auto* map = call.session->Map().Tables();
    const auto equipment = call.session->EquipmentState();
    if (!tables || !tables->weaponDropDifficulty || !map || !map->mapId || !equipment)
    { error.message = "Oberon shock-drop requires real equipment/map rules"; return false; }
    if (tables->WeaponDropRestricted(*map->mapId, call.session->Difficulty().SelectedRow())) return true;
    float resistance{};
    if (!equipment->WeaponDropResistance(call.target, resistance))
    { if (call.Current()) error.message = "Oberon shock-drop resistance is unavailable"; return false; }
    player = call.Current();
    if (!player || call.session->EquipmentState() != equipment) return true;
    static_assert(RAND_MAX == 32767);
    const float roll = float(std::rand()) * (1.0f / 32767.0f);
    if (!(roll > resistance))
    {
        ClientPrint(player->pev, HUD_PRINTCENTER, "#CSO_ZBSVER2_YouResistedWeaponDrop");
        return true;
    }
    if (call.players->MonsterWeaponDropBlocked(call.target, gpGlobals->time)) return true;
    auto* weapon = player->m_rgpPlayerItems[PRIMARY_WEAPON_SLOT];
    if (!weapon) weapon = player->m_rgpPlayerItems[PISTOL_SLOT];
    if (!weapon) return true;
    const std::string name = STRING(weapon->pev->classname);
    player = call.Current();
    if (!player) return true;
    auto* dropped = player->DropPlayerItem(name.c_str());
    player = call.Current();
    if (!player) return true;
    // The native hook can return a now-freed box. Find its live edict before
    // dereferencing it, then apply ShockDrop's default speed400.
    for (int i = gpGlobals->maxClients + 1; dropped && i < gpGlobals->maxEntities; ++i)
    {
        auto* entry = INDEXENT(i);
        player = call.Current();
        if (!player) return true;
        if (!entry || entry->free || entry->pvPrivateData != dropped) continue;
        auto* box = dynamic_cast<CWeaponBox*>(dropped);
        if (box && !(box->pev->flags & FL_KILLME))
        {
            const EHANDLE handle(box);
            UTIL_MakeVectors(player->pev->angles);
            player = call.Current();
            if (!player) return true;
            if (handle.Get<CBaseEntity>() == box && !(box->pev->flags & FL_KILLME))
                box->pev->velocity = gpGlobals->v_forward * 400.0f;
        }
        break;
    }
    // 114EEFA0 returns true after calling DropItem, even if DropItem refused.
    player = call.Current();
    if (player) ClientPrint(player->pev, HUD_PRINTCENTER, "#CSO_ZBS_ShockDrop");
    return true;
}
enum class Attack { Sector, Cylinder, Bomb, Quake, Tail };
bool Apply(const std::shared_ptr<CCSOLScenarioRuntime>& runtime, const CSOLOberonAttackGuard& source,
    Attack kind, int team, int dropChance,
    const std::function<std::optional<csol::scenario::oberon::Hit>(const Vector&)>& calculate,
    csol::scenario::ConfigError& error, bool hitEffect = false)
{
    const auto session = runtime ? runtime->session : nullptr;
    const auto players = runtime ? runtime->players : nullptr;
    if (!session || !players || runtime->Closing() || !source.Current()) return false;
    CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(session.get()));
    PlayerCall call{runtime, session, players, source, sdk, {}, {}, session->Map().RoundGeneration()};
    if (!call.OwnerCurrent()) return false;
    if (!gpGlobals || gpGlobals->maxClients < 0 || gpGlobals->maxClients > 32 || !g_engfuncs.pfnPEntityOfEntIndex)
    { error.message = "Oberon attack client-slot lookup is unavailable"; return false; }
    for (int slot = 1; slot <= gpGlobals->maxClients; ++slot)
    {
        if (slot > 32) { error.message = "Oberon attack client-slot count changed"; return false; }
        auto* edict = INDEXENT(slot);
        if (!call.OwnerCurrent()) return false;
        if (!edict || edict->free) continue;
        call.target = edict;
        call.life = players->MonsterSkillLife(call.target);
        auto* player = call.Current();
        if (!player || (kind != Attack::Bomb && static_cast<int>(player->m_iTeam) == team) ||
            static_cast<std::uint32_t>(player->pev->flags) == 0x80000000u) continue;
        const bool alive = player->IsAlive() != FALSE;
        if (!call.OwnerCurrent()) return false;
        player = call.Current();
        if (!alive || !player) continue;
        const auto hit = calculate(player->pev->origin);
        if (!hit) continue;
        if (kind == Attack::Cylinder && !Impulse(call, *hit, error)) return false;
        if (!call.OwnerCurrent()) return false;
        player = call.Current();
        if (!player) continue;
        auto* inflictor = source.Current();
        auto* attacker = source.Attacker();
        if (!attacker) attacker = inflictor;
        const float damage = kind == Attack::Quake && player->pev->flags != FL_ONGROUND ?
            static_cast<float>(double(hit->damage) * 0.1) : hit->damage;
        const int damageType = kind == Attack::Bomb ? DMG_BLAST : kind == Attack::Tail ? DMG_CLUB : DMG_BULLET;
        player->TakeDamage(inflictor->pev, attacker->pev, damage, damageType);
        if (!call.OwnerCurrent()) return false;
        if (!call.Current()) continue;
        // 113B8BF2 calls 114EEFA0 directly for a grounded victim. It has
        // no outer chance roll. Keep the weapon authorization checks.
        if (kind == Attack::Quake && (call.Current()->pev->flags & FL_ONGROUND) &&
            !ShockDrop(call, -1, error)) return false;
        if (kind != Attack::Cylinder && !Impulse(call, *hit, error)) return false;
        if (!call.OwnerCurrent()) return false;
        if (kind == Attack::Cylinder && !ShockDrop(call, dropChance, error)) return false;
        if (!call.OwnerCurrent()) return false;
        if (!Impact(call, kind == Attack::Cylinder || kind == Attack::Quake, kind == Attack::Bomb, error)) return false;
        if (!call.OwnerCurrent()) return false;
        // 113E69E3: 113E6670's first argument then calls 113E7AE0(player).
        if (hitEffect)
        {
            player = call.Current();
            if (player && !CSOL_BossHitEffect(call.session->Messages(), *player, error)) return false;
            if (!call.OwnerCurrent()) return false;
        }
    }
    return call.OwnerCurrent();
}
CSOLOberonAttackGuard Guard(CSOLMonsterSpawnCall& call)
{
    return {[](const void* value) -> CBaseEntity*
        {
            auto* current = static_cast<const CSOLMonsterSpawnCall*>(value)->Current();
            return current && current->pev->deadflag != DEAD_DEAD ? current : nullptr;
        }, &call};
}
}
bool CSOL_OberonSector(const std::shared_ptr<CCSOLScenarioRuntime>& runtime, CSOLMonsterSpawnCall& call,
    const csol::scenario::BossSkillRow& row, csol::scenario::ConfigError& error)
{ return CSOL_BossSector(runtime, call, row, false, error); }
bool CSOL_BossSector(const std::shared_ptr<CCSOLScenarioRuntime>& runtime, CSOLMonsterSpawnCall& call,
    const csol::scenario::BossSkillRow& row, bool hitEffect, csol::scenario::ConfigError& error)
{
    const auto* monster = call.Current();
    if (!monster) return false;
    const auto* appearance = csol::scenario::FindMonsterAppearance(monster->Type()->appearance);
    if (!appearance) { error.message = "Oberon appearance is unknown"; return false; }
    return Apply(runtime, Guard(call), Attack::Sector, monster->pev->team, 0,
        [&](const Vector& target)
        {
            const auto* current = call.Current();
            return csol::scenario::oberon::Sector(row, Coordinates(current->pev->origin),
                current->pev->origin.z + current->pev->mins.z, current->pev->origin.z + appearance->feetZ,
                current->pev->angles.y, Coordinates(target));
        }, error, hitEffect);
}
bool CSOL_AngraImpact(const std::shared_ptr<CCSOLScenarioRuntime>& runtime, CSOLMonsterSpawnCall& call,
    const csol::scenario::BossSkillRow& row, bool quake, csol::scenario::ConfigError& error)
{
    using namespace csol::scenario;
    const auto* monster = call.Current();
    if (!monster) return false;
    return Apply(runtime, Guard(call), quake ? Attack::Quake : Attack::Tail, monster->pev->team, 0,
        [&](const Vector& target) -> std::optional<oberon::Hit>
        {
            const auto* m = call.Current();
            if (!m) return {};
            const Vector delta = target - m->pev->origin;
            const float square = delta.y * delta.y + delta.x * delta.x;
            float nx{}, ny{}, scale{};
            if (quake)
            {
                const float distance = static_cast<float>(std::sqrt(double(square)));
                if (distance > 0.0f) { nx = delta.x / distance; ny = delta.y / distance; }
                scale = angra::QuakeFalloff(distance, row.damageDistance);
            }
            else
            {
                const float low = m->pev->origin.z + m->pev->mins.z;
                if (!(square > 0 && square <= row.damageDistance * row.damageDistance) ||
                    target.z < low - 10.0f - 36.0f || target.z > low + row.damageHeight + 36.0f) return {};
                const float inverse = oberon::InverseLength(square);
                nx = delta.x * inverse;
                ny = delta.y * inverse;
                const auto f = oberon::Forward(m->pev->angles.y - 90.0f);
                if (!(f[0] * nx + f[1] * ny > row.damageCosine)) return {};
                scale = 1.0f - (1.0f / inverse) / row.damageDistance;
            }
            const float side = scale * row.kickSide;
            return oberon::Hit{scale * row.damage, {nx * side, ny * side, scale * row.kickUp}};
        }, error, !quake);
}

bool CSOL_OberonCylinder(const std::shared_ptr<CCSOLScenarioRuntime>& runtime, CSOLMonsterSpawnCall& call,
    const csol::scenario::BossSkillRow& row, float launchZ, bool landing, csol::scenario::ConfigError& error)
{
    const auto* monster = call.Current();
    if (!monster) return false;
    const auto* appearance = csol::scenario::FindMonsterAppearance(monster->Type()->appearance);
    if (!appearance) { error.message = "Oberon appearance is unknown"; return false; }
    const float feet = monster->pev->origin.z + appearance->feetZ;
    const float minimum = landing ? launchZ - 196.84999084472656f : feet - 118.11000061035156f - 36.0f;
    const float maximum = landing ? launchZ + row.damageHeight : feet + row.damageHeight + 36.0f;
    // Oberon 113D6E3F (type6) and 113D751A (landing): sprite -1, drop chance 25.
    return CSOL_BossCylinder(runtime, call, row, minimum, maximum, -1, 25, landing, error);
}
bool CSOL_BossCylinder(const std::shared_ptr<CCSOLScenarioRuntime>& runtime, CSOLMonsterSpawnCall& call,
    const csol::scenario::BossSkillRow& row, float minimum, float maximum, int sprite, int dropChance,
    bool suppressBelowFeetKill, csol::scenario::ConfigError& error)
{
    const auto* monster = call.Current();
    if (!monster) return false;
    const auto* appearance = csol::scenario::FindMonsterAppearance(monster->Type()->appearance);
    if (!appearance) { error.message = "Boss cylinder appearance is unknown"; return false; }
    if (!Apply(runtime, Guard(call), Attack::Cylinder, monster->pev->team, dropChance,
        [&](const Vector& target)
        {
            const auto* current = call.Current();
            return csol::scenario::oberon::Cylinder(row, Coordinates(current->pev->origin), minimum,
                maximum, current->pev->origin.z + appearance->feetZ, suppressBelowFeetKill, Coordinates(target));
        }, error)) return false;
    if (sprite == -1) return true;
    // 113E8D45..8E3A, after every player: one PVS TE_BEAMCYLINDER at the host
    // origin, top +400, frame0/rate0/life5/width100/noise0, RGB70,70,192,
    // brightness255, speed0. The mode28 entity tail (map type 28) is not mode15.
    monster = call.Current();
    if (!monster || monster->pev->deadflag == DEAD_DEAD || !g_engfuncs.pfnMessageBegin)
        return monster != nullptr;
    const Vector origin = monster->pev->origin;
    MESSAGE_BEGIN(MSG_PVS, SVC_TEMPENTITY, origin);
    WRITE_BYTE(TE_BEAMCYLINDER);
    WRITE_COORD(origin.x); WRITE_COORD(origin.y); WRITE_COORD(origin.z);
    WRITE_COORD(origin.x); WRITE_COORD(origin.y); WRITE_COORD(origin.z + 400.0f);
    WRITE_SHORT(sprite);
    WRITE_BYTE(0); WRITE_BYTE(0); WRITE_BYTE(5); WRITE_BYTE(100); WRITE_BYTE(0);
    WRITE_BYTE(70); WRITE_BYTE(70); WRITE_BYTE(192); WRITE_BYTE(255); WRITE_BYTE(0);
    MESSAGE_END();
    return call.Current() != nullptr;
}
bool CSOL_OberonBombDamage(const std::shared_ptr<CCSOLScenarioRuntime>& runtime,
    const CSOLOberonAttackGuard& guard, float damage, float radius,
    float kickSide, float kickUp, csol::scenario::ConfigError& error)
{
    return Apply(runtime, guard, Attack::Bomb, 0, 0, [&](const Vector& target)
    { return csol::scenario::oberon::Bomb(damage, radius, kickSide, kickUp,
        Coordinates(guard.Current()->pev->origin), Coordinates(target)); }, error);
}
