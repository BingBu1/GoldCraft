// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../../../scenario/monsters/monster_appearances.hpp"
#include "../../../scenario/monsters/monster_attributes.hpp"
#include "../../../scenario/monsters/champions.hpp"

class CCSOLScenarioMonster;

struct CSOLZombieGibModels
{
    int flesh{};
    int skull{};
    int legBone{};
};

// Per-map model precache, owned by the scenario rules. Precache is called only
// in the engine's map loading phase. All paths use the game filesystem; this
// layer never opens an archive or depends on an external resource directory.
class CCSOLMonsterModels
{
public:
    // The elite type is synthesized from ZBS.json rather than the map CSV.
    // Include its appearance without inserting it into or mutating that table.
    bool Precache(const csol::scenario::MonsterTypeTable& types, csol::scenario::ConfigError& error,
        const csol::scenario::MonsterType* elite = nullptr,
        const csol::scenario::ChampionTable* champions = nullptr,
        bool (*sessionCheck)(const void*) = nullptr, const void* sessionContext = nullptr);
    bool Reset();
    bool Ready() const { return m_ready; }
    int ModelIndex(const csol::scenario::MonsterAppearance& appearance) const;
    CSOLZombieGibModels ZombieGibModels() const { return m_ready ? m_zombieGibs : CSOLZombieGibModels{}; }
    void EmitZombieGibSound(CCSOLScenarioMonster& monster) const;
    int OberonBlackHoleModelIndex() const { return m_ready ? m_oberonBlackHoleModel : 0; }
    // lightzb_bomb, lightzb_nukebomb and its shadow (109871C0 PrecacheOther order).
    std::array<int, 3> LightZombieBombModelIndices() const { return m_ready ? m_lightZombieBomb : std::array<int, 3>{}; }
    // concrete_gibs, ef_bear_attack and fire3 from MP10996D40.
    std::array<int, 3> TeddyGroundModelIndices() const { return m_ready ? m_teddyGround : std::array<int, 3>{}; }
    // GiftBox normal/Christmas models, then the Meteor carrier (109984F0).
    std::array<int, 3> TeddyMeteorModelIndices() const { return m_ready ? m_teddyMeteor : std::array<int, 3>{}; }
    // Sound is precached with the map's effective appearances. Empty sound
    // entries deliberately emit nothing; never precache from a death callback.
    bool EmitDeathSound(CCSOLScenarioMonster& monster,
        const csol::scenario::MonsterAppearance& appearance) const;

    // Apply to a newly acquired, inactive slot before behavior reset. Original
    // order is attributes -> health-summary callback -> model -> bounds. The
    // callback runs before the pool's engine-operation guard so SpawnCall can
    // resolve the inactive lease; model-table reentry remains excluded.
    // Position/angles,
    // animation and enabling damage/Think belong to the later behavior stage.
    // On engine callback failure the caller must abandon this spawn; existing
    // entity writes are not a transaction. Output is committed only on success.
    bool Apply(CCSOLScenarioMonster& monster, const csol::scenario::RoundMonsterDeltas& delta,
        csol::scenario::MonsterAttributes& output, csol::scenario::ConfigError& error,
        bool (*sessionCheck)(const void*) = nullptr, const void* sessionContext = nullptr,
        bool (*attributesApplied)(void*, csol::scenario::ConfigError&) = nullptr,
        void* attributesContext = nullptr);

private:
    std::array<int, csol::scenario::MonsterAppearanceCount> m_indices{};
    std::array<bool, csol::scenario::MonsterAppearanceCount> m_deathSounds{};
    int m_oberonBlackHoleModel{};
    CSOLZombieGibModels m_zombieGibs{};
    std::array<int, 3> m_lightZombieBomb{};
    std::array<int, 3> m_teddyGround{};
    std::array<int, 3> m_teddyMeteor{};
    bool m_ready{};
    bool m_busy{};
};
