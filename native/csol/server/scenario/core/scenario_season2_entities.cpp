// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "scenario_season2_entities.h"
#include "scenario_runtime.h"
#include "scenario_session.h"
#include "game_rules_gate.h"
#include "scenario_entity_access.h"
#include "../../../scenario/core/ze_counter.hpp"
#include "../../../scenario/core/scenario_round_hud.hpp"
#include "../../../weapons/mountgun.hpp"
#include "animation.h"

#include <cstdlib>
#include <cstring>

LINK_ENTITY_TO_CLASS(trigger_speed, CCSOLTriggerSpeed, CCSEntity)
LINK_ENTITY_TO_CLASS(particle_emitter, CCSOLParticleEmitter, CCSEntity)
LINK_ENTITY_TO_CLASS(ze_counter, CCSOLZeCounter, CCSEntity)
LINK_ENTITY_TO_CLASS(mount_weapon, CCSOLMountWeapon, CCSEntity)
LINK_ENTITY_TO_CLASS(particle_off, CCSOLParticleOff, CCSEntity)

namespace
{
namespace mg = csol::mountgun;
Vector Vec(const std::array<float, 3>& v) { return Vector(v[0], v[1], v[2]); }
}

void CCSOLMountWeapon::KeyValue(KeyValueData* data)
{
    // 1114C0F0: four integer keys, anything else to the base KeyValue.
    int* field = !std::strcmp(data->szKeyName, "min_yaw") ? &m_minYaw :
        !std::strcmp(data->szKeyName, "max_yaw") ? &m_maxYaw :
        !std::strcmp(data->szKeyName, "min_pitch") ? &m_minPitch :
        !std::strcmp(data->szKeyName, "max_pitch") ? &m_maxPitch : nullptr;
    if (!field) { CBaseEntity::KeyValue(data); return; }
    *field = std::atoi(data->szValue);
    data->fHandled = TRUE;
}

void CCSOLMountWeapon::Spawn()
{
    // 1114CAD0: movetype NONE, solid TRIGGER, model, size, spawn Z (when the
    // engine-extension state 1152F3D0 is not 3), then Restart (vt+20).
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario() || !scope.Current()) return;
    m_access = scope.EntityAccess();
    // Host adaptation: the CSO engine registers every weapon record itself;
    // here the map's seats register weapon_mountgun and precache its model.
    if (!CSOL_PrecacheMountgun())
    {
        ALERT(at_error, "CSOL: weapon_mountgun could not be registered for mount_weapon\n");
        UTIL_Remove(this);
        return;
    }
    PRECACHE_MODEL(const_cast<char*>(mg::WorldModel));
    pev->movetype = MOVETYPE_NONE;
    pev->solid = SOLID_TRIGGER;
    SET_MODEL(edict(), mg::WorldModel);
    UTIL_SetSize(pev, Vec(mg::Mins), Vec(mg::Maxs));
    // 1152F3D0 (engine extension 177) is not mapped; the host has only the
    // ordinary live-server branch.
    m_spawnZ = pev->origin.z;
    Restart();
}

void CCSOLMountWeapon::Restart()
{
    // 1114C9B0: Use = MountWeaponUse, bodygroup 0 = 0 (113F8A00), seat free,
    // then movetype NONE, origin.z = spawn Z and the seat size.
    SetUse(&CCSOLMountWeapon::MountWeaponUse);
    Body(0);
    m_player = nullptr;
    pev->movetype = MOVETYPE_NONE;
    pev->origin.z = m_spawnZ;
    UTIL_SetSize(pev, Vec(mg::Mins), Vec(mg::Maxs));
}

int CCSOLMountWeapon::ObjectCaps() { return mg::ObjectCaps; }

void CCSOLMountWeapon::Body(int value)
{
    // 113F8A00(group 0, value, 0, 0) -> GET_MODEL_PTR + SetBodygroup 113FADF0.
    ::SetBodygroup(GET_MODEL_PTR(edict()), pev, 0, value);
}

void CCSOLMountWeapon::MountgunReleased(CBasePlayer& player)
{
    // 1114B970: when the player has a seat, bodygroup 0 and seat free.
    if (m_player.Get<CBaseEntity>() != &player) return;
    Body(0);
    m_player = nullptr;
}

void CCSOLMountWeapon::MountWeaponUse(CBaseEntity* activator, CBaseEntity* caller, USE_TYPE type, float value)
{
    // 1114C230.
    if (value == mg::DropUseValue)
    {
        pev->movetype = MOVETYPE_TOSS;
        UTIL_SetSize(pev, Vec(mg::DropMins), Vec(mg::DropMaxs));
        return;
    }
    if (!activator || activator->Classify() != CLASS_PLAYER || m_player.Get<CBaseEntity>()) return;
    auto* player = dynamic_cast<CBasePlayer*>(activator);
    if (!player || (player->pev->button & IN_DUCK) || (player->pev->flags & FL_DUCKING) ||
        !(player->pev->flags & FL_ONGROUND)) return;
    // The mode-26 exception (player+0xEA8 bit 5) does not apply to mode 15.
    const Vector seat(pev->origin.x + 0.0f, pev->origin.y + 0.0f, pev->origin.z + mg::SeatHeight);
    for (int index = 1; index <= gpGlobals->maxClients; ++index)
    {
        auto* other = UTIL_PlayerByIndex(index);
        // 1152C520 / 11409720 are unmapped exclusions; the alive test vt+168
        // and the 4096 squared range are original.
        if (!other || other == player || !other->IsAlive()) continue;
        const Vector& at = other->pev->origin;
        const float dy = at.y - seat.y, dx = at.x - seat.x, dz = at.z - seat.z;
        if ((dy * dy + dx * dx) + dz * dz < mg::OccupiedRadiusSquared) return;
    }
    if (auto* active = player->m_pActiveItem)
    {
        // 114DB7B0 (CSO parry/action locks) has no host equivalent.
        if (!active->CanHolster()) return;
        active->Holster();
    }
    const EHANDLE self(this), user(player);
    m_player = user;
    auto* weapon = CSOL_GiveMountgun(*player, *this);
    if (self.Get<CBaseEntity>() != this || user.Get<CBaseEntity>() != player) return;
    if (!weapon) { m_player = nullptr; return; }
    player->pev->origin = seat;
    player->pev->velocity = g_vecZero;
    player->pev->effects |= EF_NOINTERP;
    Body(1);
    const auto runtime = CSOL_ScenarioRuntimeForAccess(m_access.get());
    if (runtime && runtime->session)
        runtime->session->Messages().SendMountWeapon(player->entindex(), m_minYaw, m_maxYaw, m_minPitch, m_maxPitch);
}

void CSOL_SendMountgunDismount(CBasePlayer& player)
{
    // 1114B970: MPToCL 74 is sent whether or not a seat was attached.
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario() || !scope.Current()) return;
    const auto runtime = CSOL_ScenarioRuntimeForAccess(scope.EntityAccess().get());
    if (runtime && runtime->session) runtime->session->Messages().SendDismountWeapon(player.entindex());
}

void CCSOLTriggerSpeed::Spawn()
{
    // 11527270: InitTrigger (1151FFE0, already the shared ReGameDLL trigger
    // setup including the CSO playerclip branch), then Touch = 11527420.
    InitTrigger();
    SetTouch(&CCSOLTriggerSpeed::SpeedTouch);
}

void CCSOLTriggerSpeed::SpeedTouch(CBaseEntity* other)
{
    // 11527420: players only (vt188). speed 0 calls vt1AC ResetMaxSpeed
    // (114E6DF0); otherwise player pev+240 maxspeed = pev+228 speed.
    if (!other || other->IsPlayer() == FALSE) return;
    const float speed = pev->speed;
    if (speed == 0.0f)
    {
        if (auto* player = dynamic_cast<CBasePlayer*>(other)) player->ResetMaxSpeed();
        return;
    }
    other->pev->maxspeed = speed;
}

void CCSOLZeCounter::KeyValue(KeyValueData* data)
{
    // 1147E2A0: "counter" atoi into a WORD, "label" ALLOC_STRING; any other
    // key is left unhandled without calling the base KeyValue.
    if (!std::strcmp(data->szKeyName, "counter"))
    {
        m_counter = static_cast<std::int16_t>(std::atoi(data->szValue));
        data->fHandled = TRUE;
    }
    else if (!std::strcmp(data->szKeyName, "label"))
    {
        m_label = ALLOC_STRING(data->szValue);
        data->fHandled = TRUE;
    }
    else data->fHandled = FALSE;
}

void CCSOLZeCounter::Spawn()
{
    // 11480050: Precache (base), solid TRIGGER, think null, Use = 114806E0,
    // then Restart.
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario() || !scope.Current()) return;
    m_access = scope.EntityAccess();
    Precache();
    // Host adaptation: the CSO client ships CZBECounterUI's background and
    // fonts; GoldSrc clients download them only for maps with this entity.
    PRECACHE_GENERIC(const_cast<char*>(csol::scenario::ze_counter::Background));
    PRECACHE_GENERIC(const_cast<char*>(csol::scenario::ze_counter::SchemePath));
    PRECACHE_GENERIC(const_cast<char*>(csol::scenario_hud::FontPath));
    pev->solid = SOLID_TRIGGER;
    SetThink(nullptr);
    SetUse(&CCSOLZeCounter::CounterUse);
    Restart();
}

void CCSOLZeCounter::Restart()
{
    // 1147F850: +B8 = 0, think null.
    m_left = 0;
    SetThink(nullptr);
}

bool CCSOLZeCounter::Send() const
{
    const auto runtime = CSOL_ScenarioRuntimeForAccess(m_access.get());
    const auto session = runtime ? runtime->session : nullptr;
    return session && session->Messages().SendZeCounter(STRING(m_label), m_left);
}

void CCSOLZeCounter::CounterUse(CBaseEntity*, CBaseEntity*, USE_TYPE, float)
{
    // 114806E0: only while rules+27C (IsGameStarted) and not rules+309
    // (m_bRoundTerminating): +B8 = counter, think in 1 s, MPToCL 65.
    if (!m_access || !m_access->Allowed() || !gpGlobals) return;
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario() || !scope.Current() || scope.EntityAccess() != m_access) return;
    auto* rules = dynamic_cast<CHalfLifeMultiplay*>(scope.Rules());
    if (!rules) { CSOL_RejectGameRules("ze_counter rules are unavailable"); return; }
    if (!rules->IsGameStarted() || rules->m_bRoundTerminating) return;
    m_left = m_counter;
    SetThink(&CCSOLZeCounter::CounterThink);
    pev->nextthink = gpGlobals->time + 1.0f;
    if (!Send()) CSOL_RejectGameRules("ze_counter message failed");
}

void CCSOLZeCounter::CounterThink()
{
    // 11480640: --(+B8); while positive, think in 1 s and resend.
    if (!m_access || !m_access->Allowed() || !gpGlobals) return;
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario() || !scope.Current() || scope.EntityAccess() != m_access) return;
    m_left = static_cast<std::int16_t>(m_left - 1);
    if (m_left > 0)
    {
        SetThink(&CCSOLZeCounter::CounterThink);
        pev->nextthink = gpGlobals->time + 1.0f;
        if (!Send()) CSOL_RejectGameRules("ze_counter message failed");
        return;
    }
    m_left = 0;
    SetThink(nullptr);
}

namespace
{
int g_particleEmitterMessage{};
}

void CCSOLParticleEmitter::KeyValue(KeyValueData* data)
{
    // 11494CB0: other keys are left to the entvars dispatcher.
    if (FStrEq(data->szKeyName, "group_id"))
    {
        m_group = static_cast<std::uint8_t>(std::atoi(data->szValue));
        data->fHandled = TRUE;
    }
    else if (FStrEq(data->szKeyName, "emit_counter"))
    {
        m_emitCounter = std::atoi(data->szValue);
        data->fHandled = TRUE;
    }
    else if (FStrEq(data->szKeyName, "follow"))
    {
        m_followName = ALLOC_STRING(data->szValue);
        data->fHandled = TRUE;
    }
}

void CCSOLParticleEmitter::Spawn()
{
    // 114971E0: Precache, solid NOT, effects 128 then 0, +D0/+B9/+CC = 0.
    // The +CC reset follows KeyValue, so the server copy of emit_counter is 0.
    Precache();
    pev->solid = SOLID_NOT;
    pev->effects = 0;
    m_on = 0;
    m_follow = 0;
    m_emitCounter = 0;
}

void CCSOLParticleEmitter::Precache()
{
    // 11495430: +BC = PRECACHE_MODEL(model). Host: the user message is
    // registered here, before any client of this map receives sign-on data.
    m_model = PRECACHE_MODEL(const_cast<char*>(STRING(pev->model)));
    if (!g_particleEmitterMessage) g_particleEmitterMessage = REG_USER_MSG("PEmitter", -1);
}

void CCSOLParticleEmitter::Resolve()
{
    // 11493B50: direction to the target, else own velocity; follow index.
    auto* target = UTIL_FindEntityByTargetname(nullptr, STRING(pev->target));
    m_direction = target ? target->pev->origin - pev->origin : pev->velocity;
    auto* follow = UTIL_FindEntityByTargetname(nullptr, STRING(m_followName));
    m_follow = follow ? static_cast<std::uint8_t>(ENTINDEX(follow->edict())) : 0;
}

void CCSOLParticleEmitter::Send() const
{
    // 114961B0(null): MSG_ALL short group, short follow, byte on, coords.
    if (!g_particleEmitterMessage) return;
    MESSAGE_BEGIN(MSG_ALL, g_particleEmitterMessage);
    WRITE_SHORT(m_group);
    WRITE_SHORT(m_follow);
    WRITE_BYTE(m_on);
    if (m_on == 1)
    {
        WRITE_COORD(m_direction.x);
        WRITE_COORD(m_direction.y);
        WRITE_COORD(m_direction.z);
    }
    MESSAGE_END();
}

void CCSOLParticleEmitter::Restart()
{
    // 11495BD0 (CSO CleanUpMap restarts particle_emitter every round).
    if (pev->spawnflags & 0x20)
    {
        m_on = 1;
        Resolve();
        Send();
        if (m_emitCounter >= 0) m_on = 0;
        return;
    }
    m_on = 0;
    Send();
}

void CCSOLParticleEmitter::Use(CBaseEntity*, CBaseEntity*, USE_TYPE type, float)
{
    // 11498E10: OFF -> 0, TOGGLE -> !on, otherwise 1; act only on change.
    const int on = type == USE_OFF ? 0 : (type != USE_TOGGLE || m_on == 0);
    if (m_on == on) return;
    m_on = on;
    Resolve();
    Send();
    if (m_emitCounter >= 0) m_on = 0;
}

void CCSOLParticleOff::KeyValue(KeyValueData* data)
{
    // 11494DB0: only "group_id"; every other key stays unhandled.
    if (!std::strcmp(data->szKeyName, "group_id"))
    {
        m_group = static_cast<std::uint8_t>(std::atoi(data->szValue));
        data->fHandled = TRUE;
    }
}

void CCSOLParticleOff::Precache()
{
    // Host: the original Spawn/Precache are empty; register the shared
    // PEmitter message before sign-on, as particle_emitter does.
    if (!g_particleEmitterMessage) g_particleEmitterMessage = REG_USER_MSG("PEmitter", -1);
}

void CCSOLParticleOff::Use(CBaseEntity*, CBaseEntity*, USE_TYPE, float)
{
    // 11498E70: switch the group off for every client.
    if (!g_particleEmitterMessage) return;
    MESSAGE_BEGIN(MSG_ALL, g_particleEmitterMessage);
    WRITE_SHORT(m_group);
    WRITE_SHORT(0);
    WRITE_BYTE(0);
    MESSAGE_END();
}
