// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "cbase.h"
#include "triggers.h"
#include "../../weapons/wpn_mountgun.h"

#include <cstdint>
#include <memory>

class CSOLScenarioEntityAccess;

// Second-season map entities (MP 39f962f3...). Evidence:
// docs/2026-11-10_实现-亡灵地狱火与眩晕机关-report.md (第 4 节).

// classname trigger_speed (export 1152A910, size 0x158, vtable 119F6420):
// CBaseTrigger with Spawn 11527270 = InitTrigger 1151FFE0 + Touch 11527420
// and the shared trigger KeyValue 115202C0; "speed" is the entvars field.
class CCSOLTriggerSpeed final : public CBaseTrigger
{
public:
    void Spawn() override;
    void EXPORT SpeedTouch(CBaseEntity* other);
};

// classname ze_counter (export 11481200, vtable 119D7478): a HUD countdown
// with no target. KeyValue 1147E2A0, Spawn 11480050, Restart 1147F850,
// Use 114806E0, Think 11480640.
class CCSOLZeCounter final : public CBaseEntity
{
public:
    void KeyValue(KeyValueData* data) override;
    void Spawn() override;
    void Restart() override;
    void EXPORT CounterUse(CBaseEntity* activator, CBaseEntity* caller, USE_TYPE type, float value);
    void EXPORT CounterThink();
private:
    bool Send() const;
    std::shared_ptr<const CSOLScenarioEntityAccess> m_access;
    std::int16_t m_counter{}; // +B0 "counter"
    string_t m_label{};       // +B4 "label"
    std::int16_t m_left{};    // +B8
};

// classname mount_weapon (export 1114CCF0, size 232, vtable 11945728, save
// name "CMountWeapon"): Spawn 1114CAD0, Restart 1114C9B0, KeyValue 1114C0F0,
// ObjectCaps 108F70D0 (38), Use = CMountWeapon::MountWeaponUse 1114C230.
class CCSOLMountWeapon final : public CBaseEntity, public CSOLMountgunSeat
{
public:
    void KeyValue(KeyValueData* data) override;
    void Spawn() override;
    void Restart() override;
    int ObjectCaps() override;
    void EXPORT MountWeaponUse(CBaseEntity* activator, CBaseEntity* caller, USE_TYPE type, float value);
    void MountgunReleased(CBasePlayer& player) override;
private:
    void Body(int value);
    std::shared_ptr<const CSOLScenarioEntityAccess> m_access;
    EHANDLE m_player;        // +D0
    int m_minYaw{};          // +D4 "min_yaw"
    int m_maxYaw{};          // +D8 "max_yaw"
    int m_minPitch{};        // +DC "min_pitch"
    int m_maxPitch{};        // +E0 "max_pitch"
    float m_spawnZ{};        // +E4
};

// classname particle_emitter (export 114998B0, size 216, vtable 119DE2D8,
// save name "CParticleEmitter"). Particles are created by the client from
// the BSP entity; the server only switches emitter groups on and off.
// KeyValue 11494CB0, Spawn 114971E0, Precache 11495430, Restart 11495BD0,
// Use 11498E10, resolve 11493B50, send 114961B0 (user message "PEmitter").
class CCSOLParticleEmitter final : public CBaseEntity
{
public:
    void KeyValue(KeyValueData* data) override;
    void Spawn() override;
    void Precache() override;
    void Restart() override;
    void Use(CBaseEntity* activator, CBaseEntity* caller, USE_TYPE type, float value) override;
private:
    void Resolve();
    void Send() const;
    std::uint8_t m_group{};    // +B8 "group_id"
    std::uint8_t m_follow{};   // +B9 follow entity index
    int m_model{};             // +BC
    Vector m_direction;        // +C0
    int m_emitCounter{};       // +CC "emit_counter"
    int m_on{};                // +D0
    string_t m_followName{};   // +D4 "follow"
};

// classname particle_off (export 11499940, vtable 119DE45C): KeyValue
// 11494DB0 ("group_id" byte +B0), ObjectCaps 107AF070 (8), Use 11498E70:
// MSG_ALL PEmitter {SHORT group, SHORT 0, BYTE 0}. Spawn/Precache/Restart
// are the empty base slots.
class CCSOLParticleOff final : public CBaseEntity
{
public:
    void KeyValue(KeyValueData* data) override;
    void Precache() override;
    void Spawn() override { Precache(); }
    int ObjectCaps() override { return FCAP_IMPULSE_USE; }
    void Use(CBaseEntity* activator, CBaseEntity* caller, USE_TYPE type, float value) override;
private:
    std::uint8_t m_group{}; // +B0 "group_id"
};
