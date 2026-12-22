// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../core/scenario_entity_access.h"
#include "../../../scenario/bosses/teddy_bear.hpp"
#include "scenario_tentacle_resources.h"
#include <array>
#include <memory>
#include <optional>

class CCSOLScenarioRuntime;
class CSOLMonsterSpawnCall;

// Configure 113E7630 arg7 (+0xC71). Only these two variants are reconstructed;
// 1/2/4/5/6 change model, Z band, team filter or expiry (113E9760/113E96F0).
inline constexpr int CSOLTentacleGeneric = 0; // models/tentacle.mdl, pierce sound (Dione SK14/15/16)
inline constexpr int CSOLTentacleCandy = 3;   // models/bear_candy.mdl, candy sound (TeddyBear)

struct CSOLTeddyTentacleResources
{
    std::array<int, 5> models{};
    int sound{}, pierceSound{};
    bool Ready() const;
};
// Call only from the map's validated resource-precache stage. This does not
// replace the shared model dependency/download gate.
bool CSOL_PrecacheTeddyTentacleResources(
    const std::shared_ptr<const CSOLScenarioEntityAccess>& access,
    CSOLTeddyTentacleResources& resources, csol::scenario::ConfigError& error);

// Required map-owned writers. Shared message registration and the private
// original MPToCL/50 screen consumer are integrated separately. No default
// implementation reports a missing writer as success. Identity queries must
// not invoke engine/plugin callbacks.
class CSOLTeddyTentacleEffects
{
public:
    virtual ~CSOLTeddyTentacleEffects() = default;
    virtual const CSOLScenarioEntityAccess* Access() const = 0;
    virtual bool Current() const = 0;
    virtual bool RedBloodEnabled() const = 0;
    virtual bool BloodScreen(edict_t* recipient) = 0; // MPToCL {BYTE 50}
    virtual bool Debris(const Vector& origin, int model, int count) = 0;
    virtual bool Shake(edict_t* recipient) = 0; // SHORT 4000/1000/0300
};

struct CSOLTeddyTentacleState;
class CCSOLTeddyTentacle final : public CBaseAnimating
{
public:
    void Spawn() override;
    void OnDestroy() override;
    void CandyThink();
    void CandyTouch(CBaseEntity* other);
    // 11408E50 + 113E7630(configuration, type) + optional 113E96F0(delay).
    // Dione SK16 configures without arming and arms every tentacle later.
    static bool Create(const std::shared_ptr<CCSOLScenarioRuntime>& runtime,
        CSOLMonsterSpawnCall& creator, const csol::scenario::teddy::CandyConfiguration& configuration,
        std::optional<float> delay, const CSOLTeddyTentacleResources& resources,
        const std::shared_ptr<CSOLTeddyTentacleEffects>& effects,
        csol::scenario::ConfigError& error, int type = CSOLTentacleCandy);
    // 113E96F0 on an existing tentacle (re-arms an activated one, as the original).
    bool Arm(float delay);
private:
    friend struct CSOLTeddyTentacleState;
    std::shared_ptr<CSOLTeddyTentacleState> m_state;
};
