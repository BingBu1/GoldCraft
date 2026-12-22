// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "scenario_teddy_meteor_effects.h"
#include "scenario_teddy_fireworks.h"
#include "scenario_teddy_reward.h"
#include "../core/game_rules_gate.h"
#include "../core/scenario_entity_lookup.h"
#include "../core/scenario_runtime.h"
#include "../core/scenario_session.h"
#include "../core/scenario_player_runtime.h"
#include "../../../scenario/bosses/revenant.hpp"
#include <bit>
#include <algorithm>
#include <xmmintrin.h>

#pragma clang fp contract(off)

namespace
{
auto Coordinates(const Vector& value) { return std::array{value.x, value.y, value.z}; }

// Preserve cvttss2si's defined integer-indefinite result for exceptional input;
// a C++ float-to-int cast would not define the original overflow/NaN behavior.
std::optional<csol::scenario::revenant::FireballOffset> GiftRange(const Vector& source,
    const Vector& target, float height)
{
    const float dz = target.z - source.z;
    const float absolute = std::bit_cast<float>(std::bit_cast<std::uint32_t>(dz) & 0x7fffffffu);
    const float truncated = static_cast<float>(_mm_cvtt_ss2si(_mm_set_ss(absolute)));
    if (!(height * 39.369998931884766f > truncated)) return {};
    const float dy = target.y - source.y, dx = target.x - source.x;
    const float square = dy * dy + dx * dx;
    if (!(38749.91796875f > square)) return {};
    return csol::scenario::revenant::FireballOffset{dx, dy, square};
}

class Effects final : public CSOLTeddyMeteorEffects
{
public:
    explicit Effects(const std::shared_ptr<CCSOLScenarioRuntime>& runtime)
        : m_runtime(runtime), m_session(runtime->session), m_players(runtime->players),
          m_access(m_session->Map().EntityAccess()) {}

    bool Current(const CCSOLScenarioSession& session) const override
    {
        if (!m_access || !m_access->Allowed() || m_session.get() != &session) return false;
        const auto runtime = m_runtime.lock();
        return runtime && !runtime->Closing() && runtime->session == m_session &&
            runtime->players == m_players && m_players && m_players->Active() &&
            session.Map().EntityAccess() == m_access;
    }
    bool Fireworks(const EHANDLE& gift, csol::scenario::ConfigError& error) override
    {
        const auto runtime = m_runtime.lock();
        return runtime && Current(*m_session) && CSOL_TeddyGiftFireworks(runtime, gift, error);
    }
    bool Reward(const Vector& origin, std::span<const int, 6> weapons,
        csol::scenario::ConfigError& error) override
    {
        const auto runtime = m_runtime.lock();
        return runtime && Current(*m_session) && CSOL_CreateTeddyRandomWeaponReward(runtime, origin, weapons, error);
    }
    bool Explode(const EHANDLE& gift, const EHANDLE& attacker, std::uint64_t attackerLease, float damage, float poison,
        float kickSide, float kickUp, float height, csol::scenario::ConfigError& error) override
    {
        CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(m_session.get()));
        const auto source = [&]() -> CCSOLTeddyGiftBox*
        {
            if (!sdk.Current() || !Current(*m_session)) return nullptr;
            auto* value = gift.Get<CCSOLTeddyGiftBox>();
            return value && !(value->pev->flags & FL_KILLME) ? value : nullptr;
        };
        if (!source() || !gpGlobals) return false;
        // Original MP109961B0 scans every native client, with no team or LOS gate.
        for (int slot = 1; slot <= gpGlobals->maxClients; ++slot)
        {
            auto* instance = CSOL_ScenarioPlayerEntity(slot, m_access);
            if (!source()) return false;
            auto* player = dynamic_cast<CBasePlayer*>(instance);
            if (!player || player->pev->deadflag != DEAD_NO) continue;
            const EHANDLE handle(player);
            const int spawns = player->m_iNumSpawns;
            const auto state = m_players->Find(handle);
            const auto serial = state ? state->nativeSpawnSerial : 0;
            const auto target = [&]() -> CBasePlayer*
            {
                if (!source()) return nullptr;
                auto* value = handle.Get<CBasePlayer>();
                if (value != player || !value || value->m_iNumSpawns != spawns) return nullptr;
                const auto current = m_players->Find(handle);
                return current == state && (!current || current->nativeSpawnSerial == serial) ? value : nullptr;
            };
            const auto offset = GiftRange(source()->pev->origin, player->pev->origin, height);
            if (!offset) continue;
            if (!m_session->Messages().SendTeddyGiftShake(player->edict()) || !source()) return false;
            player = target();
            if (!player) continue;
            auto* owner = attacker.Get<CBaseEntity>();
            if (auto* monster = dynamic_cast<CCSOLScenarioMonster*>(owner))
                if (monster->Pool() != &m_session->Monsters() || m_session->Monsters().Lease(*monster) != attackerLease)
                    owner = nullptr;
            // Host NULL-safe SDK/ReAPI adaptation retains the absent attacker.
            // It does not fabricate the box, the world, or a replacement player.
            player->TakeDamage(source()->pev, owner ? owner->pev : nullptr, damage, DMG_BURN);
            if (!source()) return false;
            player = target();
            if (!player) continue;
            const bool protectedNow = m_players->AnyProtectionActive(handle, gpGlobals->time);
            if (!source()) return false;
            if (!protectedNow)
            {
                const auto level = csol::scenario::poison::LevelByte(poison);
                if (!m_players->ApplyPoison(handle, level, 8, error) || !source()) return false;
                if (!target()) continue;
                if (!m_players->MarkPoisonScreen(handle, 0x4b))
                { error.message = "Teddy Gift poison screen state is unavailable"; return false; }
                if (!source()) return false;
            }
            player = target();
            if (!player) continue;
            // The original reads velocity after damage/poison and directly adds
            // its own impulse. Generic action or knockback masks do not gate it.
            const auto velocity = csol::scenario::revenant::FireballKnockback(*offset,
                Coordinates(player->pev->velocity), kickSide, kickUp);
            player->pev->velocity = Vector(velocity.data());
        }
        auto* entity = source();
        if (!entity) return false;
        const Vector origin = entity->pev->origin;
        if (!m_session->Messages().SendTeddyMeteorExplosion(Vector(origin.x, origin.y, origin.z + 20), origin,
            g_sModelIndexFireball3, 25) || !source()) return false;
        const float x = RANDOM_FLOAT(-64, 64) + origin.x; if (!source()) return false;
        const float y = RANDOM_FLOAT(-64, 64) + origin.y; if (!source()) return false;
        const float z = RANDOM_FLOAT(30, 35) + origin.z; if (!source()) return false;
        return m_session->Messages().SendTeddyMeteorExplosion(Vector(x, y, z), origin,
            g_sModelIndexFireball2, 30) && source();
    }
private:
    std::weak_ptr<CCSOLScenarioRuntime> m_runtime;
    std::shared_ptr<CCSOLScenarioSession> m_session;
    std::shared_ptr<CCSOLScenarioPlayerRuntime> m_players;
    std::shared_ptr<const CSOLScenarioEntityAccess> m_access;
};
}

std::shared_ptr<CSOLTeddyMeteorEffects> CSOL_CreateTeddyMeteorEffects(
    const std::shared_ptr<CCSOLScenarioRuntime>& runtime, csol::scenario::ConfigError& error)
{
    if (!runtime || runtime->Closing() || !runtime->session || !runtime->players || !runtime->players->Active())
    { error.message = "Teddy Meteor requires its actual map and player services"; return {}; }
    const auto models = runtime->session->Models().TeddyMeteorModelIndices();
    if (std::ranges::any_of(models, [](int value) { return value <= 0; }))
    { error.message = "Teddy Meteor and gift models were not prepared"; return {}; }
    auto result = std::make_shared<Effects>(runtime);
    return result->Current(*runtime->session) ? result : nullptr;
}
