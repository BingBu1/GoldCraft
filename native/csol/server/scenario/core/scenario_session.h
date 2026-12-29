// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "scenario_map.h"
#include "scenario_messages.h"
#include "scenario_music.h"
#include "scenario_boss_room.h"
#include "../monsters/scenario_monster_models.h"
#include "../monsters/scenario_monster_pool.h"
#include "scenario_navigation.h"
#include "scenario_breakable.h"
#include "scenario_wall_rewards.h"
#include "scenario_wall_upgrade.h"
#include "scenario_player_upgrades.h"
#include "scenario_equipment.h"
#include "../monsters/scenario_monster_rewards.h"
#include "../../weapons/scenario_weapon_state.h"
#include "../../../scenario/core/difficulty.hpp"
#include "../../../scenario/custom/weapon_mastery.hpp"
#include "../../../scenario/core/drop_items.hpp"
#include "../../../scenario/core/upgrade_tables.hpp"
#include "../../../scenario/core/announce.hpp"
#include "../../../scenario/core/damage_display_modes.hpp"
#include "../../../scenario/bosses/boss_skills.hpp"
#include "../../../scenario/monsters/elite.hpp"
#include "../../../scenario/monsters/champions.hpp"

enum class CSOLScenarioSessionState { Empty, Precached, Active, Failed };
enum class CSOLScenarioResourceScope { Selection, Combat };
struct CSOLScenarioPlayerRuntimeState;

// Prepared from this map's already loaded resources. Only Session can build
// and consume it; a retired map/round cannot install its pending selection.
class CCSOLScenarioReplaySettings
{
    friend class CCSOLScenarioSession;
    csol::scenario::DifficultyResources difficulty;
    csol::scenario::DropItemResources drops;
    std::shared_ptr<CCSOLScenarioWallRewards> walls;
    std::shared_ptr<CCSOLMonsterHitRewards> hits;
    std::shared_ptr<CCSOLScenarioPlayers> players;
    std::shared_ptr<const CSOLScenarioEntityAccess> access;
    std::uint64_t round{};
    float experienceRatio{}, joinLevelRatio{};
    bool consumed{};
    std::optional<CCSOLScenarioMap::ChaosReplay> chaos;
public:
    std::size_t StartRound() const { return chaos ? static_cast<std::size_t>(chaos->Start().room) : 0; }
};

// Owned by the selected GameRules. Precache must run after g_pGameRules has
// been assigned, while the engine still permits model precaching. In
// particular, spawning the pool from the rules constructor would make
// DispatchSpawn call the previous rules through g_pGameRules.
class CCSOLScenarioSession
{
public:
    ~CCSOLScenarioSession();
    bool Precache(csol::scenario::RulesProfile profile, std::string_view mapName, std::uint16_t difficulty = 1,
        CSOLScenarioResourceScope scope = CSOLScenarioResourceScope::Combat);
    // Called after ServerActivate has populated the classname hash table.
    bool Activate();
    bool BindWallPlayers(std::shared_ptr<CCSOLScenarioWallPlayers> players);
    bool BindWallUpgradeServices(std::shared_ptr<CCSOLWallUpgradeServices> services);
    // Original first-player manager initialization and per-recipient sync.
    bool InitializeWallUpgradePlayer(CBasePlayer& player);
    // Called after the formal round clock broadcast, before player respawns.
    bool AdvanceWallUpgradeRound();
    bool WallUpgradeParticipation(const EHANDLE& player, std::uint8_t& value) const;
    std::shared_ptr<CCSOLScenarioWallUpgrade> WallUpgrade() const { return m_wallUpgrade; }
    bool BindUpgradeServices(std::shared_ptr<CCSOLScenarioUpgradeServices> services);
    bool BindEquipmentServices(CCSOLScenarioEquipment::CapEvent capEvent);
    bool PrepareEquippedPlayer(CBasePlayer& player, int classId, std::uint8_t feature,
        bool elevenLevelLimit, csol::scenario::EquipmentLoadout loadout);
    bool PreparePlayer(CBasePlayer& player, int classId, std::uint8_t feature, bool elevenLevelLimit);
    void RemovePlayer(const EHANDLE& player);
    // Formal round startup after the rules have reset the previous round and
    // loaded champion types. Continuation uses its separate original path.
    bool BeginRound(std::size_t roundIndex, float now, float freezeTime,
        csol::scenario::TriggerWaveEvents& events);
    std::unique_ptr<CCSOLScenarioReplaySettings> PrepareReplaySettings(std::uint16_t difficulty,
        csol::scenario::ConfigError& error) const;
    // Gameplay calls after cancelling old deaths and returning every pool slot.
    bool CommitReplaySettings(CCSOLScenarioReplaySettings& settings, float now);
    // Irrevocable engine notification. This never waits for a callback and
    // never clears borrowed tables. OnDestroy can still unregister entities.
    void RevokeEntityAccess() { m_map.RevokeEntityAccess(); }
    // Orderly cleanup while the map is live, or after the engine has finished
    // all OnDestroy callbacks. Busy owners retain their borrowed type records.
    bool Deactivate();
    bool Busy() const { return m_busy || m_map.Busy() || m_monsters.TeardownBusy() || m_walls.Busy(); }

    CSOLScenarioSessionState State() const { return m_state; }
    CSOLScenarioResourceScope ResourceScope() const { return m_scope; }
    const csol::scenario::ResourceError& Error() const { return m_error; }
    CCSOLScenarioMap& Map() { return m_map; }
    const CCSOLScenarioMap& Map() const { return m_map; }
    CCSOLMonsterPool& Monsters() { return m_monsters; }
    CCSOLBossRoomCache& BossRooms() { return m_bossRooms; }
    CCSOLMonsterModels& Models() { return m_models; }
    const CCSOLScenarioMessages& Messages() const { return m_messages; }
    std::shared_ptr<CCSOLScenarioMusic> Music() const { return m_music; }
    unsigned short SmokeEvent() const { return m_smokeEvent; }
    unsigned short ZombieBombEvent() const { return m_zombieBombEvent; }
    const csol::scenario::DifficultyResources& Difficulty() const { return m_difficulty; }
    float JoinLevelRatio() const { return m_joinLevelRatio; }
    const csol::scenario::ChampionTable& Champions() const { return m_champions; }
    // Original first-map schedules use absolute engine time. An explicit host
    // replay starts a new challenge clock without resetting gpGlobals->time.
    float ChallengeTimeOrigin() const { return m_challengeTimeOrigin; }
    const csol::scenario::DropItemTable& DropRules() const { return m_dropItems.Rules(); }
    std::shared_ptr<const CCSOLMonsterNavigation> Navigation() const { return m_navigation; }
    std::shared_ptr<const CCSOLScenarioNavigation> ScenarioNavigation() const { return m_navigation; }
    CCSOLScenarioWalls& Walls() { return m_walls; }
    std::shared_ptr<CCSOLScenarioWallRewards> WallRewards() const { return m_wallRewards; }
    std::shared_ptr<const csol::scenario::UpgradeTables> Upgrades() const { return m_upgrades.Snapshot(); }
    std::shared_ptr<const csol::scenario::EquipmentTables> Equipment() const { return m_equipmentResources.Snapshot(); }
    std::shared_ptr<const csol::scenario::ClassModTable> ClassMods() const { return m_classMods.Snapshot(); }
    std::shared_ptr<const csol::scenario::ClassModPresetTable> ClassModPresets() const { return m_classModPresets.Snapshot(); }
    std::shared_ptr<CCSOLScenarioPlayers> Players() const { return m_players; }
    std::shared_ptr<CCSOLScenarioEquipment> EquipmentState() const { return m_equipment; }
    std::shared_ptr<CCSOLMonsterHitRewards> HitRewards() const { return m_hitRewards; }
    std::shared_ptr<csol::scenario::custom::RefundCap> DamageRefunds() const { return m_damageRefunds; }
    std::optional<csol::scenario::custom::RefundPlayer> DamageRefundPlayer(unsigned slot,
        const std::shared_ptr<const CSOLScenarioPlayerRuntimeState>& registration);
    csol::scenario::custom::WeaponMastery* Mastery() const
    {
        return m_state == CSOLScenarioSessionState::Active && m_map.EntityAccessAllowed()
            ? m_mastery.get() : nullptr;
    }
    std::shared_ptr<CCSOLScenarioWeaponState> Weapons() const { return m_weapons; }
    std::shared_ptr<const csol::scenario::AnnounceTable> Announcements() const { return m_announcements.Snapshot(); }
    std::shared_ptr<const csol::scenario::DamageDisplayModes> DamageDisplayModes() const { return m_damageDisplayModes.Snapshot(); }
    std::shared_ptr<csol::scenario::BossSkills> BossSkills() const { return m_bossSkills.Snapshot(); }
    std::shared_ptr<const csol::scenario::EliteSettings> EliteSettings() const { return m_eliteSettings.Snapshot(); }

private:
    bool Fail(csol::scenario::ResourceError error);
    bool InitializeWallUpgradeMachine();
    bool ResetWallUpgradeChallenge();
    void ClearWallUpgrade();

    // The pool is destroyed first, before the map's borrowed type table.
    CCSOLScenarioMap m_map;
    CCSOLBossRoomCache m_bossRooms;
    csol::scenario::DifficultyResources m_difficulty;
    csol::scenario::ChampionTable m_champions;
    csol::scenario::DropItemResources m_dropItems;
    csol::scenario::UpgradeResources m_upgrades;
    csol::scenario::EquipmentResources m_equipmentResources;
    csol::scenario::ClassModResources m_classMods;
    csol::scenario::ClassModPresetResources m_classModPresets;
    csol::scenario::AnnounceResources m_announcements;
    csol::scenario::DamageDisplayModeResources m_damageDisplayModes;
    csol::scenario::BossSkillResources m_bossSkills;
    csol::scenario::EliteResources m_eliteSettings;
    CCSOLMonsterModels m_models;
    CCSOLScenarioMessages m_messages;
    std::shared_ptr<CCSOLScenarioMusic> m_music;
    unsigned short m_smokeEvent{};
    unsigned short m_zombieBombEvent{};
    std::shared_ptr<CCSOLScenarioNavigation> m_navigation;
    CCSOLScenarioWalls m_walls;
    std::shared_ptr<CCSOLScenarioWallRewards> m_wallRewards;
    std::shared_ptr<CCSOLWallUpgradeServices> m_wallUpgradeServices;
    std::shared_ptr<CCSOLScenarioWallUpgrade> m_wallUpgrade;
    EHANDLE m_wallUpgradeMachine;
    struct WallParticipant { EHANDLE player; int userid{}; std::uint8_t rounds{}; };
    std::array<WallParticipant, 33> m_wallParticipants{};
    std::optional<std::uint64_t> m_wallParticipationRound;
    bool m_wallUpgradeInitialized{};
    std::shared_ptr<CCSOLScenarioPlayers> m_players;
    std::shared_ptr<CCSOLScenarioUpgradeServices> m_upgradeServices;
    std::shared_ptr<CCSOLScenarioEquipment> m_equipment;
    std::shared_ptr<CCSOLMonsterHitRewards> m_hitRewards;
    std::shared_ptr<csol::scenario::custom::RefundCap> m_damageRefunds;
    std::unique_ptr<csol::scenario::custom::WeaponMastery> m_mastery;
    struct RefundRegistration { std::weak_ptr<const CSOLScenarioPlayerRuntimeState> owner; std::uint64_t token{}; };
    std::array<RefundRegistration, csol::scenario::custom::RefundCap::PlayerCount> m_refundPlayers;
    std::uint64_t m_nextRefundPlayer{};
    std::shared_ptr<CCSOLScenarioWeaponState> m_weapons;
    std::uint64_t m_nextPlayerGeneration{};
    float m_experienceRatio{}, m_joinLevelRatio{};
    float m_challengeTimeOrigin{};
    CCSOLMonsterPool m_monsters;
    csol::scenario::ResourceError m_error;
    CSOLScenarioSessionState m_state{CSOLScenarioSessionState::Empty};
    CSOLScenarioResourceScope m_scope{CSOLScenarioResourceScope::Combat};
    bool m_busy{};
};
