// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../monsters/scenario_monster_factory.h"
#include "../../../scenario/bosses/boss_skills.hpp"
#include <memory>
#include <span>

class CCSOLScenarioRuntime;
class CCSOLScenarioSession;
struct CSOLTeddyMeteorState;
struct CSOLTeddyGiftState;
struct CSOLTeddyMeteorParameters
{
    float damage{}, kickSide{}, kickUp{};
};

// Concrete map-owned effects are required. The original gift's fireworks,
// damage and independent ground-weapon reward are distinct operations.
class CSOLTeddyMeteorEffects
{
public:
    virtual ~CSOLTeddyMeteorEffects() = default;
    // Side-effect-free owner query; it must not call an engine or plugin.
    virtual bool Current(const CCSOLScenarioSession&) const = 0;
    virtual bool Fireworks(const EHANDLE& gift, csol::scenario::ConfigError&) = 0;
    virtual bool Explode(const EHANDLE& gift, const EHANDLE& attacker,
        std::uint64_t attackerLease, float damage, float poison, float kickSide, float kickUp, float height,
        csol::scenario::ConfigError&) = 0;
    virtual bool Reward(const Vector& origin, std::span<const int, 6> weapons, csol::scenario::ConfigError&) = 0;
};

// MP CMeteor (1180953C), Spawn10998680, Think109975F0/10996600.
class CCSOLTeddyMeteor final : public CBaseAnimating
{
public:
    void Spawn() override;
    void OnDestroy() override;
    int Classify() override { return CLASS_NONE; } // MP10608050; sharing Inferno's Spawn does not share its classification.
    void MeteorThink();
    void ExplodeThink();
    static bool Create(const std::shared_ptr<CCSOLScenarioRuntime>& runtime,
        CSOLMonsterSpawnCall& creator, const Vector& minimum, const Vector& maximum,
        CSOLTeddyMeteorParameters parameters, std::shared_ptr<CSOLTeddyMeteorEffects> effects,
        csol::scenario::ConfigError& error);
private:
    friend struct CSOLTeddyMeteorState;
    std::shared_ptr<CSOLTeddyMeteorState> m_state;
};

// MP CTeddyBearGiftBox (118093B8), Spawn10998760, Think10997050,
// Touch109970A0. It is not the ground reward's weaponbox3 class.
class CCSOLTeddyGiftBox final : public CBaseEntity
{
public:
    void Spawn() override;
    void OnDestroy() override;
    int Classify() override { return 37; } // MP108F70E0; GiftTouch excludes this exact class.
    void GiftThink();
    void GiftTouch(CBaseEntity* other);
    static bool Create(const std::shared_ptr<CSOLTeddyMeteorState>& meteor, const Vector& origin,
        csol::scenario::ConfigError& error);
private:
    friend struct CSOLTeddyGiftState;
    std::shared_ptr<CSOLTeddyGiftState> m_state;
};
