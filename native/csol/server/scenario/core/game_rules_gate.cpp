// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "../../weapons/ammo_registry.h"
#include "game_rules_gate.h"
#include "../../custom/body_stains.h"
#include "scenario_chapter_carry.h"
#include "human_kick.h"
#include "../../custom/gameplay_settings.h"
#include "../../custom/weapon_mastery.h"
#include "../../custom/loot_coin_storage.h"
#include "../../custom/action_stamina.h"
#include "../../ammo_enchant.h"
#include "../../ammo_enchant_effects.h"
#include "../../custom/challenge_environment.h"
#include "../../../scenario/custom/challenge_cycle.hpp"
#include "../../../scenario/custom/phase_snapshot.hpp"
#include "../../../scenario/custom/phase_art.hpp"
#include "../../game_mode.h"
#include "scenario_session.h"
#include "scenario_gameplay.h"
#include "scenario_map_vote.h"
#include "scenario_player_runtime.h"
#include "scenario_playerclip.h"
#include "../special/siren_head.h"
#include "../special/raid.h"
#include "../../scenario_active_skill.h"
#include "../../scenario_character_skills/host.hpp"
#include "../../scenario_character_skills/effects.hpp"
#include "../../scenario_character_skills/host_notifications.hpp"
#include "../../scenario_character_skills/elite_manager.hpp"
#include "../monsters/scenario_elite_services.h"
#include "../../scenario_character_skills/elite_visuals.hpp"
#include "scenario_money.h"
#include "scenario_recovery_notice.h"
#include "scenario_drops.h"
#ifdef GOLDCRAFT_POSTGRES
#include "scenario_item_bridge.h"
#include "scenario_inventory_capacity.h"
#endif
#include "scenario_entity_lookup.h"
#include "scenario_runtime.h"
#include "scenario_death_services.h"
#include "scenario_wall_upgrade_services.h"
#include "../monsters/scenario_monster_services.h"
#include "../monsters/scenario_monster_damage.h"
#include "scenario_wave_services.h"
#include "scenario_breakable.h"
#include "scenario_grenade_blockers.h"
#include "scenario_trigger.h"
#include "../../weapons/scenario_weapon_state.h"
#include "../../weapons/wpn_mountgun.h"
#include "../../weapons/wpn_cannon.h"
#include "../../weapons/guest_cof_host.hpp"
#include "../../weapons/wpn_scenario_arms.h"
#include "../../weapons/wpn_soulreaperex.h"
#include "../../weapons/wpn_k3.h"
#include "../../weapons/wpn_melee.h"
#include "../../weapons/melee_purchase.h"
#include "../../buy_menu.h"
#include "../../weapons/knife_selection.h"
#include "../../weapons/weapon_slots.h"
#include "../../weapons/weapons.h"
#include "../../../weapons/k3.hpp"
#include "../../../weapons/melee_identity.hpp"
#include <list>
#include <vector>
#include "../../characters.h"
#include "../../../scenario/core/round_settings.hpp"
#include "../../../scenario/core/round_clock.hpp"
#include "../../../scenario/core/automatic_respawn.hpp"
#include "../../../scenario/core/continuation.hpp"
#include "../../../scenario/core/map_catalog.hpp"
#include "../../../scenario/core/classic_survival.hpp"
#include "../../../scenario/core/classic_maps.hpp"
#include "../../../scenario/core/player_defense.hpp"
#include "interface.h"
#include "../../../../include/goldcraft/csol_scenario_admin_api.hpp"
#include "../../room_worker.hpp"

#include <array>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <bit>

CCSOLScenarioRuntime::CCSOLScenarioRuntime() : session(std::make_shared<CCSOLScenarioSession>()) {}
CCSOLScenarioRuntime::CCSOLScenarioRuntime(csol::scenario::RulesProfile profile)
    : session(std::make_shared<CCSOLScenarioSession>()), m_rulesProfile(profile) {}

void CCSOLScenarioRuntime::SetArchiveRoot(std::string directory)
{
    if (m_closing) return;
    m_archiveRoot = directory.empty() ? std::string{} : std::filesystem::absolute(directory).lexically_normal().string();
}

bool CCSOLScenarioRuntime::SetClearPointProtection(bool enabled)
{
    const auto owner = players;
    const auto mapSession = session;
    if (m_closing || !mapSession || !owner || !owner->Active()) return false;
    CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(mapSession.get()));
    if (!sdk.Scenario() || !sdk.Current()) return false;
    // CSO does not refresh players or targets when the global value matches.
    if (owner->ClearPointProtectionEnabled() == enabled) return true;
    const auto access = mapSession->Map().EntityAccess();
    const auto generation = m_generation;
    const auto round = mapSession->Map().RoundGeneration();
    const auto operation = owner->ClearPointProtectionRevision() + 1;
    const auto current = [&]()
    {
        return sdk.Current() && !m_closing && m_generation == generation && session == mapSession && players == owner &&
            access->Allowed() && mapSession->Map().EntityAccess() == access &&
            mapSession->Map().RoundGeneration() == round && owner->Active() &&
            owner->ClearPointProtectionRevision() == operation;
    };
    if (!owner->SetPlayerClearPointProtection(enabled) || !current()) return false;
    CBaseEntity* entity{};
    while (true)
    {
        // Resolve only after the player-effects phase, including entities
        // created or changed by callbacks during that phase.
        const auto found = CSOL_LookupScenarioEntity(entity, "zbstarget", access);
        if (!current() || !found.valid) return false;
        entity = found.entity;
        if (!entity) return true;
        auto* target = dynamic_cast<CCSOLScenarioTarget*>(entity);
        if (!target || !target->ValidConfiguration() || (target->pev->flags & FL_KILLME)) return false;
        target->SetClearPointProtection(enabled);
    }
}

void CCSOLScenarioRuntime::RequestClose()
{
    if (!m_closing) csol::scenario::enchant::Close(*this);
    if (environment) environment->Revoke();
    // No callbacks: retire owned render references while edicts still belong
    // to this map. Once access is revoked, finalization only drops records.
    if (!m_closing && players) players->ReleaseProtectionState();
    if (!m_closing && eliteManager) eliteManager->Invalidate();
    if (!m_closing && eliteServices) eliteServices->Invalidate();
    if (!m_closing && session) csol::scenario::skills::ResetEliteVisuals(*session);
    // Revoke even when a previous close is still waiting for its callers.
    CSOL_RetireBreakableGrenadeMap(session->Map().EntityAccess());
    session->RevokeEntityAccess();
    if (m_closing) return;
    m_closing = true;
    ++m_generation;
}

bool CCSOLScenarioRuntime::ReadyForArchive() const
{
    return m_closing && !m_operations && session && !session->Busy() &&
        !session->Monsters().RegisteredCount() && (!gameplay || !gameplay->Busy()) &&
        (!drops || (!drops->Busy() && !drops->RegisteredCount()));
}

bool CCSOLScenarioRuntime::TryFinalize()
{
    if (m_finalized) return true;
    if (m_finalizing || !ReadyForArchive()) return false;
    if (std::chrono::steady_clock::now() < m_archiveRetry) return false;
    m_finalizing = true;
    struct FinalizingScope { bool& flag; ~FinalizingScope() { flag = false; } } scope{m_finalizing};
    try
    {
        if (!m_shutdownPrepared)
        {
            if (environment) environment->Restore();
            if (!m_archiveMap)
            {
                const auto* tables = session->Map().Tables();
                m_archiveMap = tables ? CSOLScenarioArchiveMap{tables->mapName, tables->mapId} : CSOLScenarioArchiveMap{};
            }
            if (drops) drops->Deactivate();
            // Retire components before taking the immutable snapshot. Their
            // last callbacks must not append values after successful storage.
            if (players) players->Invalidate();
            if (gameplay && !gameplay->Deactivate()) return false;
            if (!ReadyForArchive()) return false;
            gameplay.reset();
            eliteManager.reset();
            eliteServices.reset();
            playerClips.reset();
            waveEvents.reset();
            monsterServices.reset();
            monsterDamageServices.reset();
            recoveryNotice.reset();
            if (!session->Deactivate()) return false;
            if (!ReadyForArchive()) return false;
            m_shutdownPrepared = true;
        }
        // No old edict is read from here. Save local values before releasing
        // their owners. Unknown rewards retain their pending status on disk.
        if (!m_archiveSaved)
        {
            const auto now = std::chrono::steady_clock::now();
            std::string error;
            if (!CSOL_ArchiveScenarioShutdown(*this, m_archiveRoot, m_archiveDirectory, error))
            {
                m_archiveRetry = now + std::chrono::seconds(5);
                if (error != m_archiveError)
                {
                    m_archiveError = std::move(error);
                    ALERT(at_console, "[CSOL] Retaining scenario records: %s\n", m_archiveError.c_str());
                }
                return false;
            }
            m_archiveSaved = true;
            m_archiveError.clear();
        }
        deathServices.reset();
        wallUpgradeServices.reset();
        drops.reset();
        players.reset();
        m_finalized = true;
        return true;
    }
    catch (...)
    {
        // No lifecycle allocation failure may escape an SDK retirement edge.
        // All unarchived values remain owned; a later collector can retry.
        m_archiveRetry = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        return false;
    }
}

struct CSOLScenarioRulesRecord
{
    CGameRules* rules{};
    std::shared_ptr<CCSOLScenarioRuntime> runtime;
    bool retired{}, deleting{};
};

namespace
{
std::array<char, 256> rejection{};
std::list<std::shared_ptr<CSOLScenarioRulesRecord>> scenarioRules;
std::shared_ptr<CSOLScenarioRulesRecord> entityRules;
std::size_t sdkDepth{};
bool collectingRules{};
std::uint64_t worldSerial{};
CSOLScenarioWorldScope* installingWorld{};

std::shared_ptr<CSOLScenarioRulesRecord> FindScenarioRules(const CGameRules* rules)
{
    if (!rules) return {};
    for (const auto& record : scenarioRules)
        if (record->rules == rules) return record;
    return {};
}

// Keep the real multiplayer layout: CSGameRules() and ReAPI use it directly.
// A failed map must not execute the ordinary round/auto-changelevel machinery.
class CCSOLRejectedRules : public CHalfLifeMultiplay
{
public:
    CCSOLRejectedRules()
    {
        m_bGameOver = true;
        m_bGameStarted = false;
        m_bFreezePeriod = TRUE;
        m_bRoundTerminating = true;
    }
    void Think() override {}
    const char* GetGameDescription() override { return "GoldCraft - map unavailable"; }
    BOOL ClientConnected(edict_t*, const char*, const char*, char* reason) override
    {
        Q_strncpy(reason, CSOL_RulesRejectionReason(), 128);
        reason[127] = '\0';
        return FALSE;
    }
    void PlayerSpawn(CBasePlayer* player) override { CSOL_HoldRejectedPlayer(*player); }
    void PlayerThink(CBasePlayer* player) override { CSOL_HoldRejectedPlayer(*player); }
    BOOL FPlayerCanRespawn(CBasePlayer*) override { return FALSE; }
    BOOL FPlayerCanTakeDamage(CBasePlayer*, CBaseEntity*) override { return FALSE; }
    BOOL CanHavePlayerItem(CBasePlayer*, CBasePlayerItem*) override { return FALSE; }
    BOOL CanHaveItem(CBasePlayer*, CItem*) override { return FALSE; }
    BOOL CanHaveAmmo(CBasePlayer*, const char*, int) override { return FALSE; }
    void CheckWinConditions() override {}
    void RestartRound() override {}
    void GoToIntermission() override {}
    void ChangeLevel() override {}
};

// Keep the multiplayer layout and ReAPI wrappers. Their original functions
// dispatch to the scenario methods below, without running CS elimination,
// team balancing or the stock cleanup-before-respawn restart sequence.
class CCSOLScenarioRules final : public CHalfLifeMultiplay, public csol::scenario::TriggerWaveEvents
{
public:
    enum class Phase { Loading, Selecting, Waiting, Starting, Playing, Advancing, Completing, Failed, Complete, FreePlay, Retry };
    explicit CCSOLScenarioRules(csol::scenario::RulesProfile profile)
        : m_runtime(std::make_shared<CCSOLScenarioRuntime>(profile))
    {
        m_bGameOver = false;
        m_bGameStarted = false;
        m_bFreezePeriod = TRUE;
        m_bRoundTerminating = false;
        // Options::v1C4 returns the authoritative room's initial money
        // (HW +39A u16), not a revival price or a player's current balance.
        m_runtime->room.moneyOption = csol::scenario::InitialMoney;
    }
    const char* GetGameDescription() override { return "GoldCraft - Zombie Scenario"; }
    std::shared_ptr<const CSOLScenarioEntityAccess> EntityAccess() const { return m_runtime->session->Map().EntityAccess(); }
    bool HasCharacterClass(int classId) const
    {
        if (!SelectionReady()) return false;
        const auto upgrades = m_runtime->session->Upgrades();
        return upgrades && upgrades->classes.Find(classId);
    }
    std::shared_ptr<CCSOLScenarioRuntime> Runtime() const { return m_runtime; }
    bool ConsumablesPrepared() const { return Ready() && m_itemsPrepared && !m_bRoundTerminating; }
#ifdef GOLDCRAFT_POSTGRES
    // Only the main thread allocates a rules object. Its serial is different
    // even when a replacement map starts at the same round and engine time.
    inline static std::uint64_t s_inventoryMap{};
    const std::uint64_t m_inventoryMap{++s_inventoryMap};
    float m_inventoryPoll{};
    std::array<float, MAX_CLIENTS+1> m_nextItemHint{};
    bool m_resuming{};
    using Item = csol::scenario::consumables::Item;
    using ItemEffect = csol::scenario::consumables::Effect;
    using ItemResult = csol::scenario::consumables::Applied;
    using ItemSnapshot = csol::scenario::consumables::HostSnapshot;

    // Keep the engine lookup/Steam approval boundary outside SDK Read and
    // Prepare. Normal frames do no inventory SQL once the four counts arrive.
    void SyncItems(CBasePlayer& player, bool replay)
    {
        namespace loot = csol::scenario::loot;
        auto* items = loot::Items();
        if (!items || !Ready() || player.m_iTeam != CT || player.has_disconnected ||
            player.m_bJustConnected || (player.pev->flags & (FL_PROXY | FL_FAKECLIENT))) return;
        const auto slot = loot::BindItems(player, EntityAccess());
        if (!slot || !Ready() || loot::Items() != items) return;
        if (replay) items->Replay(slot);
        if (Ready() && loot::Items() == items && !items->Loaded(slot)) items->Refresh(slot);
    }

    bool ReadItems(unsigned slot, ItemSnapshot& out) const
    {
        namespace loot = csol::scenario::loot;
        if (!Ready() || !gpGlobals || !slot || slot > MAX_CLIENTS || m_replaySettings) return false;
        CBasePlayer* player{};
        const auto owner = loot::BoundOwner(slot, player);
        if (!owner || !player || player->m_iTeam != CT || player->m_bJustConnected ||
            player->m_iJoiningState != JOINED) return false;
        const EHANDLE handle(player);
        const auto session = m_runtime->session;
        const auto state = m_runtime->players->Find(handle);
        const auto* tables = session->Map().Tables();
        const auto round = session->Map().RoundGeneration();
        if (!round || !tables || !state) return false;
        out = {};
        out.entity = player;
        out.runtime = m_runtime;
        auto& value = out.value;
        value.stamp = {*owner, m_inventoryMap, round};
        value.now = gpGlobals->time;
        value.team = player->m_iTeam;
        value.deadflag = player->pev->deadflag;
        value.health = player->pev->health;
        value.maximumHealth = state->profile.weaponEffectsBlocked21F2 ?
            state->specialRecoveryMaximum.value_or(0.0f) : player->pev->max_health;
        value.scenario = true;
        value.subtype = tables->scenarioType;
        value.option1C4 = m_runtime->room.moneyOption.value_or(-1);
        value.terminating = m_bRoundTerminating || m_phase != Phase::Playing ||
            m_restarting || m_completing || m_applyingFinish || m_resuming;
        value.useItemsEnabled = !value.terminating && ConsumablesPrepared();
        if (m_phase == Phase::Retry && !m_restarting && !m_resuming)
        {
            value.retryPhase = m_continuation.OfferedPhase();
            value.retriesRemaining = m_continuation.Remaining();
        }
        const auto& life = m_respawns[slot];
        // Late selection arms the same clock at selection time. Its stale
        // native m_fDeadTime must not shorten or extend the paid R window.
        value.deathTime = life.clock.Started();
        value.deathThinkAllowed = !value.terminating && m_aliveCt > 0 &&
            player->m_iMenu != Menu_ChooseAppearance && player->pev->iuser1 != 0 &&
            life.player.Get<CBasePlayer>() == player && life.round == round &&
            life.userid == owner->userid && life.spawns == player->m_iNumSpawns && life.clock.Armed();
        value.respawnClockEnabled = IsGameStarted();
        const auto players = session->Players();
        const auto upgrades = players ? players->Upgrades(handle) : nullptr;
        if (const auto* progress = upgrades ? upgrades->State() : nullptr)
            value.baseTotalLevel = progress->level;
        csol::scenario::ConfigError error;
        if (session->Difficulty().Classic())
        {
            // 101F6360 / 101F69C0: fixed respawn deadline and a shared
            // recovery deadline. No Ver2 level or addon modifies these.
            value.classic = true;
            value.cooldown.difficultyColumn7 = 1;
            value.maximumHealth = player->pev->max_health;
            return true;
        }
        if (!session->Difficulty().Parameter(15, 6, value.difficultyColumn6, error) ||
            !session->Difficulty().Parameter(15, 7, value.cooldown.difficultyColumn7, error)) return false;
        // MP 107AA390: component12 level > 1 adds (level-1) * "<key>Add".
        // The account-only modifiers 16/17/18 are separate optional inputs.
        const auto& levels = state->profile.equipment.addonLevels;
        if (!levels.empty())
        {
            const auto equipment = session->Equipment();
            for (int type : {17, 18})
            {
                const auto level = levels.find(type);
                if (level == levels.end() || level->second <= 0) continue;
                if (!equipment || equipment->addons.size() <= static_cast<std::size_t>(type)) return false;
                const auto& addon = equipment->addons[type];
                const bool recovery = type == 17;
                float amount = addon.Parameter(recovery ? "CoolTime" : "Percent");
                if (level->second > 1)
                    amount += float(level->second - 1) * addon.Parameter(recovery ? "CoolTimeAdd" : "PercentAdd");
                if (recovery) value.cooldown.recoverySecondsReduction = amount;
                else value.cooldown.revivalAbilityResult = ((100.0f - amount) / 100.0f) *
                    (180.0f * value.cooldown.difficultyColumn7);
            }
        }
        return true;
    }

    bool PrepareItem(const ItemEffect& effect) const
    {
        ItemSnapshot snapshot;
        if (!csol::scenario::loot::ItemsOnline() || !ReadItems(effect.stamp.owner.slot, snapshot) ||
            snapshot.value.stamp != effect.stamp || m_respawning || m_completing ||
            m_applyingFinish || m_restarting || m_resuming || m_adminMapVote != AdminMapVote::Idle ||
            m_mapVoteStarted || m_iSpawnPointCount_CT <= 0) return false;
        const auto& value = snapshot.value;
        if (effect.item == Item::Retry)
            return value.retryPhase && effect.retryPhase == value.retryPhase && m_aliveCt == 0 &&
                value.retriesRemaining != 0 && value.deadflag != DEAD_NO;
        return effect.item == Item::Revival && value.deathThinkAllowed && value.deadflag == DEAD_DEAD &&
            !value.terminating && !m_automaticSpawn.Get();
    }

    ItemResult SpendRevival(const ItemEffect& effect)
    {
        namespace loot = csol::scenario::loot;
        const unsigned index = effect.stamp.owner.slot;
        ItemSnapshot snapshot;
        if (!PrepareItem(effect) || !ReadItems(index, snapshot) || snapshot.value.stamp != effect.stamp)
            return ItemResult::Declined;
        auto& player = *snapshot.entity;
        const EHANDLE handle(&player);
        const auto& life = m_respawns[index];
        const auto generation = life.clock.Generation();
        const auto access = EntityAccess();
        const auto current = [&]()
        {
            if (!Ready() || !access->Allowed() || EntityAccess() != access ||
                handle.Get<CBasePlayer>() != &player || m_runtime->session->Map().RoundGeneration() != effect.stamp.round ||
                m_phase != Phase::Playing || m_bRoundTerminating || m_replaySettings) return false;
            CBasePlayer* same{};
            return loot::BoundOwner(index, same) == effect.stamp.owner && same == &player &&
                player.pev->deadflag == DEAD_DEAD && life.clock.Armed() && life.clock.Generation() == generation;
        };
        struct Permit
        {
            CCSOLScenarioRules& rules;
            ~Permit()
            {
                rules.m_respawning = false;
                rules.m_automaticSpawn = static_cast<CBaseEntity*>(nullptr);
                rules.m_automaticSpawnRound = rules.m_automaticSpawnLife = 0;
            }
        } permit{*this};
        m_respawning = true;
        if (!RefreshRevivalTeam() || !current() || !Spawnable(player) || !current()) return ItemResult::Declined;
        m_automaticSpawn = handle;
        m_automaticSpawnRound = effect.stamp.round;
        m_automaticSpawnLife = generation;
        if (!FPlayerCanRespawn(&player) || !current() || m_automaticSpawnLife != generation ||
            !RefreshRevivalTeam() || !current()) return ItemResult::Declined;
        // Native RoundRespawn consumes this permit, exits observer, calls
        // the actual equipment/HP pipeline, clears button and nextthink.
        player.RoundRespawn();
        if (!Ready() || !access->Allowed() || EntityAccess() != access ||
            handle.Get<CBasePlayer>() != &player || player.pev->deadflag != DEAD_NO ||
            player.pev->health <= 0 || m_runtime->session->Map().RoundGeneration() != effect.stamp.round ||
            loot::BindItems(player, access) != index) return ItemResult::Indeterminate;
        CBasePlayer* same{};
        const auto after = loot::BoundOwner(index, same);
        const auto& before = effect.stamp.owner;
        return after && same == &player && after->account == before.account && after->userid == before.userid &&
            after->connection == before.connection && after->life != before.life ?
            ItemResult::Yes : ItemResult::Indeterminate;
    }

    bool HasRetry(CBasePlayer& player)
    {
        namespace loot = csol::scenario::loot;
        auto* items = loot::Items();
        if (!items || !loot::ItemsOnline() || !Ready() || player.m_iTeam != CT ||
            player.pev->deadflag == DEAD_NO || player.m_iJoiningState != JOINED) return false;
        const auto slot = loot::BindItems(player, EntityAccess());
        std::int64_t count{};
        return slot && Ready() && items == loot::Items() && items->Count(slot, Item::Retry, count) && count > 0;
    }

    bool BeginRetry()
    {
        if (!csol::scenario::loot::ItemsOnline() || m_continuation.Active() ||
            m_continuation.Remaining() == 0) return false;
        const auto* tables = m_runtime->session->Map().Tables();
        if (!tables || tables->scenarioType == 5) return false;
        const int subtype = tables->scenarioType;
        bool eligible{};
        ForPlayers([&](CBasePlayer& player) { if (!eligible) eligible = HasRetry(player); });
        if (!Ready() || m_phase != Phase::Playing || m_aliveCt != 0 ||
            !m_continuation.Begin(gpGlobals->time, subtype, eligible)) return false;
        m_phase = Phase::Retry;
        m_completionLocked = true;
        m_iNumTerroristWins = 1;
        m_bRoundTerminating = true;
        m_flRestartRoundTime = 0;
        const auto messages = m_runtime->session->Messages();
        if (!messages.SendRoundOutcome(false) && Ready())
            CSOL_RejectGameRules("Scenario retry outcome could not be sent.");
        return true;
    }

    ItemResult SpendRetry(const ItemEffect& effect)
    {
        ItemSnapshot snapshot;
        if (!PrepareItem(effect) || !ReadItems(effect.stamp.owner.slot, snapshot) ||
            snapshot.value.stamp != effect.stamp || m_displayRound >= 255 ||
            !m_continuation.Accept(effect.retryPhase, gpGlobals->time)) return ItemResult::Declined;
        const auto session = m_runtime->session;
        const auto current = [&]()
        {
            return Ready() && m_phase == Phase::Retry && m_runtime->session == session &&
                session->Map().RoundGeneration() == effect.stamp.round && !m_replaySettings;
        };
        const auto messages = session->Messages();
        const int round = static_cast<int>(m_displayRound + 1);
        snapshot.entity->AddAccount(32000, RT_NONE, true);
        if (!current() || !messages.SendRetryCountdown(-1) || !current() ||
            !messages.SendRetryAnnouncement(effect.stamp.owner.slot, round) || !current() ||
            !PublishRetryBudget() || !current()) return ItemResult::Indeterminate;
        return ItemResult::Yes;
    }

    void ResumeRetry()
    {
        if (!Ready() || m_phase != Phase::Retry || m_replaySettings || m_resuming) return;
        const auto session = m_runtime->session;
        const auto* tables = session->Map().Tables();
        if (!tables) return;
        m_iNumTerroristWins = 0;
        if (tables->scenarioType == 3)
        {
            // MP 1138197F uses the full restart virtual only for subtype 3.
            RestartRound();
            return;
        }
        const auto round = session->Map().RoundGeneration();
        const auto access = EntityAccess();
        struct Resume
        {
            bool& flag;
            ~Resume() { flag = false; }
        } resume{m_resuming};
        m_resuming = true;
        m_phase = Phase::Playing;
        m_completionLocked = false;
        m_bRoundTerminating = false;
        m_iRoundWinStatus = WINSTATUS_NONE;
        m_flRestartRoundTime = 0;
        const auto current = [&]()
        {
            return Ready() && m_phase == Phase::Playing && m_runtime->session == session &&
                session->Map().RoundGeneration() == round && access->Allowed() &&
                EntityAccess() == access && !m_replaySettings;
        };
        // Re-enter only the native player lifecycle. Keep the current
        // room, TRG state, live entities, elapsed time and wave cursor.
        ForPlayers([&](CBasePlayer& player)
        {
            const EHANDLE handle(&player);
            if (!current() || !Spawnable(player) || !current() || handle.Get<CBasePlayer>() != &player ||
                !PreparePlayer(player) || !current() || handle.Get<CBasePlayer>() != &player) return;
            player.m_iNumSpawns = 0;
            player.m_bTeamChanged = false;
            player.RoundRespawn();
        });
        if (!current()) return;
        for (const char* name : {"zs_follower", "zs_follower_trigger"})
        {
            CBaseEntity* previous{};
            while (current())
            {
                auto* entity = CSOL_FindScenarioEntity(previous, name, access);
                if (!entity || !current() || entity == previous) break;
                const EHANDLE retained(entity);
                entity->Restart();
                if (!current() || retained.Get<CBaseEntity>() != entity) break;
                previous = entity;
            }
        }
        if (!current()) return;
        ForPlayers([&](CBasePlayer& player)
        {
            if (!current() || player.m_iTeam != CT || player.pev->deadflag != DEAD_NO || player.has_disconnected)
                return;
            const EHANDLE handle(&player);
            if (!CSOL_RefillRetryAmmo(player, access) || !current() || handle.Get<CBasePlayer>() != &player) return;
            const int capacity = CSOL_PlayerArmorCapacity(&player);
            if (current() && handle.Get<CBasePlayer>() == &player && !player.has_disconnected &&
                player.pev->deadflag == DEAD_NO)
            {
                player.pev->armorvalue = float(capacity);
                player.m_iKevlar = ARMOR_VESTHELM;
            }
        });
        if (current()) RefreshRevivalTeam();
    }

    void UpdateRetry()
    {
        if (m_phase != Phase::Retry || !Ready()) return;
        namespace loot = csol::scenario::loot;
        const auto session = m_runtime->session;
        const auto round = session->Map().RoundGeneration();
        const auto* items = loot::Items();
        const auto pending = items && loot::ItemsOnline() &&
            items->RetryPending(m_inventoryMap, round, m_continuation.OfferedPhase());
        const auto step = m_continuation.Tick(gpGlobals->time, pending);
        if (step.resume) { ResumeRetry(); return; }
        if (!step.offer) return;
        const auto messages = session->Messages();
        const auto current = [&]()
        {
            return Ready() && m_phase == Phase::Retry && m_runtime->session == session &&
                session->Map().RoundGeneration() == round && !m_replaySettings;
        };
        if (!messages.SendRetryCountdown(*step.offer))
        {
            if (current()) CSOL_RejectGameRules("Scenario retry countdown could not be sent.");
            return;
        }
        if (step.hint && current()) ForPlayers([&](CBasePlayer& player)
        {
            const EHANDLE handle(&player);
            if (current() && HasRetry(player) && current() && handle.Get<CBasePlayer>() == &player)
                messages.SendRevivalHint(player.edict(), true);
        });
        if (step.expired && current())
        {
            m_phase = Phase::Completing;
            TerminateRound(1.5f, WINSTATUS_TERRORISTS);
        }
    }
#endif
    bool PublishPlayerClips(CBasePlayer* player = nullptr)
    {
        CSOLScenarioSdkScope scope(this);
        const auto runtime = m_runtime;
        const auto session = runtime->session;
        const auto clips = runtime->playerClips;
        if (!scope.Current() || !SelectionReady() || !clips) return false;
        const EHANDLE recipient(player);
        const bool sent = clips->Update(session->Messages(), player ? player->edict() : nullptr, player != nullptr);
        if (!scope.Current() || m_runtime != runtime || runtime->session != session ||
            runtime->playerClips != clips || (player && recipient.Get<CBaseEntity>() != player)) return false;
        if (!sent) CSOL_RejectGameRules("Scenario playerclip state could not be published.");
        return sent;
    }
    bool PublishRoundClock(CBasePlayer* player = nullptr)
    {
        if (!Ready() || !gpGlobals) return false;
        const auto snapshot = m_roundClock.Snapshot(gpGlobals->time);
        if (!snapshot) return true;
        const auto runtime = m_runtime;
        const auto session = runtime->session;
        const auto round = session->Map().RoundGeneration();
        const EHANDLE recipient(player);
        if (player && (!player->pev || player->has_disconnected ||
            (player->pev->flags & (FL_KILLME | FL_DORMANT)))) return false;
        const bool sent = session->Messages().SendRoundClock(snapshot->round, snapshot->total,
            snapshot->elapsed, player ? player->edict() : nullptr);
        return Ready() && m_runtime == runtime && runtime->session == session &&
            session->Map().RoundGeneration() == round &&
            (!player || recipient.Get<CBasePlayer>() == player) && sent;
    }
    bool PublishRetryBudget(CBasePlayer* player = nullptr)
    {
        if (!Ready()) return false;
        if (m_continuation.Initial() == -2) return true;
        const auto session = m_runtime->session;
        const auto access = session->Map().EntityAccess();
        const auto round = session->Map().RoundGeneration();
        const EHANDLE recipient(player);
        const bool sent = session->Messages().SendRetryBudget(m_continuation.Remaining(),
            m_continuation.Initial(), player ? player->edict() : nullptr);
        return Ready() && m_runtime->session == session && access->Allowed() &&
            session->Map().EntityAccess() == access && session->Map().RoundGeneration() == round &&
            (!player || recipient.Get<CBasePlayer>() == player) && sent;
    }
    bool PublishTeamKills(CBasePlayer* player = nullptr)
    {
        if (!Ready() || !gpGlobals || !std::isfinite(gpGlobals->time)) return false;
        const float now = gpGlobals->time;
        if (!player && now <= m_teamKillsNext) return true;
        const auto session = m_runtime->session;
        const auto access = session->Map().EntityAccess();
        const auto round = session->Map().RoundGeneration();
        const EHANDLE recipient(player);
        const auto current = [&]()
        {
            return Ready() && m_runtime->session == session && access->Allowed() &&
                session->Map().EntityAccess() == access && session->Map().RoundGeneration() == round &&
                (!player || recipient.Get<CBasePlayer>() == player);
        };
        if (!player) m_teamKillsNext = now + 0.2f;
        for (int team = 1; team <= 2; ++team)
        {
            const auto count = session->Map().TeamMonsterKills(team);
            if (!player && m_teamKillsSent[team - 1] == count) continue;
            const bool sent = session->Messages().SendTeamMonsterKills(team, count,
                player ? player->edict() : nullptr);
            if (!current()) return false;
            if (!sent)
            {
                CSOL_RejectGameRules("Scenario team monster kills could not be published.");
                return false;
            }
            if (!player) m_teamKillsSent[team - 1] = count;
        }
        return true;
    }
    void Precache()
    {
        if (!OwnsRules()) return;
        m_timeSettings = CSOL_CustomSettings();
        if (!m_timeSettings || !CSOL_ReadTimeCycleControls(m_timeControls) ||
            !m_timeCycle.Configure(m_timeControls.duration))
        {
            CSOL_RejectGameRules("Scenario custom challenge clock configuration is invalid.");
            return;
        }
        m_timeMessage = REG_USER_MSG(csol::scenario::custom::PhaseMessage,
            static_cast<int>(csol::scenario::custom::PhaseMessageSize));
        if (!OwnsRules()) return;
        if (m_timeMessage < 64 || m_timeMessage > 255)
        {
            CSOL_RejectGameRules("Scenario custom time message registration failed.");
            return;
        }
        // Cold preparation permits an in-map CVAR/menu enable. Missing
        // optional resources leave disabled maps playable and activation
        // unavailable; no disk work or message registration occurs on enable.
        const auto* atlas = csol::scenario::custom::NightAnimationAtlas;
        const int atlasBytes = g_engfuncs.pfnGetFileSize ? GET_FILE_SIZE(atlas) : -1;
        if (!OwnsRules()) return;
        if (atlasBytes > 0)
        {
            const auto environment = std::make_shared<CCSOLChallengeEnvironment>();
            const bool environmentReady = environment->Precache(*m_timeSettings);
            if (!OwnsRules()) return;
            if (environmentReady)
            {
                PRECACHE_GENERIC(atlas);
                if (!OwnsRules()) return;
                m_runtime->environment = environment;
                m_timePrepared = true;
            }
        }
        if (m_timeControls.enabled && !m_timePrepared)
        {
            CSOL_RejectGameRules("Scenario time resources or matching engine lightstyle service are unavailable.");
            return;
        }
        const auto profile = m_runtime->RuleProfile();
        if (!profile || !csol::scenario::OriginalServiceMode(*profile))
        {
            CSOL_RejectGameRules("Scenario rules profile is missing or unsupported.");
            return;
        }
        CSOL_ResetScenarioMapVote();
        csol::scenario::enchant::Precache();
        if (!OwnsRules()) return;
        const bool voteResourcesReady = CSOL_PrecacheScenarioMapVote();
        if (!OwnsRules()) return;
        if (!voteResourcesReady && g_engfuncs.pfnAlertMessage)
            ALERT(at_console, "[CSOL] Map-vote presentation unavailable; completion will retain the map.\n");
        if (!OwnsRules()) return;
        if (g_engfuncs.pfnGetGameDir)
        {
            char directory[512]{};
            GET_GAME_DIR(directory);
            directory[sizeof(directory) - 1] = '\0';
            if (!OwnsRules()) return;
            m_runtime->SetArchiveRoot(directory);
        }
        if (!m_runtime->monsterDamageServices)
            m_runtime->monsterDamageServices = std::make_shared<CCSOLScenarioDamageServices>(m_runtime);
        if (!m_runtime->waveEvents)
            m_runtime->waveEvents = std::make_shared<CCSOLScenarioWaveServices>(m_runtime, m_runtime->session);
        m_boundWaveEvents = m_runtime->waveEvents;
        std::uint16_t difficulty{};
        if (!CSOL_RequestedScenarioDifficulty(difficulty))
        {
            CSOL_RejectGameRules("Invalid csol_scenario_difficulty; expected a positive integer row.");
            return;
        }
        if (!CSOL_RequestedScenarioShortFinalDelay(m_shortFinalDelay))
        {
            CSOL_RejectGameRules("Invalid csol_scenario_short_final_delay; expected 0 or 1.");
            return;
        }
        const auto scope = m_runtime->monsterDamageServices && m_runtime->waveEvents ? CSOLScenarioResourceScope::Combat :
            CSOLScenarioResourceScope::Selection;
        if (!m_runtime->session->Precache(*profile, STRING(gpGlobals->mapname), difficulty, scope))
        {
            FailSession();
            return;
        }
        if (!OwnsRules()) return;
        csol::scenario::ConfigError settingsError;
        const auto* tables = m_runtime->session->Map().Tables();
        if (!tables || !csol::scenario::ReadRewardRound(tables->rounds, m_rewardRound, settingsError))
        {
            CSOL_RejectGameRules("Scenario reward-round metadata is unavailable.");
            return;
        }
        // A shared Runtime already exists here. Its concrete death service
        // resolves Players dynamically after Activate; never capture null in
        // the constructor or guess map IDs before resource loading.
        m_runtime->deathServices = std::make_shared<CCSOLScenarioDeathServices>(m_runtime);
        m_runtime->monsterServices = std::make_shared<CCSOLScenarioMonsterServices>(m_runtime,
            m_runtime->session, m_runtime->deathServices);
        // Golden plans are combat resources. An unsupported nonempty plan
        // must not reject a map which currently enables selection only.
        if (scope != CSOLScenarioResourceScope::Combat) return;
        csol::scenario::ConfigError skillError;
        if (!csol::scenario::skills::PrecacheSkillHost(m_runtime->session, skillError))
        {
            if (OwnsRules() && g_engfuncs.pfnAlertMessage)
                ALERT(at_console, "[CSOL] Character skills disabled: %s\n", skillError.message.empty() ?
                    "character skill resources are unavailable" : skillError.message.c_str());
        }
        if (!OwnsRules()) return;
        csol::scenario::ConfigError eliteVisualError;
        const bool eliteVisualsReady = csol::scenario::skills::PrecacheEliteVisuals(
            m_runtime->session, eliteVisualError);
        if (!OwnsRules()) return;
        if (!eliteVisualsReady)
        {
            CSOL_RejectGameRules(eliteVisualError.message.empty() ?
                "Scenario elite visuals could not be precached." : eliteVisualError.message.c_str());
            return;
        }
        m_runtime->recoveryNotice = std::make_shared<CCSOLScenarioRecoveryNotice>(m_runtime);
        const auto deaths = m_runtime->deathServices;
        csol::scenario::ResourceError error;
        const bool loaded = deaths->Precache({g_engfuncs.pfnLoadFileForMe, g_engfuncs.pfnFreeFile}, error);
        if (!OwnsRules()) return;
        if (!loaded)
        {
            CSOL_RejectGameRules(error.detail.message.empty() ? "Scenario death resources are unavailable." :
                error.detail.message.c_str());
            return;
        }
        if (!deaths->Golden().Diagnostic().empty())
            ALERT(at_console, "[CSOL] Golden JSON parse error; fresh empty plan retained: %s\n",
                deaths->Golden().Diagnostic().c_str());
        if (!OwnsRules()) return;
        csol::scenario::ConfigError assemblyError;
        if (!m_runtime->monsterServices->Assemble(m_runtime->monsterDamageServices, assemblyError) && OwnsRules())
            CSOL_RejectGameRules(assemblyError.message.empty() ? "Scenario monster services could not assemble." :
                assemblyError.message.c_str());
        if (OwnsRules()) m_boundGameplay = m_runtime->gameplay;
    }
    bool Activate()
    {
        if (!OwnsRules() || CSOL_RulesRejected()) return false;
        if (!m_runtime->session->Activate())
        {
            FailSession();
            return false;
        }
        if (!OwnsRules()) return false;
        const auto clips = std::make_shared<CCSOLScenarioPlayerClips>(EntityAccess());
        m_runtime->playerClips = clips;
        if (!clips->Collect(m_runtime->session->Messages()))
        {
            if (OwnsRules()) CSOL_RejectGameRules("Scenario playerclip collection is unavailable.");
            return false;
        }
        if (!OwnsRules()) return false;
        m_runtime->players = std::make_shared<CCSOLScenarioPlayerRuntime>(m_runtime->session);
        m_runtime->eliteManager = std::make_shared<CCSOLScenarioEliteManager>(m_runtime);
        if (m_runtime->session->ResourceScope() == CSOLScenarioResourceScope::Combat)
        {
            const auto settings = m_runtime->session->EliteSettings();
            if (!settings)
            {
                CSOL_RejectGameRules("Scenario elite settings were not loaded during precache.");
                return false;
            }
            m_runtime->eliteServices = std::make_shared<CCSOLScenarioEliteServices>(m_runtime, settings);
        }
        if (!m_runtime->players->Activate())
        {
            if (OwnsRules()) CSOL_RejectGameRules(m_runtime->players->Error().message.c_str());
            return false;
        }
        if (!OwnsRules()) return false;
        if (m_runtime->session->ResourceScope() == CSOLScenarioResourceScope::Combat)
        {
            m_runtime->wallUpgradeServices = std::make_shared<CCSOLScenarioWallUpgradeServices>(m_runtime);
            if (!m_runtime->session->BindWallUpgradeServices(m_runtime->wallUpgradeServices))
            {
                CSOL_RejectGameRules("Scenario wall upgrade services could not bind.");
                return false;
            }
        }
        m_runtime->drops = std::make_shared<CCSOLScenarioDrops>(m_runtime->session, m_runtime->players);
        if (!m_runtime->drops->Activate())
        {
            if (OwnsRules()) CSOL_RejectGameRules("Scenario drop owner could not activate.");
            return false;
        }
        if (!OwnsRules()) return false;
        const auto* initialTables = m_runtime->session->Map().Tables();
        if (initialTables && initialTables->scenarioType == 4)
        {
            // MP1141239D initializes the route on the first player, not during
            // world activation. Do not sample zbs_rrr_set before server.cfg or
            // advertise capacity for an unselected physical room.
            m_iSpawnPointCount_CT = m_iSpawnPointCount_Terrorist = 0;
        }
        else if (!UpdateSpawnCapacity(0)) return false;
        // A valid map can accept team/character selection before combat is
        // installed. Keep that state explicit: it cannot start a round or
        // respawn a combatant, and never claims that the map is playable.
        if (!m_runtime->gameplay || !m_runtime->waveEvents)
        {
            if (m_runtime->gameplay || m_runtime->session->ResourceScope() == CSOLScenarioResourceScope::Combat)
            {
                CSOL_RejectGameRules("Scenario combat services are only partially installed.");
                return false;
            }
            m_phase = Phase::Selecting;
            m_bGameStarted = false;
            m_bFreezePeriod = TRUE;
            m_bRoundTerminating = false;
            m_flRestartRoundTime = 0;
            ALERT(at_console, "[CSOL] Scenario character selection ready: CT capacity %d; combat unavailable.\n",
                m_iSpawnPointCount_CT);
            return true;
        }
        if (!m_runtime->gameplay->Activate()) return FailGameplay();
        csol::scenario::enchant::Activate(*m_runtime);
        if (!OwnsRules()) return false;
        m_phase = Phase::Waiting;
        m_bGameOver = false;
        m_bGameStarted = false;
        m_bRoundTerminating = false;
        m_flRestartRoundTime = 0;
        return true;
    }
    void InitHUD(CBasePlayer* player) override
    {
        CSOLScenarioSdkScope scope(this);
        const EHANDLE handle(player);
        CHalfLifeMultiplay::InitHUD(player);
        if (!scope.Current() || !player || handle.Get<CBaseEntity>() != player) return;
        csol::scenario::enchant::Join(*player);
        if (!scope.Current() || handle.Get<CBaseEntity>() != player) return;
        if (m_runtime->session->ResourceScope() == CSOLScenarioResourceScope::Combat)
        {
            const bool initialized = m_runtime->session->InitializeWallUpgradePlayer(*player);
            if (!scope.Current() || handle.Get<CBaseEntity>() != player) return;
            if (!initialized)
            {
                if (!m_runtime->session->Error().detail.message.empty()) FailSession();
                return;
            }
        }
        const auto music = m_runtime->session->Music();
        if (music) music->Replay(*player);
        if (!scope.Current() || !player || handle.Get<CBaseEntity>()!=player) return;
        if (!PublishCustomTime(player) && scope.Current())
            CSOL_RejectGameRules("Scenario custom time could not be replayed to joining player.");
        if (!scope.Current() || !player || handle.Get<CBaseEntity>() != player) return;
        if (m_runtime->environment && !m_runtime->environment->Replay(m_runtime, *player) && scope.Current())
            CSOL_RejectGameRules("Scenario environment could not be replayed to joining player.");
    }
    void ServerDeactivate() override
    {
        CSOLScenarioSdkScope scope(this);
        CSOL_ResetScenarioMapVote();
        m_runtime->RequestClose();
        // No resource destruction inside a callback. The engine does not wait
        // for gameplay to unwind before beginning its private-data frees.
        CHalfLifeMultiplay::ServerDeactivate();
    }
    void ScenarioThink()
    {
        if (!SelectionReady() || m_completing || m_restarting || m_applyingFinish) return;
        csol::scenario::enchant::Frame(*m_runtime);
        if (!SelectionReady()) return;
        CSOL_UpdateGameplayBodyStains();
        if (const auto session = m_runtime->session) CSOL_FlushMonsterStains(session->Messages());
        if (!SelectionReady()) return;
        if (m_replaySettings && Ready() && !m_runtime->gameplay->Busy())
        {
            m_adminMapVote = AdminMapVote::Idle;
            CSOL_CancelScenarioMapVote();
            CSOL_UpdateScenarioMapVote();
            if (!Ready()) return;
            m_mapVoteStarted = false;
            // Never reset pooled entities inside the AMXX/menu callback that
            // submitted this request. Keep the native ReAPI restart wrapper.
            RestartRound();
            return;
        }
        if (!UpdateAdminMapVote()) return;
        if (!PublishPlayerClips()) return;
        m_VoiceGameMgr.Update(gpGlobals->frametime);
        if (!Ready()) return;
        // MP114BFD30 opens root+214 one second before the ordinary mode15
        // preparation ends. It remains latched even though thaw resets the
        // native round-start time; a new round explicitly clears it below.
        if (!m_itemsPrepared && m_phase == Phase::Playing && IsGameStarted() &&
            !m_bRoundTerminating && std::isfinite(gpGlobals->time) && gpGlobals->time >= m_freezeUntil - 1.0f)
            m_itemsPrepared = true;
#ifdef GOLDCRAFT_POSTGRES
        if (csol::scenario::loot::Items() && Ready() && gpGlobals->time >= m_inventoryPoll)
        {
            m_inventoryPoll = gpGlobals->time + 2.0f;
            ForPlayers([&](CBasePlayer& player) { SyncItems(player, false); });
            if (!Ready()) return;
        }
#endif
        CheckWinConditions();
        if (!Ready()) return;
#ifdef GOLDCRAFT_POSTGRES
        UpdateRetry();
        if (!Ready()) return;
#endif
        if (!UpdateCustomTime()) return;
        // The movement owner captures its policy during the map's resource
        // preparation. It advances before the scenario gameplay manager.
        csol::scenario::ConfigError movementError;
        const bool movementUpdated = CSOL_TickStandaloneMovementFrame(m_runtime, movementError);
        if (!Ready()) return;
        if (!movementUpdated)
        {
            CSOL_RejectGameRules(movementError.message.empty() ? "Standalone movement frame lost its current owner." : movementError.message.c_str());
            return;
        }
        // MP runs the manager (including a due end-round drain batch) before
        // testing final-result and ordinary restart deadlines. Do not discard
        // that final batch by immediately rebuilding the next round here.
        if (m_phase == Phase::Playing || m_phase == Phase::Advancing || m_phase == Phase::Completing ||
            m_phase == Phase::FreePlay)
        {
            if (!m_runtime->gameplay->Update(*this, gpGlobals->time, m_aliveCt, *this))
            {
                FailGameplay();
                return;
            }
            if (!Ready()) return;
        }
        if (const auto drops = m_runtime->drops)
        {
            drops->UpdateSupplies(m_phase == Phase::Playing && IsGameStarted() &&
                !m_bFreezePeriod && !m_bRoundTerminating);
            if (!Ready()) return;
        }
        if (!PublishTeamKills()) return;
        CheckSurvivalTimeout();
        if (!Ready()) return;
        // ReAPI callbacks may schedule a new round. Enter its normal wrapper,
        // not this method recursively from a wave/trigger callback.
        if (m_flRestartRoundTime > 0 && gpGlobals->time >= m_flRestartRoundTime)
        {
            if (m_phase == Phase::Starting || m_phase == Phase::Advancing)
            {
                RestartRound();
                return;
            }
            if (m_phase == Phase::Completing)
            {
                if (m_adminMapVote == AdminMapVote::Idle) ApplyFinishPolicy();
                return;
            }
        }
        if (!Ready() || (m_phase != Phase::Playing && m_phase != Phase::Advancing &&
            m_phase != Phase::Completing)) return;
        // MP's manager runs before thawing the rules. A freeze ending this
        // frame therefore produces its first wave tick on the following one.
        if (!m_bRoundTerminating && m_bFreezePeriod && gpGlobals->time >= m_freezeUntil)
        {
            const auto runtime = m_runtime;
            const auto session = runtime->session;
            const auto access = session->Map().EntityAccess();
            const auto round = session->Map().RoundGeneration();
            const auto current = [&]()
            {
                return Ready() && m_runtime == runtime && runtime->session == session && access->Allowed() &&
                    session->Map().EntityAccess() == access && session->Map().RoundGeneration() == round &&
                    !m_bRoundTerminating && !m_bFreezePeriod;
            };
            m_bFreezePeriod = FALSE;
            m_fRoundStartTime = m_fRoundStartTimeReal = gpGlobals->time;
            m_musicCountdown.Thaw(gpGlobals->time);
            // MP11382771 leaves subtype0's metadata duration intact; subtype1
            // has no survival deadline. Preparation is not part of 180 seconds.
            m_iRoundTimeSecs = session->Map().Tables()->scenarioType == 0 ? m_iRoundTime : 0;
            ForPlayers([&](CBasePlayer& player)
            {
                if (!current()) return;
                const EHANDLE handle(&player);
                const bool spawnable = Spawnable(player);
                if (!current() || handle.Get<CBaseEntity>() != &player || !spawnable) return;
                player.m_bCanShoot = true;
                player.ResetMaxSpeed();
                if (!current() || handle.Get<CBaseEntity>() != &player) return;
                player.SyncRoundTimer();
            });
        }
        if (!UpdateCustomTime()) return;
        UpdateMusic();
    }
    bool TimeCycleReady() const
    {
        if (!Ready() || !m_timePrepared) return false;
        const auto music = m_runtime->session->Music();
        return music && music->ChallengeReady();
    }
    bool ReadCustomTime(csol::scenario::custom::ChallengePhaseView& output) const
    {
        if (!Ready() || !m_timeControls.enabled) return false;
        const auto value = m_timeCycle.View({m_runtime->Generation(), m_runtime->session->Map().RoundGeneration()});
        if (!value) return false;
        output = *value; return true;
    }
    bool UpdateCustomTime()
    {
        namespace custom = csol::scenario::custom;
        if (!Ready()) return true;
        if (m_timeUpdating) return false;
        m_timeUpdating = true;
        struct Updating { bool& flag; ~Updating() { flag = false; } } updating{m_timeUpdating};
        custom::TimeCycleControls next;
        if (!CSOL_ReadTimeCycleControls(next))
        {
            if (!m_timeInvalidReported && g_engfuncs.pfnAlertMessage)
                ALERT(at_console, "[CSOL] Invalid time CVAR values were ignored; use a 0/1 toggle and whole seconds in 1..86400.\n");
            m_timeInvalidReported = true;
            return Ready() && AdvanceCustomTime();
        }
        m_timeInvalidReported = false;
        if (next != m_timeControls)
        {
            if (next.enabled && !TimeCycleReady())
            {
                if (!m_timeUnavailableReported && g_engfuncs.pfnAlertMessage)
                    ALERT(at_console, "[CSOL] Time-cycle activation is unavailable: resources or engine service were missing at map startup.\n");
                m_timeUnavailableReported = true;
                return Ready() && AdvanceCustomTime();
            }
            m_timeUnavailableReported = false;
            const auto runtime = m_runtime;
            const auto session = runtime->session;
            const auto round = session->Map().RoundGeneration();
            const auto current = [&]
            { return Ready() && m_runtime == runtime && runtime->session == session && session->Map().RoundGeneration() == round; };
            if (m_timeControls.enabled && !next.enabled && (!AdvanceCustomTime(true) || !current())) return false;
            if (next.enabled)
            {
                if (!m_timeControls.enabled && round)
                {
                    if (!m_timeCycle.RestartCurrent({runtime->Generation(), round}, next.duration))
                    {
                        if (current()) CSOL_RejectGameRules("Scenario live time cycle could not acquire its current round.");
                        return false;
                    }
                    m_timeRound = round; m_timePublishedRound = m_timeSentRound = 0;
                }
                else if (next.duration != m_timeControls.duration)
                {
                    const bool configured = m_timeRound ?
                        m_timeCycle.Reconfigure({runtime->Generation(), m_timeRound}, gpGlobals->time, next.duration) :
                        m_timeCycle.Configure(next.duration);
                    if (!configured)
                    {
                        if (current()) CSOL_RejectGameRules("Scenario live time duration is incompatible with the current clock.");
                        return false;
                    }
                    m_timeSentRound = 0;
                }
            }
            if (!current()) return false;
            m_timeControls = next;
        }
        return AdvanceCustomTime();
    }
    bool AdvanceCustomTime(bool stopped = false)
    {
        namespace custom = csol::scenario::custom;
        if (!m_timeControls.enabled || !m_timeRound || !Ready()) return true;
        const auto round = m_runtime->session->Map().RoundGeneration();
        const bool ended = stopped || m_phase == Phase::Failed || m_phase == Phase::Completing ||
            m_phase == Phase::Complete || m_phase == Phase::FreePlay;
        const bool combat = m_phase == Phase::Playing && !m_bFreezePeriod && !m_bRoundTerminating;
        const auto value = m_timeCycle.Advance({m_runtime->Generation(), round}, gpGlobals->time, combat, ended);
        if (!value)
        {
            CSOL_RejectGameRules("Scenario custom challenge clock lost its current stage.");
            return false;
        }
        const auto runtime = m_runtime;
        const auto phase = value->time.phase;
        const auto monsterPhase = combat && !ended ? phase : custom::Phase::Ended;
        runtime->session->Map().SetMonsterPhaseBuff(monsterPhase, CSOL_ReadMonsterPhaseBuff(monsterPhase), gpGlobals->time);
        runtime->gameplay->SetPopulationPhase(phase, value->time.cycle);
        const auto environment = runtime->environment;
        const bool environmentUpdated = environment && environment->Update(runtime,
            value->challenge, value->time, gpGlobals->time);
        if (!Ready() || m_runtime != runtime || runtime->session->Map().RoundGeneration() != round) return false;
        if (!environmentUpdated)
        {
            CSOL_RejectGameRules("Scenario environment lost its current challenge or map lightstyle owner.");
            return false;
        }
        const auto cycle = value->time.cycle;
        const bool night = phase == custom::Phase::Night;
        const bool nightEntry = night && (m_timeMusicChallenge != value->challenge || m_timeMusicCycle != cycle);
        if (m_timePublishedRound != round || m_timePublishedPhase != phase || m_timePublishedCycle != cycle)
        {
            const bool active = custom::TimedPhase(phase);
            const auto staminaPhase = custom::Daytime(phase) ? custom::Phase::Noon : phase;
            if (!CSOL_SetChallengeStaminaPhase(m_runtime, active ? staminaPhase : custom::Phase::Night, active))
            {
                CSOL_RejectGameRules("Scenario custom challenge phase could not reach stamina authority.");
                return false;
            }
            const auto runtime=m_runtime;
            const auto session=runtime->session;
            const auto music=session->Music();
            // A stalled server can skip both Dawn and Noon. Retire the last
            // cycle's music owner before selecting the new Dusk or Night.
            if (m_timePublishedCycle != cycle && (night || phase == custom::Phase::Dusk))
            {
                const bool cleared = music && music->SetNight(value->challenge, false);
                if (!Ready() || m_runtime != runtime || runtime->session != session ||
                    session->Map().RoundGeneration() != round) return false;
                if (!cleared)
                {
                    CSOL_RejectGameRules("Scenario challenge could not retire its previous cycle music.");
                    return false;
                }
            }
            if (nightEntry)
            {
                const auto choice=RANDOM_LONG(0,1);
                if(!Ready()||m_runtime!=runtime||runtime->session!=session||session->Map().RoundGeneration()!=round)
                    return false;
                if(choice<0||choice>1)
                {CSOL_RejectGameRules("Scenario night music random choice is invalid.");return false;}
                m_timeMusicChallenge=value->challenge;m_timeMusicCycle=cycle;
                m_timeMusicChoice=static_cast<csol::music::NightChoice>(choice);
            }
            const bool selected=music&&(value->time.phase==custom::Phase::Dusk?
                music->SetDusk(value->challenge):music->SetNight(value->challenge,night,m_timeMusicChoice));
            if (!Ready()||m_runtime!=runtime||runtime->session!=session||session->Map().RoundGeneration()!=round)
                return false;
            if (!selected)
            {
                CSOL_RejectGameRules("Scenario challenge night music could not reach its current owner.");
                return false;
            }
            m_timePublishedRound = round; m_timePublishedPhase = phase; m_timePublishedCycle = cycle;
        }
        if (m_timeSentRound==round && m_timeSentPhase==phase && m_timeSentCycle==cycle && m_timeSentPreparing==value->preparing)
            return true;
        if (!PublishCustomTime(nullptr, nightEntry))
        {
            if (Ready()) CSOL_RejectGameRules("Scenario custom challenge phase could not be published.");
            return false;
        }
        m_timeSentRound=round;m_timeSentPhase=phase;m_timeSentCycle=cycle;m_timeSentPreparing=value->preparing;
        return true;
    }
    bool PublishCustomTime(CBasePlayer* recipient=nullptr, bool nightEntry=false)
    {
        namespace custom=csol::scenario::custom;
        custom::ChallengePhaseView value;
        if (!ReadCustomTime(value)) return !m_timeControls.enabled || !m_timeRound;
        if (m_timeSending || m_timeMessage<64 || m_timeMessage>255 || m_timeRevision==UINT32_MAX) return false;
        const auto runtime=m_runtime;
        const auto session=runtime->session;
        const auto access=session->Map().EntityAccess();
        const auto round=session->Map().RoundGeneration();
        const auto current=[&]
        {
            return Ready() && m_runtime==runtime && runtime->session==session && access->Allowed() &&
                session->Map().EntityAccess()==access && session->Map().RoundGeneration()==round;
        };
        if (!m_timeDisplayOwner.Advance(value.challenge, value.time.cycle)) return false;
        const custom::PhaseSnapshot snapshot{value.time.phase, value.preparing, ++m_timeRevision,
            m_timeDisplayOwner.Get(), value.time.remaining, nightEntry && !recipient};
        const auto modern=custom::EncodePhase(snapshot);
        const auto legacy=custom::EncodePhase(custom::LegacyPhase(snapshot));
        if (!modern || !legacy) return false;
        m_timeSending=true;
        struct Sending {bool& value;~Sending(){value=false;}} sending{m_timeSending};
        const auto send=[&](CBasePlayer* player)
        {
            if (!player || player->has_disconnected || !player->pev ||
                (player->pev->flags & (FL_FAKECLIENT | FL_DORMANT | FL_KILLME))) return current();
            const EHANDLE handle(player);
            bool cycleAware = false;
            if (g_engfuncs.pfnGetInfoKeyBuffer && g_engfuncs.pfnInfoKeyValue)
            {
                auto* info = GET_INFO_BUFFER(player->edict());
                if (!current()) return false;
                if (handle.Get<CBasePlayer>() != player || player->has_disconnected) return true;
                const char* capability = info ? GET_KEY_VALUE(info, custom::PhaseCycleCapability) : nullptr;
                cycleAware = capability && !Q_strcmp(capability, "1");
                if (!current()) return false;
                if (handle.Get<CBasePlayer>() != player || player->has_disconnected) return true;
            }
            MESSAGE_BEGIN(MSG_ONE, m_timeMessage, nullptr, player->pev);
            for (const auto byte : (cycleAware ? *modern : *legacy)) WRITE_BYTE(std::to_integer<unsigned>(byte));
            MESSAGE_END();
            return current();
        };
        if (recipient) return send(recipient);
        for (int index=1; index<=gpGlobals->maxClients; ++index)
        {
            auto* entity=INDEXENT(index);
            if (!current()) return false;
            if (!entity || entity->free || (entity->v.flags & (FL_FAKECLIENT | FL_DORMANT | FL_KILLME))) continue;
            auto* player=dynamic_cast<CBasePlayer*>(CBaseEntity::Instance(entity));
            if (!send(player)) return false;
        }
        return current();
    }
    void CheckSurvivalTimeout()
    {
        if (!Ready() || m_phase != Phase::Playing || m_bFreezePeriod ||
            m_bRoundTerminating || !IsGameStarted() || m_completionLocked || !gpGlobals)
            return;
        const auto* tables = m_runtime->session->Map().Tables();
        // MP107258A0 -> 11381B00 chooses CT success for subtype0 when the
        // native round timer expires. Empty wave lists are not that condition.
        // All-dead failure was resolved by CheckWinConditions before this tail.
        if (!tables || tables->scenarioType != 0 || m_aliveCt <= 0 ||
            !std::isfinite(gpGlobals->time) || !std::isfinite(m_fRoundStartTime)) return;
        if (GetRoundRemainingTime() <= 0.0f) GoalReached();
    }
    void UpdateMusic()
    {
        if(!Ready()||m_phase!=Phase::Playing||m_bRoundTerminating)return;
        const auto session=m_runtime->session;
        const auto round=session->Map().RoundGeneration();
        const auto music=session->Music();
        if(!music)return;
        const auto current=[&]
        {return Ready()&&m_runtime->session==session&&session->Map().RoundGeneration()==round&&m_phase==Phase::Playing;};
        const auto cue=m_musicCountdown.Tick(gpGlobals->time);
        bool sent=true;
        if(cue==csol::music::Cue::Ready)
        {
            sent=music->Fade();
            if(!current())return;
            if(sent)sent=music->Select(1);
        }
        else if(cue==csol::music::Cue::Round)
        {
            csol::scenario::RoundSettings settings;
            csol::scenario::ConfigError error;
            const auto* tables=session->Map().Tables();
            sent=tables&&csol::scenario::ReadRoundSettings(tables->rounds,m_roundIndex,settings,error)&&
                music->Select(settings.music);
        }
        if(!sent&&current())CSOL_RejectGameRules("Scenario music state could not be published.");
    }
    void ScenarioCheckWinConditions()
    {
        if (!SelectionReady() || m_completing || m_applyingFinish) return;
#ifdef GOLDCRAFT_POSTGRES
        if (m_resuming) return;
#endif
        const auto runtime = m_runtime;
        int aliveT{}, aliveCt{}, deadT{}, deadCt{};
        InitializePlayerCounts(aliveT, aliveCt, deadT, deadCt);
        if (!OwnsRules() || m_runtime != runtime) return;
        m_aliveCt = aliveCt;
        runtime->ctCounts = {aliveCt, aliveCt + deadCt, true};
        if (!Ready()) return;
        m_iNumSpawnableCT = 0;
        ForPlayers([&](CBasePlayer& player) { if (Spawnable(player)) ++m_iNumSpawnableCT; });
        if (!Ready()) return;
        if (m_phase == Phase::Waiting && m_iNumSpawnableCT > 0)
        {
            // The first eligible CT is still waiting to spawn. Testing alive
            // count here would prevent the first round from ever starting.
            m_phase = Phase::Starting;
            m_bCompleteReset = true;
            m_bRoundTerminating = true;
            m_flRestartRoundTime = gpGlobals->time + 3.0f;
        }
        else if (m_phase == Phase::Playing && !m_bFreezePeriod && m_aliveCt == 0)
        {
#ifdef GOLDCRAFT_POSTGRES
            if (BeginRetry() || !Ready() || m_phase != Phase::Playing || m_aliveCt != 0) return;
#endif
            // MP 11381350 -> 1138B240 uses a seven-second final loss
            // when the team has no retry item. Hand the deadline to the
            // host's finish policy so observers can enter the next game.
            m_phase = Phase::Completing;
            m_completionLocked = true;
            m_iNumTerroristWins = 1;
            TerminateRound(7.0f, WINSTATUS_TERRORISTS);
            // Publish the original round-fail overlay once, on the phase
            // transition. Repeated Think calls must not restart its fade.
            const auto session = runtime->session;
            const auto messages = session->Messages();
            const bool notified = messages.SendRoundOutcome(false);
            if (Ready() && m_runtime == runtime && runtime->session == session &&
                m_phase == Phase::Completing && !notified)
                CSOL_RejectGameRules("Scenario failure message failed.");
        }
    }
    void UpdateDamageScale()
    {
        if (!SelectionReady() || !IsGameStarted() || !(gpGlobals->time > m_damageScaleAt)) return;
        // MP 10828E7C: after the root frame, independently of freeze/result
        // gates. Schedule once from now rather than replaying missed minutes.
        m_damageScaleAt = gpGlobals->time + 60.0f;
        const auto session = m_runtime->session;
        const auto roundGeneration = session->Map().RoundGeneration();
        const auto players = session->Players();
        int count{};
        const bool counted = players && players->CountDamageScalePlayers(count);
        if (g_pGameRules != this || !SelectionReady() || m_runtime->session != session ||
            session->Map().RoundGeneration() != roundGeneration || session->Players() != players) return;
        if (!counted)
        {
            CSOL_RejectGameRules("Scenario damage scaling requires the player registry.");
            return;
        }
        m_damageScale = count < 2 ? 1.0f : count < 4 ? 0.97f : count < 7 ? 0.94f : 0.91f;
    }
    bool ReadDamageScale(const CCSOLScenarioMap& map, float& value) const
    {
        if (!Ready() || &m_runtime->session->Map() != &map) return false;
        value = m_damageScale;
        return true;
    }
    bool RequestMapVote(int mapId)
    {
        // GoldCraft administrator extension: queue only. File loading and
        // message callbacks must run from the rules frame, not a Pawn native.
        if (!Ready() || m_bGameOver || m_adminMapVote != AdminMapVote::Idle ||
            m_mapVoteStarted || CSOL_ScenarioMapVoteActive() || m_replaySettings ||
            m_restarting || m_completing || m_applyingFinish ||
            m_runtime->gameplay->Busy() || m_runtime->session->Busy()) return false;
        const auto* tables = m_runtime->session->Map().Tables();
        if (!tables || !tables->mapId || *tables->mapId != mapId) return false;
        m_adminMapVote = AdminMapVote::Requested;
        return true;
    }
    bool RequestReplay(int mapId)
    {
        if (!Ready() || m_replaySettings || m_restarting || m_completing || m_applyingFinish ||
            m_runtime->gameplay->Busy() || m_runtime->session->Busy()) return false;
        const auto session = m_runtime->session;
        const auto* tables = session->Map().Tables();
        if (!tables || !tables->mapId || *tables->mapId != mapId) return false;
        auto requested = csol::scenario::TicketGrade(session->Map().LoadedTicket().value_or(0), 0,
            session->Difficulty().Classic());
        if (!requested && !CSOL_RequestedScenarioDifficulty(requested)) return false;
        csol::scenario::ConfigError error;
        auto settings = session->PrepareReplaySettings(requested, error);
        if (!settings) return false;
        m_replaySettings = std::move(settings);
        return true;
    }
    // trigger_nextmap 108ED0C0 runs "zs_nextmap <map>", passing the maplist ID
    // to CSO's room service. The host changes level to that row's file.
    bool RequestChapterMap(int mapId)
    {
        if (!Ready() || m_bGameOver || m_restarting || m_completing || m_applyingFinish ||
            !g_engfuncs.pfnLoadFileForMe || !g_engfuncs.pfnFreeFile) return false;
        std::string name;
        {
            int length{};
            const auto release = g_engfuncs.pfnFreeFile;
            std::unique_ptr<unsigned char, decltype(release)> bytes(
                g_engfuncs.pfnLoadFileForMe("resource/maplist.csv", &length), release);
            if (!Ready() || !bytes || length <= 0 || length > 8 * 1024 * 1024) return false;
            csol::scenario::MapCatalog catalog;
            csol::scenario::ConfigError error;
            if (!csol::scenario::ReadMapCatalog(
                std::string_view(reinterpret_cast<const char*>(bytes.get()), length), catalog, error)) return false;
            csol::scenario::AppendHostEventMaps(catalog);
            const auto* row = catalog.Find(mapId);
            if (!row) return false;
            name = row->fileName;
        }
        if (!Ready()) return false;
        // 108285E0: rules vt44C (10824EE0) saves the carry-over table
        // before the "map <name> 1" command is issued.
        CSOL_ChapterCarryCapture(*m_runtime);
        return Ready() && ChangeScenarioMap(name.c_str(), mapId);
    }
    void ScenarioRestartRound()
    {
        if (!Ready() || m_restarting || m_completing || m_applyingFinish ||
            (!m_replaySettings && (m_phase == Phase::FreePlay || m_phase == Phase::Complete ||
                m_phase == Phase::Completing)) || m_runtime->gameplay->Busy()) return;
        struct RestartScope { bool& flag; ~RestartScope() { flag = false; } } scope{m_restarting};
        m_restarting = true;
        CSOL_ClearBodyStainSplash();
        if (!m_replaySettings && m_phase == Phase::Advancing && !m_pendingRound)
        {
            CSOL_RejectGameRules("Scenario next stage has no committed completion.");
            return;
        }
        const auto runtime = m_runtime;
        const auto session = runtime->session;
        const auto gameplay = runtime->gameplay;
        const auto events = runtime->waveEvents;
        const auto access = session->Map().EntityAccess();
        const auto previousRound = session->Map().RoundGeneration();
        const auto pending = m_pendingRound;
        auto replay = std::move(m_replaySettings);
        const auto* initialTables = session->Map().Tables();
        const bool chaos = initialTables && initialTables->scenarioType == 4;
        if (chaos && !session->Map().ChaosState())
        {
            CSOL_RejectGameRules("Scenario chaos challenge has no selected route.");
            return;
        }
        // Capacity and BeginRound use the prepared START, while the HUD starts
        // at stage one even if START is a different physical room.
        const auto nextRound = replay ? replay->StartRound() :
            chaos ? static_cast<std::size_t>(session->Map().ChaosState()->room) :
            m_phase == Phase::Advancing ? *pending : m_roundIndex;
        const auto displayRound = replay ? 0u : chaos ? m_displayRound : nextRound;
        const auto ownerCurrent = [&]()
        {
            return Ready() && m_runtime == runtime && runtime->session == session &&
                runtime->gameplay == gameplay && runtime->waveEvents == events &&
                session->Map().EntityAccess() == access && access->Allowed();
        };
        const auto oldRoundCurrent = [&]()
        { return ownerCurrent() && session->Map().RoundGeneration() == previousRound && m_pendingRound == pending; };
        if (m_adminMapVote != AdminMapVote::Idle)
        {
            m_adminMapVote = AdminMapVote::Idle;
            CSOL_CancelScenarioMapVote();
            CSOL_UpdateScenarioMapVote();
            if (!oldRoundCurrent()) return;
        }
        ReadMultiplayCvars();
        if (!oldRoundCurrent()) return;
        const auto* roundTables = session->Map().Tables();
        std::int32_t survivalSeconds{};
        csol::scenario::ConfigError timeError;
        if (!roundTables || (roundTables->scenarioType == 0 &&
            (!csol::scenario::ReadRoundTime(roundTables->rounds, survivalSeconds, timeError) ||
                survivalSeconds <= 0)))
        {
            CSOL_RejectGameRules("Scenario survival duration is missing or invalid.");
            return;
        }
        // Preserve the user's mp_roundtime: only this rules instance consumes
        // the original table, and the next ordinary CS instance reads its CVAR.
        m_iRoundTime = survivalSeconds;
        if (replay)
        {
            // Settle/remove old drops with their captured old owners before
            // resetting challenge state or applying a different drop table.
            if (runtime->drops) runtime->drops->RemoveItems();
            if (!oldRoundCurrent()) return;
            m_bCompleteReset = true;
            m_startEquipment = {};
            m_respawns = {};
            m_automaticSpawn = static_cast<CBaseEntity*>(nullptr);
            m_automaticSpawnLife = m_automaticSpawnRound = 0;
            m_iTotalRoundsPlayed = 0;
            m_iNumTerroristWins = m_iNumCTWins = 0;
            m_iNumConsecutiveTerroristLoses = m_iNumConsecutiveCTLoses = 0;
            UpdateTeamScores();
            if (!oldRoundCurrent()) return;
        }
        // MP114BD6A4 chooses20 seconds for ordinary scenario mode15 before
        // reading the intro timer. Apply that rule locally: the host's CS/ZP
        // mp_freezetime setting must not erase preparation or leak between modes.
        m_iIntroRoundTime = 20;
        const float freeze = static_cast<float>(m_iIntroRoundTime);
        const float now = gpGlobals->time;
        if (!std::isfinite(now) || !std::isfinite(freeze) || freeze < 0)
        {
            CSOL_RejectGameRules("Invalid scenario round clock.");
            return;
        }
        m_bGameOver = false;
        m_bGameStarted = true;
        m_bFreezePeriod = TRUE;
        m_bRoundTerminating = false;
        m_iRoundWinStatus = WINSTATUS_NONE;
        m_flRestartRoundTime = 0;
        m_fRoundStartTime = m_fRoundStartTimeReal = now;
        m_iRoundTimeSecs = m_iIntroRoundTime;
        m_freezeUntil = now + freeze;
        m_itemsPrepared = false;
        if (!UpdateSpawnCapacity(nextRound) || !oldRoundCurrent()) return;
        if (!gameplay->BeginRound(nextRound, now, freeze, *this, replay.get()))
        {
            // A setup error clears gameplay's Active flag before returning.
            if (OwnsRules() && m_runtime == runtime && runtime->session == session &&
                runtime->gameplay == gameplay && !CSOL_RulesRejected()) FailGameplay();
            return;
        }
        if (!ownerCurrent()) return;
        if (session->Map().RoundGeneration() != previousRound + 1 ||
            session->Map().RoundIndex() != nextRound || m_pendingRound != pending) return;
        csol::scenario::enchant::Wave(*runtime, replay != nullptr);
        if (!ownerCurrent()) return;
        const auto elites = runtime->eliteManager;
        csol::scenario::ConfigError eliteError;
        if (!elites || !elites->ResetRound(now,
            CCSOLScenarioEliteManager::OriginalSpawnInterval, eliteError))
        {
            if (ownerCurrent()) CSOL_RejectGameRules(eliteError.message.empty() ?
                "Scenario elite manager could not initialize the round." : eliteError.message.c_str());
            return;
        }
        if (!ownerCurrent() || runtime->eliteManager != elites ||
            session->Map().RoundGeneration() != previousRound + 1) return;
        // 10826860 resets the round, then rules vt450 (108253B0) applies the
        // chapter carry-over world state once.
        CSOL_ChapterCarryRoundStarted();
        const auto eliteServices = runtime->eliteServices;
        if (!eliteServices || !eliteServices->BeginRound(now, eliteError, replay != nullptr))
        {
            if (ownerCurrent()) CSOL_RejectGameRules(eliteError.message.empty() ?
                "Scenario elite services could not initialize the round." : eliteError.message.c_str());
            return;
        }
        if (!ownerCurrent() || runtime->eliteServices != eliteServices ||
            session->Map().RoundGeneration() != previousRound + 1) return;
        const auto* tables = session->Map().Tables();
        // A committed same-map replay is a new challenge. Ordinary stage
        // progression keeps the original origin; cancelled replay never gets
        // here and must not erase the old challenge's elapsed time.
        if (!tables || !m_roundClock.BeginRound(displayRound, tables->rounds.rows.size(), now, replay != nullptr))
        {
            CSOL_RejectGameRules("Scenario round clock metadata is invalid.");
            return;
        }
        m_roundIndex = nextRound;
        m_displayRound = displayRound;
        if (replay) { m_teamKillsSent = {}; m_teamKillsNext = -1.0f; }
        m_pendingRound.reset();
        m_completionLocked = false;
        m_phase = Phase::Playing;
        if (m_timeControls.enabled)
        {
            m_timeRound = session->Map().RoundGeneration();
            if (!m_timeCycle.Stage({runtime->Generation(), m_timeRound}, replay != nullptr) || !UpdateCustomTime())
            {
                if (ownerCurrent()) CSOL_RejectGameRules("Scenario custom challenge stage could not begin.");
                return;
            }
        }
        m_musicCountdown.Restart(now);
        const auto round = session->Map().RoundGeneration();
        const auto current = [&]()
        { return ownerCurrent() && session->Map().RoundGeneration() == round && m_phase == Phase::Playing; };
        if (!PublishRoundClock() || !current()) return;
        // MP11382C37 sends the round clock before advancing participation;
        // ordinary rounds retain the independent wall-upgrade level.
        if (!session->AdvanceWallUpgradeRound() || !current())
        {
            if (current()) CSOL_RejectGameRules("Scenario wall upgrade round state could not advance.");
            return;
        }
        // BeginRound has now installed PlayerSpawn/TRG/waves. Use the real
        // player round transaction; teleporting alone leaves old life state.
        ForPlayers([&](CBasePlayer& player)
        {
            if (!current()) return;
            const EHANDLE handle(&player);
            const bool spawnable = Spawnable(player);
            if (!current() || handle.Get<CBaseEntity>() != &player || !spawnable) return;
            if (replay)
            {
                // A new challenge uses the native full player reset, including
                // custom inventory removal, score and initial money. Ordinary
                // stage progression must retain the current inventory.
                player.Reset();
                if (!current() || handle.Get<CBaseEntity>() != &player) return;
            }
            else if (m_bCompleteReset)
            {
                // AddAccount's reset reason replaces the balance. Ordinary
                // stage progression preserves the player's earned money.
                player.AddAccount(CSOL_AccountStartMoney(int(startmoney.value)), RT_PLAYER_RESET, false);
                if (!current() || handle.Get<CBaseEntity>() != &player) return;
            }
            else if (session->Difficulty().Classic() && pending && displayRound > 0)
            {
                // MP 1010B3B0 tests deadflag before respawning players.
                player.AddAccount(player.pev->deadflag == DEAD_NO ? 2000 : 1000, RT_NONE, true);
                if (!current() || handle.Get<CBaseEntity>() != &player) return;
            }
            if (!PreparePlayer(player) || !current() || handle.Get<CBaseEntity>() != &player) return;
            player.m_iNumSpawns = 0;
            player.m_bTeamChanged = false;
            player.RoundRespawn();
        });
        if (!current()) return;
        // CSO cleans/restarts map entities AFTER player respawns. Never call
        // CHalfLifeMultiplay::RestartRound, whose FIXES order is the reverse.
        CleanUpMap();
        if (!current()) return;
        const bool unprotected = runtime->SetClearPointProtection(false);
        if (!current()) return;
        if (!unprotected)
        {
            if (Ready()) CSOL_RejectGameRules("Scenario completion protection could not be removed.");
            return;
        }
        float wallHealth{};
        csol::scenario::ConfigError wallError;
        if (!session->Difficulty().Parameter(15, 19, wallHealth, wallError) ||
            !session->Walls().ApplyRoundDifficulty(wallHealth, round, wallError))
        {
            if (current()) CSOL_RejectGameRules(wallError.message.c_str());
            return;
        }
        float retryLimit{};
        if (!session->Difficulty().Parameter(15, 4, retryLimit, wallError) ||
            !m_continuation.InitializeBudget(retryLimit, replay != nullptr))
        {
            if (current()) CSOL_RejectGameRules("Invalid scenario continuation limit.");
            return;
        }
        const bool budgetSent = session->Messages().SendRetryBudget(
            m_continuation.Remaining(), m_continuation.Initial());
        if (!current()) return;
        if (!budgetSent)
        {
            CSOL_RejectGameRules("Scenario continuation budget could not be published.");
            return;
        }
        m_bCompleteReset = false;
        CheckWinConditions();
        if (!current()) return;
        // The original post-restart stage runs after respawns/map cleanup.
        m_runtime->monsterLogicStopped = false;
        // Its first interval is five minutes; subsequent intervals are one.
        m_damageScale = 1.0f;
        m_damageScaleAt = gpGlobals->time + 300.0f;
    }
    void PlayerKilled(CBasePlayer* victim, entvars_t* killer, entvars_t* inflictor) override
    {
        const auto runtime = m_runtime;
        if (victim) csol::scenario::enchant::Death(*victim);
        if (victim && runtime->environment) runtime->environment->ReleaseNightFlashlight(*victim);
        const auto players = runtime->players;
        const EHANDLE handle(victim);
        if (players && !players->ResetMonsterSkillState(handle)) return;
        if (!OwnsRules() || m_runtime != runtime || runtime->players != players || handle.Get<CBaseEntity>() != victim)
            return;
        CHalfLifeMultiplay::PlayerKilled(victim, killer, inflictor);
    }
    bool PrepareSpawn(CBasePlayer& player)
    {
        // ClientPutInServer calls Spawn before the player has a team/model.
        // Consume that equipment stage without requiring a combat loadout.
        if (player.m_bJustConnected || player.m_iTeam == UNASSIGNED || player.m_iTeam == SPECTATOR)
            return true;
        if (!Ready() || !PreparePlayer(player)) return true;
        if (!m_runtime->players->ResetMonsterSkillState(EHANDLE(&player)) || !OwnsRules()) return true;
        csol::scenario::ConfigError skillError;
        if (!m_runtime->players->ResetCharacterSkillState(EHANDLE(&player), skillError))
        {
            if (OwnsRules() && !skillError.message.empty())
                m_runtime->players->DisableCharacterSkill(EHANDLE(&player), skillError.message.c_str());
            if (!OwnsRules()) return true;
        }
        const auto runtime = m_runtime;
        const auto session = runtime->session;
        const auto access = session->Map().EntityAccess();
        const auto round = session->Map().RoundGeneration();
        const EHANDLE handle(&player);
        const auto players = session->Players();
        const auto current = [&]()
        {
            return Ready() && m_runtime == runtime && runtime->session == session &&
                access->Allowed() && session->Map().EntityAccess() == access &&
                session->Map().RoundGeneration() == round && session->Players() == players &&
                handle.Get<CBaseEntity>() == &player;
        };
        // A host replay creates all new upgrade records in slot order. Do not
        // mistake later slots for late joiners. Ordinary stage changes retain
        // each record's consumed entry gate.
        // 108246C0 sets +33B1 when a chapter carry-over snapshot exists.
        const csol::scenario::JoinLevelContext joining{
            IsGameStarted() && !(m_restarting && m_bCompleteReset), CSOL_ChapterCarryPending(player), gpGlobals->time};
        const bool joined = current() && players &&
            players->ApplyJoinLevel(handle, session->JoinLevelRatio(), joining);
        if (!current()) return true;
        if (!joined)
        {
            CSOL_RejectGameRules("Scenario joining level could not be initialized.");
            return true;
        }
        const auto upgrades = players->Upgrades(handle);
        if (!upgrades || !upgrades->ApplySpawnHealth())
        {
            if (OwnsRules()) CSOL_RejectGameRules("Scenario spawn health could not be applied.");
            return true;
        }
        if (!current()) return true;
        const auto index = player.entindex();
        if (current() && player.m_iTeam == CT && index > 0 && index < static_cast<int>(m_startEquipment.size()))
        {
            auto& start = m_startEquipment[index];
            if (!start.issued || start.player.Get<CBaseEntity>() != &player)
                start = {handle, round, player.m_iNumSpawns, !joining.restoredPlayer &&
                    CSOL_CustomFeatureEnabled(csol::scenario::custom::Feature::CofStart)};
        }
        return false; // Continue the native equip/model stage inside its hook.
    }
    bool GiveDefaultPrimary(CBasePlayer& player, const CSOLScenarioSdkScope& sdk, bool defer = true)
    {
        if (!Ready()) return false;
        const auto runtime = m_runtime;
        const auto session = runtime->session;
        const auto players = runtime->players;
        const auto weapons = session->Weapons();
        if (!weapons || !weapons->Current() || !CSOL_WeaponsReady() || !CSOL_K3Ready())
        {
            CSOL_RejectGameRules("Scenario default K3 services are unavailable.");
            return false;
        }
        const auto access = session->Map().EntityAccess();
        const auto generation = runtime->Generation();
        const auto round = session->Map().RoundGeneration();
        const EHANDLE handle(&player);
        const auto state = players->Find(handle);
        const auto playerGeneration = state ? state->generation : 0;
        const int spawns = player.m_iNumSpawns;
        const auto current = [&]()
        {
            return sdk.Current() && Ready() && m_runtime == runtime && runtime->Generation() == generation &&
                runtime->session == session && runtime->players == players && session->Weapons() == weapons && weapons->Current() &&
                access->Allowed() && session->Map().EntityAccess() == access &&
                session->Map().RoundGeneration() == round && state && state->generation == playerGeneration &&
                players->Find(handle) == state &&
                handle.Get<CBaseEntity>() == &player && !player.has_disconnected &&
                !(player.pev->flags & (FL_KILLME | FL_DORMANT | FL_SPECTATOR)) &&
                !player.m_bJustConnected && player.m_iTeam == CT && player.m_iNumSpawns == spawns;
        };
        if (!current()) return false;
        // Retain the existing extended-weapon admission contract, including
        // its fake-client gate. A client without that protocol gets no K3.
        const bool supported = CSOL_CanUseExtendedWeapons(&player);
        if (!current() || !supported) return false;
        const int index = player.entindex();
        if (!current() || index < 1 || index >= static_cast<int>(m_givingDefaultPrimary.size())) return false;
        auto& start = m_startEquipment[index];
        if (defer && start.randomize && start.Matches(player, round) &&
            g_engfuncs.pfnRandomLong && CSOL_ScenarioArmsReady() && current())
        {
            start.pending = true;
            CSOL_GrantMountgunAmmo(player);
            return current();
        }
        if (!current()) return false;
        if (m_givingDefaultPrimary[index])
        {
            CSOL_RejectGameRules("Scenario default primary equipment was re-entered.");
            return false;
        }
        m_givingDefaultPrimary[index] = true;
        struct GrantScope
        {
            bool& active;
            ~GrantScope() { active = false; }
        } grantScope{m_givingDefaultPrimary[index]};
        EHANDLE created;
        const auto stop = [&](const char* reason = nullptr)
        {
            // A removed player may leave the new gun unowned. Never inspect
            // an old edict after the map token closes, or remove a gun that a
            // callback has legitimately transferred to another owner.
            if (!sdk.Current() || runtime->Generation() != generation || runtime->session != session ||
                !access->Allowed() || session->Map().EntityAccess() != access) return false;
            auto* entity = created.Get<CBaseEntity>();
            if (entity && !entity->pev->owner && !(entity->pev->flags & FL_KILLME)) UTIL_Remove(entity);
            if (reason && current()) CSOL_RejectGameRules(reason);
            return false;
        };
        // MP114D7DF5 precedes the K3 grant in the same equipment function:
        // mode 15/17/48/59 sets ammo["mountgun"] to 250. The second operand
        // (rules vt12C result != 3) is not mapped in the host.
        CSOL_GrantMountgunAmmo(player);
        if (!current()) return false;
        // MP114D7F5E: the ordinary local mode15 state has no extra-item IDs,
        // special-weapon flags or restriction override. Their external room
        // producers are not inferred from defaultitems.csv or the backpack.
        const auto classname = ALLOC_STRING(csol::k3::Classname);
        if (!current()) return false;
        auto* fresh = CREATE_NAMED_ENTITY(classname);
        if (!current()) return false;
        if (FNullEnt(fresh)) return stop("Scenario default K3 entity could not be created.");
        created = EHANDLE(fresh);
        fresh->v.origin = player.pev->origin;
        fresh->v.spawnflags |= SF_NORESPAWN;
        const int spawned = DispatchSpawn(fresh);
        if (!current()) return stop();
        auto* weapon = dynamic_cast<CBasePlayerWeapon*>(created.Get<CBaseEntity>());
        if (spawned < 0 || !weapon || (weapon->pev->flags & FL_KILLME) ||
            !CSOL_K3EmptyMonsterKillCallbacks(*weapon) || !weapons->SetItemIdentity(*weapon, csol::k3::ItemId))
            return stop("Scenario default K3 item525 identity could not be attached.");
        DispatchTouch(created.Get(), handle.Get());
        if (!current()) return stop();
        weapon = dynamic_cast<CBasePlayerWeapon*>(created.Get<CBaseEntity>());
        if (!weapons->Current() || !weapon || (weapon->pev->flags & FL_KILLME) ||
            !CSOL_K3EmptyMonsterKillCallbacks(*weapon) || weapon->m_pPlayer != &player ||
            weapon->pev->owner != handle.Get() || player.GetItemById(static_cast<WeaponIdType>(csol::k3::Id)) != weapon)
            return stop("Scenario default K3 was not added to the player's inventory.");

        const int ammo = player.GetAmmoIndex("556NatoBox");
        if (ammo < 0 || ammo >= CSOL_AmmoSlotCount()) return stop("Scenario default K3 ammunition is unavailable.");
        // Preserve the original explicit200 cap even though GiveAmmo's
        // Scenario capacity hook permits larger reserves for later purchases.
        // Never use refill_bpammo_weapons or iMaxAmmo1 for this initial grant.
        const int reserve = CSOL_AmmoCount(player, ammo);
        const int amount = std::clamp(csol::k3::Reserve - reserve, 0, csol::k3::Reserve);
        const int ammoResult = player.GiveAmmo(amount, "556NatoBox", csol::k3::Reserve);
        if (!current()) return stop();
        if (created.Get<CBaseEntity>() != weapon || (weapon->pev->flags & FL_KILLME) ||
            !CSOL_K3EmptyMonsterKillCallbacks(*weapon) || weapon->m_pPlayer != &player ||
            weapon->pev->owner != handle.Get()) return stop();
        if (!weapons->Current() || (amount && ammoResult != ammo) || CSOL_AmmoCount(player, ammo) != reserve + amount)
            return stop("Scenario default K3 reserve ammunition could not be applied.");
        if (defer && start.randomize && start.Matches(player, round))
            start.pending = true;
        return true;
    }
    void FinishDefaultEquipment(CBasePlayer& player, const CSOLScenarioSdkScope& sdk)
    {
        if (!Ready()) return;
        const EHANDLE playerHandle(&player);
        const int index = player.entindex();
        if (!sdk.Current() || playerHandle.Get<CBaseEntity>() != &player ||
            index < 1 || index >= static_cast<int>(m_startEquipment.size())) return;
        const auto runtime = m_runtime;
        const auto round = runtime->session->Map().RoundGeneration();
        if (runtime->drops) runtime->drops->RefreshSupplyMarkers();
        auto& entry = m_startEquipment[index];
        if (!entry.Matches(player, round)) return;
        const auto start = entry;
        const auto current = [&]
        {
            return sdk.Current() && Ready() && m_runtime == runtime &&
                runtime->session->Map().RoundGeneration() == round && start.Matches(player, round) &&
                player.m_iTeam == CT && !player.has_disconnected && player.IsAlive();
        };
        if (!current()) return;
        // A later CVAR change or revival cannot turn a completed spawn into an opening grant.
        entry.issued = true;
        entry.pending = false;
        if (!start.pending) return;
        const bool randomStart = CSOL_CustomFeatureEnabled(csol::scenario::custom::Feature::CofStart);
        if (randomStart)
        {
            CSOL_GiveCofStarter(player, true);
            // One draw only. Preserve map equipment and a carried primary.
            if (current() && !player.m_rgpPlayerItems[PRIMARY_WEAPON_SLOT] &&
                CSOL_ScenarioArmsReady() && g_engfuncs.pfnRandomLong)
            {
                const int id = csol::scenario_arms::Starter(RANDOM_LONG(1, 100));
                if (id && current() && !player.m_rgpPlayerItems[PRIMARY_WEAPON_SLOT])
                    CSOL_GiveScenarioArm(player, id, true);
            }
        }
        if (current() && !player.m_rgpPlayerItems[PRIMARY_WEAPON_SLOT])
            GiveDefaultPrimary(player, sdk, false);
        if (!current() || !randomStart || !g_engfuncs.pfnRandomLong) return;

        const auto [minimum, maximum] = CSOL_ReadCofStartReserveRange();
        const auto* const owner = playerHandle.Get();
        int primaryAmmo = -1;
        bool changed = false;
        for (const int slot : {PRIMARY_WEAPON_SLOT, PISTOL_SLOT})
        {
            auto* gun = dynamic_cast<CBasePlayerWeapon*>(player.m_rgpPlayerItems[slot]);
            if (!gun || gun->m_pPlayer != &player || gun->pev->owner != owner ||
                (gun->pev->flags & FL_KILLME) || CSOL_ClipAmmo(gun)) continue;
            const int ammo = gun->m_iPrimaryAmmoType;
            if (ammo <= 0 || ammo >= CSOL_AmmoSlotCount() || ammo == primaryAmmo) continue;
            const EHANDLE item(gun);
            const int capacity = gun->iMaxAmmo1();
            if (!current()) return;
            if (capacity <= 0) continue;
            const int upper = std::min(maximum, capacity);
            const int lower = std::min(minimum, upper);
            const long reserve = lower == upper ? lower : RANDOM_LONG(lower, upper);
            if (!current()) return;
            if (item.Get<CBaseEntity>() != gun || player.m_rgpPlayerItems[slot] != gun ||
                gun->m_pPlayer != &player || gun->pev->owner != owner ||
                (gun->pev->flags & FL_KILLME) || gun->m_iPrimaryAmmoType != ammo ||
                reserve < lower || reserve > upper) continue;
            CSOL_SetAmmoCount(player, ammo, static_cast<int>(reserve));
            if (slot == PRIMARY_WEAPON_SLOT) primaryAmmo = ammo;
            changed = true;
        }
        if (changed) player.TabulateAmmo();
    }
    bool CanRespawn(CBasePlayer& player) const
    {
        if (!Ready()) return false;
        const auto phase = m_phase;
        const auto round = m_runtime->session->Map().RoundGeneration();
        const EHANDLE handle(&player);
        const bool spawnable = Spawnable(player);
        if (!Ready() || m_phase != phase || m_runtime->session->Map().RoundGeneration() != round ||
            handle.Get<CBaseEntity>() != &player || !spawnable) return false;
        if (m_automaticSpawn.Get<CBaseEntity>() == &player && m_automaticSpawnRound == round &&
            m_automaticSpawnLife && phase == Phase::Playing && !m_bRoundTerminating)
            return true;
        return phase == Phase::FreePlay || (phase == Phase::Playing && !m_bRoundTerminating &&
            (m_restarting || (m_bFreezePeriod && player.m_iNumSpawns == 0)));
    }
    bool DeathClock(CBasePlayer& player)
    {
        if (!Ready()) return OwnsRules();
        auto* slot = RespawnState(player, true);
        if (!slot) return OwnsRules();
        // Native PlayerDeathThink has just changed DYING to DEAD_DEAD.
        // Do not start from Killed or from the first observer frame.
        if (player.pev->deadflag == DEAD_DEAD)
            slot->clock.Begin(player.m_fDeadTime);
        return OwnsRules();
    }
    void SpawnStarted(CBasePlayer& player)
    {
        // Called before native Spawn mutates the player or invokes plugins.
        // A clock is consumed even if a later Spawn callback fails.
        for (auto& slot : m_respawns)
            if (slot.player.Get<CBaseEntity>() == &player) slot.clock.Cancel();
        if (m_automaticSpawn.Get<CBaseEntity>() == &player)
        {
            m_automaticSpawn = static_cast<CBaseEntity*>(nullptr);
            m_automaticSpawnLife = m_automaticSpawnRound = 0;
        }
    }
    bool RespawnThink(CBasePlayer& player)
    {
        if (!Ready() || m_respawning || m_restarting || m_completing || m_applyingFinish)
            return OwnsRules();
        const auto runtime = m_runtime;
        const auto session = runtime->session;
        const auto access = session->Map().EntityAccess();
        const auto round = session->Map().RoundGeneration();
        const EHANDLE handle(&player);
#ifdef GOLDCRAFT_POSTGRES
        // Death Think runs before the observer branch. MP checks the team
        // offer first, even while the round is terminating. Alive R is native.
        if (player.pev->deadflag != DEAD_NO && player.m_iTeam == CT && !m_resuming)
        {
            if (auto* items = csol::scenario::loot::Items(); items && csol::scenario::loot::ItemsOnline())
            {
                const bool reload = (player.pev->button & IN_RELOAD) != 0;
                const int index = player.entindex();
                if (!Ready() || handle.Get<CBasePlayer>() != &player || !access->Allowed()) return false;
                if (index > 0 && index <= MAX_CLIENTS && (reload || (player.pev->deadflag == DEAD_DEAD &&
                    m_phase == Phase::Playing && gpGlobals->time >= m_nextItemHint[index])))
                {
                    m_nextItemHint[index] = gpGlobals->time + 1.0f;
                    const auto bound = csol::scenario::loot::BindItems(player, access);
                    if (bound && csol::scenario::loot::Items() == items && Ready() && handle.Get<CBasePlayer>() == &player)
                        items->DeathFrame(bound, player.pev->button, false);
                    if (!Ready() || handle.Get<CBasePlayer>() != &player || !access->Allowed()) return false;
                }
            }
        }
#endif
        auto* slot = RespawnState(player, false);
        if (!slot || !slot->clock.Armed()) return OwnsRules();
        const auto life = slot->clock.Generation();
        const int userid = slot->userid;
        const int spawns = slot->spawns;
        const auto current = [&]()
        {
            return Ready() && m_runtime == runtime && runtime->session == session &&
                access->Allowed() && session->Map().EntityAccess() == access &&
                session->Map().RoundGeneration() == round && handle.Get<CBaseEntity>() == &player &&
                slot->player.Get<CBaseEntity>() == &player && slot->userid == userid && slot->round == round &&
                slot->clock.Generation() == life && slot->spawns == spawns && player.m_iNumSpawns == spawns &&
                !player.has_disconnected && !(player.pev->flags & (FL_DORMANT | FL_KILLME));
        };
        const auto eligible = [&]()
        {
            return current() && m_phase == Phase::Playing && !m_bRoundTerminating && IsGameStarted() &&
                m_aliveCt > 0 && player.m_iTeam == CT && player.m_iJoiningState == JOINED &&
                !player.m_bJustConnected && player.m_iMenu != Menu_ChooseAppearance && player.pev->iuser1 != 0 &&
                (player.pev->deadflag == DEAD_DEAD || player.pev->deadflag == DEAD_RESPAWNABLE);
        };
        if (!eligible()) return OwnsRules();
        const auto* tables = session->Map().Tables();
        // The original subtype0 branch does not perform timed automatic
        // revival. Its dead players return through the next native round reset.
        // Other modes' fixed-ten-second/options branches remain separate.
        if (!tables || !csol::scenario::respawn::TimedSubtype(tables->scenarioType)) return true;
        struct Respawning { bool& value; ~Respawning() { value = false; } } guard{m_respawning};
        m_respawning = true;
        const bool spawnable = Spawnable(player);
        if (!eligible() || !spawnable) return OwnsRules();
        const auto players = session->Players();
        auto upgrades = players ? players->Upgrades(handle) : nullptr;
        if (!upgrades)
        {
            if (!PreparePlayer(player) || !eligible()) return OwnsRules();
            upgrades = players ? players->Upgrades(handle) : nullptr;
        }
        const auto* progress = upgrades ? upgrades->State() : nullptr;
        float difficulty{}, delay{};
        csol::scenario::ConfigError error;
        if (session->Difficulty().Classic()) delay = csol::scenario::respawn::ClassicDelay;
        else if (!progress || !session->Difficulty().Parameter(15, 6, difficulty, error) ||
            !csol::scenario::respawn::Delay(progress->level, difficulty, delay))
        {
            if (current()) CSOL_RejectGameRules("Scenario automatic revival has no valid level/difficulty.");
            return false;
        }
        const auto step = slot->clock.Poll(gpGlobals->time, delay);
        if (step.action == csol::scenario::respawn::Clock::Action::Countdown)
        {
            const bool sent = session->Messages().SendRespawnCountdown(player.edict(), true, step.seconds);
            if (!current()) return OwnsRules();
            if (!sent) CSOL_RejectGameRules("Scenario automatic revival countdown could not be sent.");
            return sent;
        }
        if (step.action != csol::scenario::respawn::Clock::Action::Spawn || !eligible()) return OwnsRules();
        // A teammate can die after the rules' frame snapshot but before this
        // player's PreThink. Refresh only when due, not once per observer/frame.
        if (!RefreshRevivalTeam() || !eligible()) return OwnsRules();
        m_automaticSpawn = handle;
        m_automaticSpawnRound = round;
        m_automaticSpawnLife = life;
        struct Permit
        {
            CCSOLScenarioRules& rules;
            ~Permit()
            {
                rules.m_automaticSpawn = static_cast<CBaseEntity*>(nullptr);
                rules.m_automaticSpawnRound = rules.m_automaticSpawnLife = 0;
            }
        } permit{*this};
        const bool allowed = FPlayerCanRespawn(&player) != FALSE;
        if (!eligible() || !allowed || m_automaticSpawnLife != life) return OwnsRules();
        if (!RefreshRevivalTeam() || !eligible() || !slot->clock.Claim(step.generation)) return OwnsRules();
        // Use native equipment, observer exit, model and upgrade initialization.
        // This never restarts the scenario round or reloads its waves/TRG.
        player.RoundRespawn();
        // Stop the old observer frame even when Spawn succeeded. The next
        // usercmd starts the new life with native button/observer state.
        return false;
    }
    edict_t* ObserverSpawn()
    {
        // An observer only needs a camera location. Do not run combat
        // occupancy clearing or consume a player-spawn selection attempt.
        const auto* tables = m_runtime->session->Map().Tables();
        csol::scenario::RoundSettings settings;
        csol::scenario::ConfigError error;
        const auto round = m_runtime->session->Map().RoundIndex().value_or(m_roundIndex);
        if (!tables || !csol::scenario::ReadRoundSettings(tables->rounds, round, settings, error))
        {
            CSOL_RejectGameRules("Scenario observer has no current spawn group.");
            return nullptr;
        }
        const auto session = m_runtime->session;
        auto* spot = session->Map().SpawnPoints().SelectPlayerSpawn(CT, settings.playerSpawn, 0);
        if (g_pGameRules != this || !SelectionReady()) return nullptr;
        if (!spot) CSOL_RejectGameRules("Scenario observer spawn is unavailable.");
        return spot ? spot->edict() : nullptr;
    }
    edict_t* SelectSpawn(CBasePlayer& player)
    {
        // Native ClientPutInServer -> Spawn reaches this before team choice.
        // Capacity is deliberately unavailable until Chaos chooses its START.
        if (!InitializeFirstRoom() || !SelectionReady()) return nullptr;
        if (!Ready() || player.m_bJustConnected || player.m_iTeam == UNASSIGNED ||
            player.m_iTeam == SPECTATOR || (player.pev->flags & FL_SPECTATOR) ||
            m_runtime->session->Map().State() == CSOLScenarioMapState::EntitiesCollected)
        {
            // ReGameDLL also asks for a spot when GetIntoGame enters observer
            // mode before the first round. This is a camera location, not a
            // combat respawn: do not require BeginRound or clear monsters.
            return ObserverSpawn();
        }
        auto* spot = m_runtime->gameplay->SelectSpawn(player);
        if (!spot) { FailGameplay(); return nullptr; }
        return spot->edict();
    }
    bool HoldSpawn(CBasePlayer& player)
    {
        if (!SelectionReady() || m_phase != Phase::Selecting ||
            player.m_iTeam == UNASSIGNED) return false;
        // Normal GetIntoGame uses FPlayerCanRespawn and StartObserver. Keep
        // direct ReAPI/forced Spawn calls from bypassing the same combat gate.
        const EHANDLE handle(&player);
        auto* spot = ObserverSpawn();
        if (g_pGameRules != this || !SelectionReady()) return true;
        if (!spot || handle.Get<CBaseEntity>() != &player) return true;
        Vector origin = spot->v.origin, angles = spot->v.angles;
        player.pev->deadflag = DEAD_RESPAWNABLE;
        player.pev->flags &= (FL_PROXY | FL_FAKECLIENT);
        player.pev->flags |= FL_CLIENT | FL_SPECTATOR;
        player.m_bNotKilled = false;
        player.StartObserver(origin, angles);
        return true;
    }
    void CharacterSelected(CBasePlayer& player)
    {
        if (!SelectionReady()) return;
        if (m_phase == Phase::Selecting)
        {
            ClientPrint(player.pev, HUD_PRINTCENTER,
                "角色已选择；大灾变战斗尚未就绪，当前仅可观察地图。");
            return;
        }
        // MP1140FABD ->114BF550 runs after successful ChooseAppearance,
        // before JoiningThink calls GetIntoGame. Preserve that timestamp even
        // when entry into observer mode is delayed by a later server frame.
        if (!Ready()) return;
        const auto runtime = m_runtime;
        const auto session = runtime->session;
        const auto access = session->Map().EntityAccess();
        const auto round = session->Map().RoundGeneration();
        const EHANDLE handle(&player);
        const int spawns = player.m_iNumSpawns;
        const auto selecting = [&]()
        {
            return Ready() && m_runtime == runtime && runtime->session == session &&
                access->Allowed() && session->Map().EntityAccess() == access &&
                session->Map().RoundGeneration() == round && handle.Get<CBaseEntity>() == &player &&
                !player.has_disconnected && player.m_iNumSpawns == spawns &&
                !(player.pev->flags & (FL_KILLME | FL_DORMANT)) &&
                m_phase == Phase::Playing && !m_bFreezePeriod && !m_bRoundTerminating && IsGameStarted() &&
                player.m_iTeam == CT && player.m_iMenu != Menu_ChooseAppearance &&
                (player.m_iJoiningState == GETINTOGAME || player.m_iJoiningState == JOINED) &&
                player.pev->deadflag != DEAD_NO;
        };
        if (!selecting()) return;
        const auto* tables = session->Map().Tables();
        if (!tables || !csol::scenario::respawn::TimedSubtype(tables->scenarioType)) return;
        if (!RefreshRevivalTeam() || !selecting()) return;
        auto* slot = RespawnState(player, true);
        if (slot && selecting()) slot->clock.Begin(gpGlobals->time);
    }
    bool TeamFull(int team) const
    {
        if (!SelectionReady() || team != CT) return true;
        // Native cached counts are updated by CheckWinConditions. A selection
        // can arrive between those calls, so include provisional CT selections
        // directly, including players still choosing their appearance.
        const auto session = m_runtime->session;
        int count{};
        for (int index = 1; index <= gpGlobals->maxClients; ++index)
        {
            auto* entity = INDEXENT(index);
            if (g_pGameRules != this || !SelectionReady()) return true;
            if (!entity || entity->free || (entity->v.flags & (FL_DORMANT | FL_KILLME))) continue;
            auto* player = dynamic_cast<CBasePlayer*>(CBaseEntity::Instance(entity));
            if (player && !player->has_disconnected && player->m_iTeam == CT) ++count;
        }
        return count >= m_iSpawnPointCount_CT;
    }
    bool Selecting() const { return SelectionReady() && m_phase == Phase::Selecting; }
    bool HoldsNightFlashlight(CBasePlayer& player) const
    {
        return m_timeControls.enabled && m_runtime->environment &&
            m_runtime->environment->HoldsNightFlashlight(player);
    }
    void SelectNightFlashlight(CBasePlayer& player)
    {
        if (!m_timeControls.enabled || !Ready() || m_restarting || player.m_iTeam != CT ||
            player.m_iJoiningState != JOINED || player.has_disconnected ||
            (player.pev->flags & (FL_SPECTATOR | FL_FAKECLIENT | FL_DORMANT | FL_KILLME))) return;
        const auto environment = m_runtime->environment;
        if (environment) environment->SelectNightFlashlight(player);
    }
    bool ClassicPurchasesOpen() const
    {
        return Ready() && m_runtime->session->Difficulty().Classic() && IsGameStarted() &&
            m_phase == Phase::Playing && !m_bRoundTerminating && !m_restarting &&
            !m_completing && !m_applyingFinish && !m_replaySettings;
    }
    bool CanBuyThroughoutScenario() const
    {
        if (!Ready() || m_restarting || m_completing || m_applyingFinish) return false;
        return m_phase == Phase::Waiting || m_phase == Phase::Starting ||
            m_phase == Phase::Playing || m_phase == Phase::Advancing ||
            m_phase == Phase::Completing || m_phase == Phase::FreePlay;
    }
    std::uint32_t PassMask(int playerIndex) const
    {
        if (!SelectionReady() || playerIndex < 1 || playerIndex > gpGlobals->maxClients) return 0;
        const auto access = EntityAccess();
        auto* player = dynamic_cast<CBasePlayer*>(CSOL_ScenarioPlayerEntity(playerIndex, access));
        if (!access->Allowed() || !player) return 0;
        const EHANDLE handle(player);
        const bool alive = player->IsAlive() != FALSE;
        if (!access->Allowed() || handle.Get<CBaseEntity>() != player || player->has_disconnected || !alive ||
            player->m_iTeam != CT || (player->pev->flags & (FL_SPECTATOR | FL_DORMANT | FL_KILLME))) return 0;
        std::uint32_t peers{};
        for (int index = 1; index <= gpGlobals->maxClients && index <= 32; ++index)
        {
            if (index == playerIndex) continue;
            auto* peer = dynamic_cast<CBasePlayer*>(CSOL_ScenarioPlayerEntity(index, access));
            if (!access->Allowed() || handle.Get<CBaseEntity>() != player) return 0;
            if (!peer) continue;
            const EHANDLE peerHandle(peer);
            const bool peerAlive = peer->IsAlive() != FALSE;
            if (!access->Allowed() || handle.Get<CBaseEntity>() != player) return 0;
            if (peerHandle.Get<CBaseEntity>() == peer && !peer->has_disconnected && peer->m_iTeam == player->m_iTeam && peerAlive &&
                !(peer->pev->flags & (FL_SPECTATOR | FL_DORMANT | FL_KILLME)))
                peers |= std::uint32_t{1} << (index - 1);
        }
        return peers;
    }
    void RemovePlayer(CBasePlayer& player)
    {
        const int index = player.entindex();
        if (index > 0 && index < static_cast<int>(m_startEquipment.size()))
            m_startEquipment[index] = {};
        for (auto& slot : m_respawns)
            if (slot.player.Get<CBaseEntity>() == &player) slot = {};
        const auto runtime = m_runtime;
        const EHANDLE handle(&player);
        if (runtime->environment) runtime->environment->ReleaseNightFlashlight(player);
        const auto damage = runtime->monsterDamageServices;
        // MP10824660 subtracts this occupant's Boss contribution before
        // player/statistics teardown; a reused client slot starts at zero.
        if (damage) damage->RemoveBossParticipant(handle);
        if (!OwnsRules() || m_runtime != runtime || runtime->Closing() ||
            handle.Get<CBaseEntity>() != &player) return;
        if (runtime->players) runtime->players->Remove(handle);
        else runtime->session->RemovePlayer(handle);
    }
    bool Check(csol::scenario::ConfigError& error) const override
    {
        if (!OwnsRules() || !m_runtime->session->Map().EntityAccessAllowed()) { error = {}; return false; }
        if (CSOL_RulesRejected()) { error.message = CSOL_RulesRejectionReason(); return false; }
        const auto gameplay = m_runtime->gameplay;
        if (gameplay != m_boundGameplay.lock()) { error = {}; return false; }
        if (gameplay && !gameplay->Error().message.empty()) { error = gameplay->Error(); return false; }
        if (gameplay && !gameplay->Active()) { error = {}; return false; }
        const auto events = m_runtime->waveEvents;
        if (!events || events != m_boundWaveEvents.lock()) { error = {}; return false; }
        return events->Check(error);
    }
    void WaveActivated(std::uint16_t id) override
    {
        const auto events = m_runtime->waveEvents;
        csol::scenario::ConfigError status;
        if (Check(status)) events->WaveActivated(id);
    }
    void BeforeSpatialWaveEnd(std::uint16_t id) override
    {
        const auto events = m_runtime->waveEvents;
        csol::scenario::ConfigError status;
        if (Check(status)) events->BeforeSpatialWaveEnd(id);
    }
    bool DrainOrdinaryMonsters(csol::scenario::ConfigError& error) override
    {
        const auto events = m_runtime->waveEvents;
        return Check(error) && events->DrainOrdinaryMonsters(error);
    }
    void WavesChanged(std::span<const std::uint16_t> active) override
    {
        const auto events = m_runtime->waveEvents;
        csol::scenario::ConfigError status;
        if (Check(status)) events->WavesChanged(active);
    }
    void GoalReached(const csol::scenario::GoalTrigger& goal) override
    {
        if (!Ready() || m_restarting || m_completing || m_completionLocked || m_phase != Phase::Playing) return;
        const auto runtime = m_runtime;
        const auto session = runtime->session;
        auto& map = session->Map();
        const auto* tables = map.Tables();
        if (!tables || tables->scenarioType != 4) { GoalReached(); return; }
        const auto gameplay = runtime->gameplay;
        const auto events = runtime->waveEvents;
        const auto access = map.EntityAccess();
        const auto generation = map.RoundGeneration();
        const auto previous = map.ChaosState();
        csol::scenario::ChaosRoomState next;
        csol::scenario::ConfigError error;
        if (!previous || !map.PrepareChaosExit(goal, next, error))
        {
            CSOL_RejectGameRules(error.message.empty() ? "Scenario chaos exit has no route." : error.message.c_str());
            return;
        }
        // MP1139C795/1139DDAE: FinishRound sees the old room. The exit setter
        // runs afterward, and cannot mutate an owner retired by that callback.
        if (!GoalReached()) return;
        if (!Ready() || m_runtime != runtime || runtime->session != session ||
            runtime->gameplay != gameplay || runtime->waveEvents != events || !Check(error) ||
            map.EntityAccess() != access || !access->Allowed() || map.RoundGeneration() != generation ||
            !m_completionLocked || (m_phase != Phase::Advancing && m_phase != Phase::Completing)) return;
        if (!map.CommitChaosExit(goal, *previous, generation, error))
        {
            if (!error.message.empty()) CSOL_RejectGameRules(error.message.c_str());
            return;
        }
        if (m_phase == Phase::Advancing) m_pendingRound = static_cast<std::size_t>(next.room);
    }
    bool GoalReached()
    {
        csol::scenario::ConfigError status;
        if (!Check(status) || !Ready() || m_restarting || m_completing ||
            m_phase != Phase::Playing || m_completionLocked) return false;
        const auto runtime = m_runtime;
        const auto session = runtime->session;
        const auto gameplay = runtime->gameplay;
        const auto events = runtime->waveEvents;
        const auto access = session->Map().EntityAccess();
        const auto round = session->Map().RoundGeneration();
        const auto* tables = m_runtime->session->Map().Tables();
        if (!tables || !tables->mapId || m_roundIndex >= tables->rounds.rows.size() || !gpGlobals ||
            !std::isfinite(gpGlobals->time))
        {
            CSOL_RejectGameRules("Scenario completion has no current round.");
            return false;
        }
        const auto current = [&]()
        {
            csol::scenario::ConfigError error;
            return Ready() && m_runtime == runtime && runtime->session == session &&
                runtime->gameplay == gameplay && runtime->waveEvents == events &&
                session->Map().EntityAccess() == access && access->Allowed() &&
                session->Map().RoundGeneration() == round && session->Map().Tables() == tables && Check(error);
        };
        const auto accepted = [&](bool value, const char* error)
        {
            if (!current()) return false;
            if (!value) CSOL_RejectGameRules(error);
            return value;
        };
        m_completionLocked = true;
        m_completing = true;
        struct CompletionScope { bool& flag; ~CompletionScope() { flag = false; } } completing{m_completing};
        const auto messages = session->Messages();
        if (!accepted(messages.SendRoundClearSound(), "Scenario round-clear sound message failed.")) return false;
        m_iNumCTWins = std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(
            static_cast<std::uint16_t>(m_iNumCTWins) + 1u));
        const auto& chaos = session->Map().ChaosState();
        if (tables->scenarioType == 4 && (!chaos || !tables->chaosRoutes ||
            chaos->route >= tables->chaosRoutes->routes.size()))
        {
            CSOL_RejectGameRules("Scenario chaos completion has no selected route.");
            return false;
        }
        const bool final = tables->scenarioType == 4 ?
            csol::scenario::IsChaosFinalRoom(tables->chaosRoutes->routes[chaos->route], chaos->room) :
            m_roundIndex + 1 >= tables->rounds.rows.size();
        const auto nextRound = std::min(m_roundIndex + 1, tables->rounds.rows.size() - 1);
        const auto nextDisplay = tables->scenarioType == 4 ?
            std::min(m_displayRound + 1, tables->rounds.rows.size() - 1) : nextRound;
        float delay = 7.0f;
        switch (*tables->mapId)
        {
        case 101: case 119: case 134: case 255: case 152: delay = 30.0f; break;
        default: break;
        }
        if (final) delay = m_shortFinalDelay ? 5.0f : 30.0f;
        m_phase = final ? Phase::Completing : Phase::Advancing;
        if (final && !accepted(messages.SendAllRoundsClear(gmsgTextMsg),
            "Scenario final-clear text message failed.")) return false;
        TerminateRound(delay, WINSTATUS_CTS);
        // The loaded Map/TRG remains on the old generation until the deadline.
        // Only a non-final completion publishes a pending BeginRound target.
        // FinishRound alone never advances Chaos's physical controller. Only
        // the g callback's later exit setter can replace this retained room.
        if (!final) m_pendingRound = tables->scenarioType == 4 ? m_roundIndex : nextRound;
        if (!accepted(messages.SendNativeTeamScore(gmsgTeamScore, true, m_iNumCTWins), "Scenario CT score message failed.")) return false;
        if (!accepted(messages.SendNativeTeamScore(gmsgTeamScore, false, m_iNumTerroristWins), "Scenario T score message failed.")) return false;
        // MP11381F7F/113833B0: completion advances the display counter even
        // when Chaos remains on the old physical room until its exit callback.
        m_displayRound = nextDisplay;
        const bool reward = m_rewardRound != 0 && static_cast<std::int64_t>(nextDisplay) == m_rewardRound;
        const bool notified = reward ? messages.SendWaveEvent(std::array<std::uint8_t, 4>{0x1B, 7, 0x83, 0}) :
            messages.SendRoundOutcome(true);
        if (!accepted(notified, "Scenario success message failed.")) return false;
        if (!accepted(gameplay->ScheduleRoundDrain(gpGlobals->time), "Scenario completion could not schedule monster removal.")) return false;
        const bool pastReward = m_rewardRound != 0 && static_cast<std::int64_t>(nextDisplay) + 1 > m_rewardRound;
        if (!accepted(messages.SendRoundRewardState(pastReward), "Scenario reward-state message failed.")) return false;
        // Original113FC5C0 walks living apache entities through Killed. Keep
        // an edict cursor, not a C++ pointer, across arbitrary death callbacks.
        if (!g_engfuncs.pfnFindEntityByString || !g_engfuncs.pfnEntOffsetOfPEntity)
        {
            accepted(false, "Scenario round cleanup cannot enumerate target entities.");
            return false;
        }
        edict_t* cursor{};
        for (;;)
        {
            // ReHLDS FindEntityByString/NUM_FOR_EDICT only use this address
            // as a slot cursor and resume at index+1, even after private free.
            auto* found = FIND_ENTITY_BY_STRING(cursor, "classname", "monster_apache");
            if (!current()) return false;
            if (!found) break;
            cursor = found;
            const EHANDLE handle(found);
            if (found->free) continue;
            const int offset = OFFSET(found);
            if (!current()) return false;
            if (handle.Get() != found || found->free) continue;
            if (!offset) break;
            auto* target = CBaseEntity::Instance(found);
            if (!target) { accepted(false, "Scenario round cleanup found a target without private data."); return false; }
            if (target->pev->health > 0 && !(target->pev->flags & FL_KILLME))
            {
                target->Killed(nullptr, GIB_NORMAL);
                if (!current()) return false;
            }
        }
        // FinishRound belongs to these rules, not the wave-observer registry.
        // Original final HUD/voice/account consumers and special collections
        // remain separate work; no successful account award is manufactured.
        return true;
    }
    bool CompleteMonsterClearPoint(CSOLMonsterDeathCall& call, csol::scenario::ConfigError& error)
    {
        const auto runtime = m_runtime;
        const auto session = runtime->session;
        auto& map = session->Map();
        const auto access = map.EntityAccess();
        const auto round = map.RoundGeneration();
        const auto current = [&]()
        {
            return Ready() && m_runtime == runtime && runtime->session == session &&
                map.EntityAccess() == access && access->Allowed() && map.RoundGeneration() == round &&
                call.BelongsTo(map) && call.Current();
        };
        if (!current() || !Check(error)) return false;
        // The final drain still runs full deaths, but free play cannot fire
        // map progress again or restore the just-removed clearpoint shield.
        if (m_phase == Phase::FreePlay) return true;
        const auto fail = [&](const char* reason)
        {
            if (current() && error.message.empty()) error.message = reason;
            return false;
        };
        // Root effects and current-weapon statistics may replace the type.
        // Resolve it here, after both callbacks, when the death service calls.
        const auto* type = call.Current()->Type();
        bool reached{};
        if (!type || !map.AddMonsterClearPoint(type->clearPoint, reached))
            return fail("scenario death progress is invalid");
        if (!reached) return true;
        const auto found = CSOL_LookupScenarioEntity(nullptr, "trigger_clearpoint", access);
        if (!current()) return false;
        if (!found.valid) return fail("scenario clearpoint lookup was cancelled");
        auto* entity = found.entity;
        if (!entity)
        {
            // zs_deadend takes this branch. FinishRound owns its completion
            // lock; progress remains at 100, including on repeated deaths.
            GoalReached();
            return current() && Check(error);
        }
        auto* trigger = dynamic_cast<CCSOLScenarioClearPoint*>(entity);
        if (!trigger || (trigger->pev->flags & FL_KILLME))
            return fail("scenario clearpoint classname has no valid trigger implementation");
        const EHANDLE handle(trigger);
        const auto revision = trigger->ControlRevision();
        auto* attacker = call.Attacker();
        if (attacker)
        {
            auto* edict = attacker->pev ? attacker->pev->pContainingEntity : nullptr;
            if (!edict) attacker = nullptr;
            else
            {
                const EHANDLE actor(edict);
                if (!g_engfuncs.pfnEntOffsetOfPEntity)
                    return fail("scenario clearpoint activator validation is unavailable");
                const bool hasOffset = OFFSET(edict) != 0;
                if (!current()) return false;
                if (handle.Get<CBaseEntity>() != trigger || (trigger->pev->flags & FL_KILLME) ||
                    trigger->ControlRevision() != revision) return false;
                // 1152C520 uses a bit test for dormancy here, unlike the
                // protection toggle's exact-word player exclusion.
                if (!hasOffset || actor.Get<CBaseEntity>() != attacker || call.Attacker() != attacker)
                    attacker = nullptr;
                else if (!attacker->pev || attacker->pev->pContainingEntity != edict ||
                    (attacker->pev->flags & (FL_DORMANT | FL_KILLME))) attacker = nullptr;
            }
        }
        const bool protect = trigger->OnControls(attacker ? attacker->pev : nullptr) != FALSE;
        if (!current()) return false;
        // Destruction or explicit re-Spawn cancels the old invocation.
        if (handle.Get<CBaseEntity>() != trigger || (trigger->pev->flags & FL_KILLME) ||
            trigger->ControlRevision() != revision) return false;
        if (protect)
        {
            const bool applied = runtime->SetClearPointProtection(true);
            if (!current()) return false;
            if (!applied) return fail("scenario clearpoint protection could not be applied");
        }
        // Presence of the trigger consumes progress even with nogodmode.
        // Do not re-test progress after nested valid death callbacks.
        return map.ConsumeMonsterClearPoint(round);
    }
    void ApplyMovement(CBasePlayer& player, float weaponSpeed)
    {
        // GetIntoGame resets speed before JOINED and before the real Spawn;
        // the initial UNASSIGNED Spawn also has no selected character yet.
        if (player.has_disconnected || player.m_bJustConnected || player.m_iTeam == UNASSIGNED || player.m_iTeam == SPECTATOR ||
            player.m_iJoiningState != JOINED || (player.pev->flags & (FL_SPECTATOR | FL_KILLME))) return;
        const auto runtime = m_runtime;
        const auto session = runtime->session;
        const auto profiles = runtime->players;
        const EHANDLE handle(&player);
        // ClientDisconnect retires the upgrade state before the native SDK
        // holsters/removes weapons and calls ResetMaxSpeed. That callback is
        // valid cleanup, even while has_disconnected is still false.
        if (profiles && profiles->WasRemoved(handle)) return;
        // The original active status-ring branch precedes upgrades and
        // character speed; native observer/freeze rules already ran above.
        if (profiles && gpGlobals)
        {
            bool limited{};
            csol::scenario::ConfigError error;
            if (!profiles->ApplyMonsterStatusMovement(player, weaponSpeed, gpGlobals->time, limited, error))
            { CSOL_RejectGameRules(error.message.c_str()); return; }
            if (limited)
            {
                profiles->LimitSirenSpeed(player, gpGlobals->time);
                return;
            }
        }
        // StandAlone1080DD40 takes the native selected weapon speed. Existing
        // status/freeze/observer restrictions keep their higher-priority path;
        // without a prepared frame owner the original scenario path follows.
        const auto standalone = CSOL_ActionStaminaRunSpeed(runtime, player, weaponSpeed);
        if (!OwnsRules() || m_runtime != runtime || runtime->session != session ||
            runtime->players != profiles || handle.Get<CBaseEntity>() != &player ||
            (profiles && profiles->WasRemoved(handle))) return;
        if (standalone)
        {
            float speed = *standalone;
            if (csol::scenario::enchant::Enabled())
            {
                const float bonus = csol::scenario::enchant::fx::PlayerSpeed(player);
                if (bonus != 1.f) speed = csol::scenario::skills::CharacterActionMaxSpeed(player, speed * bonus);
            }
            player.pev->maxspeed = speed * csol::raid::Speed(player);
            if (profiles && gpGlobals) profiles->LimitSirenSpeed(player, gpGlobals->time);
            return;
        }
        const auto players = session->Players();
        const auto state = players ? players->Upgrades(handle) : nullptr;
        const bool applied = state && state->ApplyMovement(weaponSpeed);
        if (!OwnsRules() || m_runtime != runtime || runtime->session != session ||
            runtime->players != profiles || session->Players() != players ||
            handle.Get<CBaseEntity>() != &player || (profiles && profiles->WasRemoved(handle))) return;
        if (!applied)
            CSOL_RejectGameRules("Scenario player movement upgrade state is unavailable.");
        else if (profiles && gpGlobals)
        {
            const float absolute = profiles->SkillAbsoluteSpeed(handle, gpGlobals->time);
            float speed = absolute > 0 ? absolute : player.pev->maxspeed;
            speed += profiles->SkillSpeed(handle, gpGlobals->time);
            if (csol::scenario::enchant::Enabled()) speed *= csol::scenario::enchant::fx::PlayerSpeed(player);
            player.pev->maxspeed = csol::scenario::skills::CharacterActionMaxSpeed(player, speed) * csol::raid::Speed(player);
            profiles->LimitSirenSpeed(player, gpGlobals->time);
        }
    }
private:
    // selectedId: the vote row's numeric ID. maplist names some files twice
    // (zs_decoy 113 and 197), so a file name alone cannot select the row.
    bool ChangeScenarioMap(const char* name, std::optional<int> selectedId = {})
    {
        if (!Ready() || m_bGameOver || !name || !csol::scenario::map_vote::ValidMapName(name) ||
            !g_engfuncs.pfnLoadFileForMe || !g_engfuncs.pfnFreeFile ||
            !g_engfuncs.pfnIsMapValid || !g_engfuncs.pfnCVarSetString ||
            !g_engfuncs.pfnChangeLevel) return false;
        const auto runtime = m_runtime;
        const auto session = runtime->session;
        const auto gameplay = runtime->gameplay;
        const auto access = session->Map().EntityAccess();
        const auto round = session->Map().RoundGeneration();
        const auto current = [&]()
        {
            return Ready() && m_runtime == runtime && runtime->session == session && runtime->gameplay == gameplay &&
                session->Map().EntityAccess() == access && access->Allowed() &&
                session->Map().RoundGeneration() == round;
        };
        int length{};
        const auto release = g_engfuncs.pfnFreeFile;
        std::unique_ptr<unsigned char, decltype(release)> bytes(
            g_engfuncs.pfnLoadFileForMe("resource/maplist.csv", &length), release);
        if (!current() || !bytes || length <= 0 || length > 8 * 1024 * 1024) return false;
        csol::scenario::MapCatalog catalog;
        csol::scenario::ConfigError error;
        if (!csol::scenario::ReadMapCatalog(
            std::string_view(reinterpret_cast<const char*>(bytes.get()), length), catalog, error))
            return false;
        csol::scenario::AppendHostEventMaps(catalog); // user-approved event-map identity
        auto mapId = selectedId ? selectedId : catalog.UniqueMapId(name);
        if (!mapId) return false;
        if (m_runtime->session->Difficulty().Classic())
        {
            if (!selectedId && *mapId >= 74 && *mapId <= 76) *mapId += 16000;
            const auto* original = csol::scenario::FindClassicMap(*mapId);
            if (!original || !g_engfuncs.pfnGetFileSize || !csol::scenario::ClassicFilesPresent(*original,
                [&](const char* file) { return current() && g_engfuncs.pfnGetFileSize(file) > 0; }) ||
                !current()) return false;
        }
        const auto* variant = csol::scenario::FindSurvivalMapVariant(*mapId);
        if (variant && std::string_view(name) != variant->tableName &&
            (selectedId || std::string_view(name) != variant->bsp)) return false;
        const char* bsp = variant ? variant->bsp : name;
        const auto* row = catalog.Find(variant ? variant->mapId : *mapId);
        if (!row || row->fileName != bsp || !CCSOLScenarioGameplay::SupportsMap(bsp, row->scenarioType))
            return false;
        bytes.reset();
        if (!current()) return false;
        const bool exists = IS_MAP_VALID(const_cast<char*>(bsp)) != FALSE;
        if (!current() || !exists) return false;
        // Consume the request before entering the engine, which can invoke
        // hooks and retire these rules. A void return is not map-load success.
        m_phase = Phase::Complete;
        m_flRestartRoundTime = 0;
        m_bGameOver = true;
        // The next map's catalog lookup reads this selection.
        CVAR_SET_STRING("csol_scenario_map_id", std::to_string(*mapId).c_str());
        if (!current()) return false;
        CHANGE_LEVEL(const_cast<char*>(bsp), nullptr);
        return true;
    }
    bool UpdateAdminMapVote()
    {
        if (m_adminMapVote == AdminMapVote::Idle) return !m_bGameOver;
        if (!Ready() || m_runtime->gameplay->Busy() || m_runtime->session->Busy()) return false;
        const auto runtime = m_runtime;
        const auto session = runtime->session;
        const auto gameplay = runtime->gameplay;
        const auto access = session->Map().EntityAccess();
        const auto round = session->Map().RoundGeneration();
        const auto current = [&]()
        {
            return Ready() && m_runtime == runtime && runtime->session == session && runtime->gameplay == gameplay &&
                session->Map().EntityAccess() == access && access->Allowed() &&
                session->Map().RoundGeneration() == round;
        };
        m_applyingFinish = true;
        struct FinishScope { bool& flag; ~FinishScope() { flag = false; } } scope{m_applyingFinish};
        if (m_adminMapVote == AdminMapVote::Requested)
        {
            const auto profile = runtime->RuleProfile();
            const bool started = profile && CSOL_StartScenarioMapVote(*profile);
            if (!current()) return false;
            m_adminMapVote = started ? AdminMapVote::Open : AdminMapVote::Idle;
            if (!started)
            {
                UTIL_ClientPrintAll(HUD_PRINTTALK,
                    "[大灾变] 无法发起投票：没有其他可用地图或投票资源未就绪。\n");
                return current();
            }
        }
        const auto winner = CSOL_UpdateScenarioMapVote();
        if (!current()) return false;
        if (CSOL_ScenarioMapVoteActive()) return true;
        m_adminMapVote = AdminMapVote::Idle;
        if (winner)
        {
            if (ChangeScenarioMap(winner->mapName.c_str(), winner->id) || !current()) return false;
            UTIL_ClientPrintAll(HUD_PRINTTALK,
                "[大灾变] 投票选中的地图已不可用，继续当前地图。\n");
        }
        return current();
    }
    void ApplyFinishPolicy()
    {
        if (!Ready() || m_phase != Phase::Completing || m_applyingFinish || m_runtime->gameplay->Busy()) return;
        const auto runtime = m_runtime;
        const auto session = runtime->session;
        const auto gameplay = runtime->gameplay;
        const auto access = session->Map().EntityAccess();
        const auto round = session->Map().RoundGeneration();
        const auto current = [&]()
        {
            return Ready() && m_runtime == runtime && runtime->session == session && runtime->gameplay == gameplay &&
                session->Map().EntityAccess() == access && access->Allowed() && session->Map().RoundGeneration() == round;
        };
        m_applyingFinish = true;
        struct FinishScope { bool& flag; ~FinishScope() { flag = false; } } scope{m_applyingFinish};
        // Consume the deadline before any engine callback. FreePlay and
        // Complete both reject RestartRound and repeated completion.
        m_phase = Phase::Complete;
        m_flRestartRoundTime = 0;
        CSOLScenarioFinishPolicy policy;
        std::optional<int> votedMapId;
        const char* warning{};
        bool policyValid = CSOL_RequestedScenarioFinishPolicy(policy);
        if (policyValid && policy.action == CSOLScenarioFinishAction::Vote)
        {
            if (!m_mapVoteStarted)
            {
                const auto profile = m_runtime->RuleProfile();
                m_mapVoteStarted = profile && CSOL_StartScenarioMapVote(*profile);
                if (!current()) return;
            }
            if (m_mapVoteStarted)
            {
                const auto winner = CSOL_UpdateScenarioMapVote();
                if (!current()) return;
                // A menu/cvar hook can override policy while a packet is sent.
                // Re-read before committing a vote-selected ChangeLevel.
                policyValid = CSOL_RequestedScenarioFinishPolicy(policy);
                if (policyValid && policy.action == CSOLScenarioFinishAction::Vote)
                {
                    if (CSOL_ScenarioMapVoteActive())
                    {
                        m_phase = Phase::Completing;
                        m_flRestartRoundTime = std::max(0.001f, gpGlobals->time);
                        return;
                    }
                    if (winner)
                    {
                        policy.action = CSOLScenarioFinishAction::ChangeMap;
                        votedMapId = winner->id;
                        std::copy(winner->mapName.begin(), winner->mapName.end(), policy.nextMap.begin());
                    }
                    else policy.action = CSOLScenarioFinishAction::FreePlay;
                }
                else
                {
                    CSOL_CancelScenarioMapVote();
                    CSOL_UpdateScenarioMapVote();
                    if (!current()) return;
                }
            }
            else
            {
                policy.action = CSOLScenarioFinishAction::FreePlay;
                warning = "No other validated scenario destination is available; retaining this map for free play.";
            }
        }
        else if (m_mapVoteStarted)
        {
            CSOL_CancelScenarioMapVote();
            CSOL_UpdateScenarioMapVote();
            if (!current()) return;
        }
        m_mapVoteStarted = false;
        if (!policyValid)
            warning = "Invalid finish policy or next mode; retaining this scenario for free play.";
        else if (policy.action == CSOLScenarioFinishAction::Replay)
        {
            const auto* tables = session->Map().Tables();
            // Release the completion guard only around the queued request;
            // no callbacks or gameplay reset execute from RequestReplay.
            m_applyingFinish = false;
            const bool accepted = tables && tables->mapId && RequestReplay(*tables->mapId);
            m_applyingFinish = true;
            if (accepted) return;
            warning = "Scenario replay settings are unavailable; retaining this map for free play.";
        }
        else if (policy.action == CSOLScenarioFinishAction::ChangeMap)
        {
            if (ChangeScenarioMap(policy.nextMap.data(), votedMapId) || !current()) return;
            warning = "Next scenario map is unavailable or unsupported; retaining this map for free play.";
        }
        if (!current()) return;
        m_phase = Phase::FreePlay;
        m_bGameOver = false;
        m_bFreezePeriod = FALSE;
        m_bGameStarted = true;
        // Retain the end-round gate: Gameplay drains old monsters without
        // running TRG/waves, and their ordinary damage remains suppressed.
        m_bRoundTerminating = true;
        const bool unprotected = runtime->SetClearPointProtection(false);
        if (!current()) return;
        if (!unprotected)
        {
            CSOL_RejectGameRules("Scenario free-play protection could not be removed.");
            return;
        }
        ForPlayers([&](CBasePlayer& player)
        {
            if (!current() || m_phase != Phase::FreePlay) return;
            const EHANDLE handle(&player);
            const bool spawnable = Spawnable(player);
            if (!current() || handle.Get<CBaseEntity>() != &player || !spawnable) return;
            if (player.pev->deadflag != DEAD_NO)
            {
                if (!PreparePlayer(player) || !current() || handle.Get<CBaseEntity>() != &player) return;
                player.RoundRespawn();
                return;
            }
            player.m_bCanShoot = true;
            player.ResetMaxSpeed();
            if (!current() || handle.Get<CBaseEntity>() != &player) return;
            player.SyncRoundTimer();
        });
        if (!current()) return;
        if (warning && g_engfuncs.pfnAlertMessage) ALERT(at_console, "[CSOL] %s\n", warning);
    }
    bool OwnsRules() const { return g_pGameRules == this && !m_runtime->Closing(); }
    bool SelectionReady() const
    {
        return !m_runtime->Closing() && g_pGameRules == this && !CSOL_RulesRejected() && m_phase != Phase::Loading &&
            m_runtime->session->State() == CSOLScenarioSessionState::Active && m_runtime->players &&
            m_runtime->players->Active() && m_iSpawnPointCount_CT > 0;
    }
    bool Ready() const
    {
        return SelectionReady() && m_phase != Phase::Selecting &&
            m_runtime->gameplay && m_runtime->gameplay->Active() && m_runtime->waveEvents;
    }
    bool Spawnable(CBasePlayer& player) const
    {
        int classId{};
        return player.m_iTeam == CT && player.m_iJoiningState == JOINED &&
            !player.m_bJustConnected && !player.has_disconnected &&
            !(player.pev->flags & (FL_DORMANT | FL_KILLME)) &&
            player.m_iMenu != Menu_ChooseAppearance && CSOL_CharacterScenarioClass(&player, classId, EntityAccess()) &&
            g_pGameRules == this && HasCharacterClass(classId);
    }
    struct RespawnSlot
    {
        EHANDLE player;
        int userid{}, spawns{};
        std::uint64_t round{};
        csol::scenario::respawn::Clock clock;
    };
    bool RefreshRevivalTeam()
    {
        if (!Ready()) return false;
        const auto runtime = m_runtime;
        const auto session = runtime->session;
        const auto access = session->Map().EntityAccess();
        const auto round = session->Map().RoundGeneration();
        int aliveT{}, aliveCt{}, deadT{}, deadCt{};
        InitializePlayerCounts(aliveT, aliveCt, deadT, deadCt);
        if (!Ready() || m_runtime != runtime || runtime->session != session ||
            !access->Allowed() || session->Map().EntityAccess() != access ||
            session->Map().RoundGeneration() != round) return false;
        m_aliveCt = aliveCt;
        runtime->ctCounts = {aliveCt, aliveCt + deadCt, true};
        return aliveCt > 0;
    }
    RespawnSlot* RespawnState(CBasePlayer& player, bool create)
    {
        if (!Ready() || !g_engfuncs.pfnGetPlayerUserId) return nullptr;
        const auto runtime = m_runtime;
        const auto session = runtime->session;
        const auto access = session->Map().EntityAccess();
        const auto round = session->Map().RoundGeneration();
        const EHANDLE handle(&player);
        const int index = player.entindex();
        if (!Ready() || m_runtime != runtime || handle.Get<CBaseEntity>() != &player || index < 1 || index > 32)
            return nullptr;
        const int userid = GETPLAYERUSERID(player.edict());
        if (!Ready() || m_runtime != runtime || runtime->session != session ||
            !access->Allowed() || session->Map().EntityAccess() != access || session->Map().RoundGeneration() != round ||
            handle.Get<CBaseEntity>() != &player || player.has_disconnected || userid <= 0 ||
            (player.pev->flags & (FL_KILLME | FL_DORMANT))) return nullptr;
        auto& slot = m_respawns[index];
        if (slot.player.Get<CBaseEntity>() != &player || slot.userid != userid || slot.round != round ||
            slot.spawns != player.m_iNumSpawns)
        {
            slot = {};
            if (!create) return nullptr;
            slot.player = handle;
            slot.userid = userid;
            slot.round = round;
            slot.spawns = player.m_iNumSpawns;
        }
        return &slot;
    }
    template<class Action> void ForPlayers(Action action)
    {
        if (!Ready() || !gpGlobals) return;
        const auto runtime = m_runtime;
        const auto session = runtime->session;
        const auto players = runtime->players;
        const auto gameplay = runtime->gameplay;
        const auto access = session->Map().EntityAccess();
        const auto round = session->Map().RoundGeneration();
        const int clientCount = gpGlobals->maxClients;
        const auto current = [&]()
        {
            return Ready() && m_runtime == runtime && runtime->session == session && runtime->players == players &&
                runtime->gameplay == gameplay && access->Allowed() && session->Map().EntityAccess() == access &&
                session->Map().RoundGeneration() == round;
        };
        for (int index = 1; index <= clientCount && current(); ++index)
        {
            auto* player = dynamic_cast<CBasePlayer*>(CSOL_ScenarioPlayerEntity(index, access));
            if (!current()) return;
            if (player && !(player->pev->flags & (FL_DORMANT | FL_KILLME))) action(*player);
        }
    }
    bool PreparePlayer(CBasePlayer& player)
    {
        const auto runtime = m_runtime;
        const auto players = runtime->players;
        const auto session = runtime->session;
        const auto access = session->Map().EntityAccess();
        const auto round = session->Map().RoundGeneration();
        const EHANDLE handle(&player);
        const bool prepared = players && players->Prepare(player);
        if (!OwnsRules() || m_runtime != runtime || runtime->players != players || runtime->session != session ||
            !access->Allowed() || session->Map().EntityAccess() != access || session->Map().RoundGeneration() != round ||
            handle.Get<CBaseEntity>() != &player) return false;
        if (prepared) return true;
        if (!players) CSOL_RejectGameRules("Scenario player authority is unavailable.");
        else if (!players->Error().message.empty()) CSOL_RejectGameRules(players->Error().message.c_str());
        return false;
    }
    bool InitializeFirstRoom()
    {
        if (!OwnsRules() || CSOL_RulesRejected() || m_phase == Phase::Loading ||
            m_runtime->session->State() != CSOLScenarioSessionState::Active ||
            !m_runtime->players || !m_runtime->players->Active()) return false;
        const auto runtime = m_runtime;
        const auto session = runtime->session;
        auto& map = session->Map();
        const auto* tables = map.Tables();
        if (!tables || !map.EntityAccessAllowed()) return false;
        if (tables->scenarioType != 4 || map.ChaosState()) return true;
        if (map.State() != CSOLScenarioMapState::EntitiesCollected) return false;
        const auto players = runtime->players;

        float routeOverride{};
        if (!CSOL_RequestedChaosRoute(routeOverride))
        {
            CSOL_RejectGameRules("Invalid zbs_rrr_set for initial Chaos route selection.");
            return false;
        }
        // MP1137FDD1..1137FDF0: a positive override does not consume rand().
        const auto random = routeOverride > 0 ? 0u : static_cast<std::uint32_t>(std::rand());
        csol::scenario::ConfigError error;
        if (!map.InitializeChaosRoute(routeOverride, random, error))
        {
            CSOL_RejectGameRules(error.message.c_str());
            return false;
        }
        m_roundIndex = static_cast<std::size_t>(map.ChaosState()->room);
        const auto access = map.EntityAccess();
        const auto generation = map.RoundGeneration();
        return UpdateSpawnCapacity(m_roundIndex) && OwnsRules() && m_runtime == runtime &&
            runtime->session == session && map.EntityAccess() == access && access->Allowed() &&
            map.RoundGeneration() == generation && runtime->players == players && players->Active();
    }
    bool UpdateSpawnCapacity(std::size_t round)
    {
        const auto runtime = m_runtime;
        const auto session = runtime->session;
        const auto players = runtime->players;
        const auto access = session->Map().EntityAccess();
        const auto generation = session->Map().RoundGeneration();
        const auto current = [&]
        {
            return OwnsRules() && !CSOL_RulesRejected() && m_runtime == runtime &&
                runtime->session == session && session->Map().EntityAccess() == access &&
                access->Allowed() && session->Map().RoundGeneration() == generation &&
                runtime->players == players && players && players->Active();
        };
        if (!current()) return false;
        const auto* tables = session->Map().Tables();
        csol::scenario::RoundSettings settings;
        csol::scenario::ConfigError error;
        if (!tables || !csol::scenario::ReadRoundSettings(tables->rounds, round, settings, error))
        {
            CSOL_RejectGameRules("Scenario team capacity has no current round settings.");
            return false;
        }
        const auto count = session->Map().SpawnPoints().PlayerPointCount(CT, settings.playerSpawn);
        if (!current()) return false;
        if (!count || count > 128)
        {
            CSOL_RejectGameRules("Scenario CT spawn group is empty or exceeds its point limit.");
            return false;
        }
        // A spawn group is a set of reusable locations, not a player limit.
        // The scenario selector tries clear points then its original fallback;
        // allied movement is handled independently on server and client.
        const auto capacity = std::min(gpGlobals->maxClients, 32);
        const auto cameras = UTIL_CountEntities("trigger_camera");
        if (!current()) return false;
        m_iSpawnPointCount_CT = capacity;
        m_iSpawnPointCount_Terrorist = 0;
        m_bMapHasCameras = cameras;
        m_bLevelInitialized = true;
        return true;
    }
    bool FailGameplay()
    {
        if (!OwnsRules()) return false;
        if (!m_runtime->gameplay)
        {
            CSOL_RejectGameRules("Scenario gameplay owner is unavailable.");
            return false;
        }
        // Busy entry and a callback which retires the current operation return
        // false without an error. They must stop this caller, not reject the
        // still-current rules or poison a replacement dispatcher generation.
        const auto& error = m_runtime->gameplay->Error().message;
        if (!error.empty()) CSOL_RejectGameRules(error.c_str());
        return false;
    }
    void FailSession()
    {
        if (!OwnsRules()) return;
        const auto& error = m_runtime->session->Error();
        ALERT(at_error, "CSOL scenario resource '%s': %s\n",
            error.path.c_str(), error.detail.message.c_str());
        if (!OwnsRules()) return;
        CSOL_RejectGameRules(error.detail.message.c_str());
    }
    std::shared_ptr<CCSOLScenarioRuntime> m_runtime;
    std::weak_ptr<csol::scenario::TriggerWaveEvents> m_boundWaveEvents;
    std::weak_ptr<CCSOLScenarioGameplay> m_boundGameplay;
    Phase m_phase{Phase::Loading};
    enum class AdminMapVote { Idle, Requested, Open };
    AdminMapVote m_adminMapVote{AdminMapVote::Idle};
    bool m_mapVoteStarted{};
    std::size_t m_roundIndex{};
    std::size_t m_displayRound{}; // zero-based manager+288; distinct from Chaos physical room
    std::optional<std::size_t> m_pendingRound;
    std::unique_ptr<CCSOLScenarioReplaySettings> m_replaySettings;
    csol::scenario::consumables::Continuation m_continuation;
    std::array<std::optional<std::uint16_t>, 2> m_teamKillsSent;
    float m_teamKillsNext{-1.0f};
    std::int32_t m_rewardRound{};
    bool m_shortFinalDelay{};
    int m_aliveCt{};
    float m_freezeUntil{};
    csol::scenario::RoundClock m_roundClock;
    csol::music::Countdown m_musicCountdown;
    csol::scenario::custom::SnapshotPtr m_timeSettings;
    csol::scenario::custom::TimeCycleControls m_timeControls;
    csol::scenario::custom::ChallengeCycle m_timeCycle;
    std::uint64_t m_timeRound{}, m_timePublishedRound{}, m_timePublishedCycle{};
    csol::scenario::custom::Phase m_timePublishedPhase{csol::scenario::custom::Phase::Ended};
    int m_timeMessage{};
    std::uint32_t m_timeRevision{};
    csol::scenario::custom::PhaseDisplayOwner m_timeDisplayOwner;
    std::uint64_t m_timeSentRound{}, m_timeSentCycle{};
    csol::scenario::custom::Phase m_timeSentPhase{csol::scenario::custom::Phase::Ended};
    bool m_timeSentPreparing{},m_timeSending{},m_timePrepared{},m_timeUpdating{},m_timeInvalidReported{},m_timeUnavailableReported{};
    std::uint64_t m_timeMusicChallenge{}, m_timeMusicCycle{};
    csol::music::NightChoice m_timeMusicChoice{};
    float m_damageScale{1.0f}, m_damageScaleAt{};
    bool m_restarting{}, m_completionLocked{}, m_completing{}, m_applyingFinish{};
    struct StartEquipment
    {
        EHANDLE player;
        std::uint64_t round{};
        int spawns{};
        bool randomize{};
        bool pending{};
        bool issued{};

        bool Matches(const CBasePlayer& candidate, std::uint64_t currentRound) const
        {
            return !issued && round == currentRound && player.Get<CBaseEntity>() == &candidate &&
                spawns == candidate.m_iNumSpawns;
        }
    };
    std::array<StartEquipment, 33> m_startEquipment{};
    std::array<bool, 33> m_givingDefaultPrimary{};
    std::array<RespawnSlot, 33> m_respawns{};
    EHANDLE m_automaticSpawn;
    std::uint64_t m_automaticSpawnRound{}, m_automaticSpawnLife{};
    bool m_respawning{};
    bool m_itemsPrepared{};
};
}

#ifdef GOLDCRAFT_POSTGRES
namespace csol::scenario::consumables
{
namespace
{
class LiveItems final : public Gateway
{
    static CCSOLScenarioRules* Rules()
    {
        return dynamic_cast<CCSOLScenarioRules*>(g_pGameRules);
    }
public:
    bool Read(unsigned slot, HostSnapshot& value) const override
    {
        const auto* rules = Rules();
        return rules && rules->ReadItems(slot, value);
    }
    std::optional<persistence::Owner> Owner(unsigned slot) const override
    {
        CBasePlayer* player{};
        return loot::BoundOwner(slot, player);
    }
    bool PrepareRevival(const Effect& effect) const override
    {
        const auto* rules = Rules();
        return rules && rules->PrepareItem(effect);
    }
    bool PrepareRetry(const Effect& effect) const override { return PrepareRevival(effect); }

    Applied ApplyRevival(const Effect& effect) noexcept override
    {
        auto* rules = Rules();
        try { return rules ? rules->SpendRevival(effect) : Applied::Declined; }
        catch (...) { return Applied::Indeterminate; }
    }
    Applied ApplyRetry(const Effect& effect) noexcept override
    {
        auto* rules = Rules();
        try { return rules ? rules->SpendRetry(effect) : Applied::Declined; }
        catch (...) { return Applied::Indeterminate; }
    }
    void StorageNotice(const Stamp& stamp, persistence::Outcome outcome) noexcept override
    {
        CBasePlayer* player{};
        if (loot::BoundOwner(stamp.owner.slot, player) == stamp.owner && player)
            ClientPrint(player->pev, HUD_PRINTTALK, persistence::Message(outcome));
    }
};
}
Gateway& LiveGateway()
{
    static LiveItems gateway;
    return gateway;
}
}
#endif

CSOLScenarioSdkScope::CSOLScenarioSdkScope() : CSOLScenarioSdkScope(g_pGameRules)
{
    // FreeGameRules may already have unpublished the map. Entry without a raw
    // global pointer must still remember that its entity permission is closed.
    if (!g_pGameRules && entityRules)
    {
        m_record = entityRules;
        m_rules = m_record->rules;
        ++m_record->runtime->m_operations;
        m_access = m_record->runtime->session->Map().EntityAccess();
    }
}

CSOLScenarioSdkScope::CSOLScenarioSdkScope(CGameRules* rules)
{
    ++sdkDepth;
    Bind(rules);
}

void CSOLScenarioSdkScope::Bind(CGameRules* rules)
{
    if (m_record) --m_record->runtime->m_operations;
    m_rules = rules;
    m_record = FindScenarioRules(rules);
    m_access.reset();
    if (m_record)
    {
        ++m_record->runtime->m_operations;
        m_access = m_record->runtime->session->Map().EntityAccess();
    }
}

CSOLScenarioSdkScope::~CSOLScenarioSdkScope()
{
    if (m_record) --m_record->runtime->m_operations;
    --sdkDepth;
    // In particular, OnFree returns BEFORE the engine releases private data.
    // Never turn a scope destructor into a collection boundary.
}

bool CSOLScenarioSdkScope::Current() const
{
    if (g_pGameRules != m_rules) return false;
    if (!m_record) return true;
    return !m_record->retired && !m_record->runtime->Closing() && m_access &&
        m_access->Allowed() && m_access == m_record->runtime->session->Map().EntityAccess();
}

void CSOLScenarioSdkScope::RequestClose()
{
    if (m_record) m_record->runtime->RequestClose();
}

CSOLScenarioWorldScope::CSOLScenarioWorldScope(CSOLScenarioSdkScope& scope, bool world, const edict_s* entity,
    bool attachToDispatch)
    : m_scope(scope), m_entity(entity), m_world(world)
{
    if (!m_world) return;
    if (attachToDispatch && installingWorld && installingWorld->m_entity == entity)
    {
        m_parent = installingWorld;
        return; // DispatchSpawn -> CWorld::Spawn -> Precache, same transaction.
    }
    m_serial = ++worldSerial;
    m_previous = installingWorld;
    installingWorld = this;
}

CSOLScenarioWorldScope::~CSOLScenarioWorldScope()
{
    if (m_world && !m_parent) installingWorld = m_previous;
}

bool CSOLScenarioWorldScope::Current() const
{
    if (!m_world) return m_scope.Current();
    if (m_parent) return m_parent->Current();
    return !m_failed && m_serial == worldSerial && (!m_installed || m_scope.Current());
}

bool CSOLScenarioWorldScope::Install()
{
    if (m_parent) return m_parent->Install();
    if (!m_world || !Current()) return false;
    if (m_installed || m_installing) { m_failed = true; return false; }
    m_installing = true;
    struct InstallResult
    {
        bool& failed; bool& installing; bool success{};
        ~InstallResult() { failed = !success; installing = false; }
    } result{m_failed, m_installing};
    FreeGameRules(&g_pGameRules);
    if (!Current() || g_pGameRules) return false;
    auto* candidate = InstallGameRules();
    if (!candidate || !Current() || g_pGameRules)
    {
        // A nested world owns its published rules. Dispose only the returned,
        // unpublished candidate; never overwrite the nested world's pointer.
        if (candidate != g_pGameRules) FreeGameRules(&candidate);
        return false;
    }
    g_pGameRules = candidate;
    entityRules = FindScenarioRules(candidate);
    m_scope.Bind(candidate);
    CSOL_PrecacheGameRules();
    const auto record = FindScenarioRules(candidate);
    if (m_failed || m_serial != worldSerial || g_pGameRules != candidate ||
        (record && record->runtime->Closing())) return false;
    // BeginMap created a fresh token during Precache. Bind it deliberately;
    // ordinary dispatches never refresh their captured token on cancellation.
    m_scope.Bind(candidate);
    CSOL_BeginBreakableGrenadeMap(record ? record->runtime->session->Map().EntityAccess() : nullptr);
    m_installed = true;
    result.success = Current();
    return result.success;
}

bool CSOL_InstallWorldRules()
{
    return installingWorld && installingWorld->Install();
}

bool CSOL_ScenarioWorldCurrent()
{
    return !installingWorld || installingWorld->Current();
}

bool CSOL_ScenarioInventoryCleanupAllowed()
{
    if (const auto record = FindScenarioRules(g_pGameRules))
        return !record->retired && !record->runtime->Closing();
    // Between teardown and world installation, ordinary weapon objects have
    // no owner token. Do not chase their old inventory when rules are absent.
    return g_pGameRules || scenarioRules.empty();
}

CGameRules* CSOL_ScenarioOwnerRules(const CCSOLMonsterPool* pool)
{
    for (const auto& record : scenarioRules)
        if (&record->runtime->session->Monsters() == pool) return record->rules;
    return nullptr;
}

CGameRules* CSOL_ScenarioOwnerRules(const CCSOLScenarioSession* session)
{
    for (const auto& record : scenarioRules)
        if (record->runtime->session.get() == session) return record->rules;
    return nullptr;
}

CGameRules* CSOL_ScenarioOwnerRules(const CCSOLScenarioMap* map)
{
    for (const auto& record : scenarioRules)
        if (&record->runtime->session->Map() == map) return record->rules;
    return nullptr;
}

CGameRules* CSOL_ScenarioOwnerRules(const CSOLScenarioEntityAccess* access)
{
    for (const auto& record : scenarioRules)
        if (record->runtime->session->Map().EntityAccess().get() == access) return record->rules;
    return nullptr;
}

bool CSOL_RetireScenarioRules(CGameRules** rules)
{
    if (!rules || !*rules) return false;
    const auto record = FindScenarioRules(*rules);
    if (!record) return false;
    // All slots are detached before the first callback. Never keep a pointer
    // to a caller's stack variable, and never publish retired rules again.
    const bool published = g_pGameRules == record->rules;
    *rules = nullptr;
    if (published)
    {
        CSOL_ResetBodyStains();
        entityRules = record;
        g_pGameRules = nullptr;
    }
    record->retired = true;
    record->runtime->RequestClose();
    return true;
}

void CSOL_CollectRetiredScenarioRules()
{
    if (sdkDepth || collectingRules) return;
    csol::rooms::worker.Poll();
    if (std::none_of(scenarioRules.begin(), scenarioRules.end(),
        [](const auto& record) { return record->retired && !record->deleting; })) return;
    collectingRules = true;
    struct CollectionScope { ~CollectionScope() { collectingRules = false; } } scope;
    // Callback-created records are left for the next boundary. A stable shared
    // record also prevents a cleanup callback from invalidating this iterator.
    const std::vector<std::shared_ptr<CSOLScenarioRulesRecord>> pending(scenarioRules.begin(), scenarioRules.end());
    for (const auto& record : pending)
    {
        if (!record->retired || record->deleting || !record->runtime->TryFinalize()) continue;
        record->deleting = true;
        auto* rules = record->rules;
        // The retirement record is the unique raw owner. Do not reenter the
        // FreeGameRules hook or repeat any caller-slot write during deletion.
        delete rules;
        record->rules = nullptr;
        scenarioRules.remove(record);
    }
}

void CSOL_ShutdownScenarioRules()
{
    // ReHLDS has returned from FreeAllEntPrivateData before this callback.
    // Normal shutdown does not otherwise call FreeGameRules for current rules.
    csol::rooms::worker.Detach();
    CSOL_RetireScenarioRules(&g_pGameRules);
    CSOL_CollectRetiredScenarioRules();
    csol::scenario::loot::Shutdown();
    csol::scenario::enchant::Shutdown();
    CSOL_ShutdownGameplaySettings();
}

bool CSOL_RulesRejected() { return rejection[0] != '\0'; }
const char* CSOL_RulesRejectionReason() { return rejection.data(); }

void CSOL_RejectGameRules(const char* reason)
{
    if (CSOL_RulesRejected()) return;
    Q_strncpy(rejection.data(), reason && *reason ? reason : "Game mode initialization failed",
        rejection.size());
    rejection.back() = '\0';
    ALERT(at_error, "CSOL map rejected: %s. Fix the configuration and reload the map.\n",
        rejection.data());
}

CGameRules* CSOL_CreateGameRules()
{
    rejection = {};
    // 11433D70 drops an already-applied chapter carry-over table first.
    CSOL_ChapterCarryRulesCreated();
    // The standalone training path has no multiplayer plugin policy.
    if (!gpGlobals->deathmatch) return new CHalfLifeTraining;
    const int mode = CSOL_LockedGameMode();
    if (mode < 0 || mode > 2)
        CSOL_RejectGameRules("Invalid or unprepared csol_game_mode (expected 0, 1 or 2)");
    else if (!CSOL_GameModeIsolationReady())
        CSOL_RejectGameRules("Game mode plugin isolation was not confirmed before worldspawn");
    if (CSOL_RulesRejected()) return new CCSOLRejectedRules;
    if (mode == 2)
    {
        // Explicit host mode2 -> ordinary Ver2 selection, established by
        // MP11434C23. No catalog subtype or unprepared mode supplies this value.
        auto* rules = new CCSOLScenarioRules(CSOL_ClassicScenario() ?
            csol::scenario::RulesProfile::Classic : csol::scenario::RulesProfile::StandardVer2);
        auto record = std::make_shared<CSOLScenarioRulesRecord>();
        record->rules = rules;
        record->runtime = rules->Runtime();
        scenarioRules.push_back(std::move(record));
        return rules;
    }
    return new CHalfLifeMultiplay;
}

void CSOL_PrecacheGameRules()
{
    CSOLScenarioSdkScope scope;
    if (!scope.Current()) return;
    if (auto* rules = dynamic_cast<CCSOLScenarioRules*>(g_pGameRules)) rules->Precache();
}

bool CSOL_ActivateGameRules()
{
    CSOLScenarioSdkScope scope;
    if (!scope.Current()) return false;
    if (auto* rules = dynamic_cast<CCSOLScenarioRules*>(g_pGameRules)) return rules->Activate();
    return !CSOL_RulesRejected();
}

bool CSOL_UsesScenarioRules()
{
    return dynamic_cast<CCSOLScenarioRules*>(g_pGameRules) != nullptr;
}

bool CSOL_ScenarioTimeCycleReady()
{
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario() || !scope.Current()) return false;
    const auto* rules = dynamic_cast<CCSOLScenarioRules*>(scope.Rules());
    return rules && rules->TimeCycleReady();
}


bool CSOL_ReadChallengePhase(const std::shared_ptr<CCSOLScenarioRuntime>& runtime,
    csol::scenario::custom::ChallengePhaseView& output)
{
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario() || !scope.Current() || !runtime || runtime->Closing()) return false;
    auto* rules = dynamic_cast<CCSOLScenarioRules*>(scope.Rules());
    return rules && rules->Runtime() == runtime && rules->ReadCustomTime(output);
}

std::int16_t CSOL_ClassicClearedRounds()
{
    const auto* rules = dynamic_cast<const CCSOLScenarioRules*>(g_pGameRules);
    if (!rules) return 0;
    const auto runtime = rules->Runtime();
    // RoundClear increments CT wins even on routes where the physical room
    // and visible stage differ. A retry only clears the opposing score.
    return !runtime->Closing() && runtime->RuleProfile() == csol::scenario::RulesProfile::Classic
        ? rules->m_iNumCTWins : 0;
}

bool CSOL_ClassicPurchasesOpen()
{
    const auto* rules = dynamic_cast<CCSOLScenarioRules*>(g_pGameRules);
    return rules && rules->ClassicPurchasesOpen();
}

bool CSOL_ScenarioCanBuy()
{
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario() || !scope.Current()) return false;
    auto* rules = dynamic_cast<CCSOLScenarioRules*>(g_pGameRules);
    return rules && rules->CanBuyThroughoutScenario();
}

bool CSOL_ScenarioHoldsNightFlashlight(CBasePlayer& player)
{
    if (player.m_pActiveItem || !player.pev->viewmodel) return false;
    const auto* rules = dynamic_cast<CCSOLScenarioRules*>(g_pGameRules);
    return rules && player.m_iTeam == CT && !player.has_disconnected && player.IsAlive() &&
        rules->HoldsNightFlashlight(player);
}

void CSOL_ScenarioSelectNightFlashlight(CBasePlayer& player)
{
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario() || !scope.Current()) return;
    if (auto* rules = dynamic_cast<CCSOLScenarioRules*>(scope.Rules())) rules->SelectNightFlashlight(player);
}

void CSOL_ApplyScenarioMovement(CBasePlayer& player, float weaponSpeed)
{
    CSOLScenarioSdkScope sdkScope;
    if (sdkScope.Scenario() && !sdkScope.Current()) return;
    if (CSOL_RulesRejected()) return;
    if (auto* rules = dynamic_cast<CCSOLScenarioRules*>(g_pGameRules)) rules->ApplyMovement(player, weaponSpeed);
}

bool CSOL_InjectScenarioPlayerClips(playermove_s& movement)
{
    CSOLScenarioSdkScope scope;
    if (!scope.Current()) return false;
    if (!scope.Scenario()) return true;
    const auto record = FindScenarioRules(scope.Rules());
    if (!record || record->retired) return false;
    const auto runtime = record->runtime;
    const auto clips = runtime->playerClips;
    const bool injected = clips && clips->Inject(movement);
    if (!scope.Current() || runtime->Closing() || runtime->playerClips != clips) return false;
    if (!injected) CSOL_RejectGameRules("Scenario playerclip BSP movement is unavailable.");
    return injected;
}

bool CSOL_ScenarioProtectionBlocks(CBasePlayer& player)
{
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario()) return false;
    if (!scope.Current()) return true;
    const auto players = CSOL_ScenarioPlayerAuthority(scope.EntityAccess().get());
    return players && players->ProtectionBlocksDamage(EHANDLE(&player), gpGlobals->time);
}

bool CSOL_ScenarioApplyProtectionDamage(CBasePlayer& player, int damageType, float& damage)
{
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario()) return true;
    if (!scope.Current() || !gpGlobals) return false;
    const auto players = CSOL_ScenarioPlayerAuthority(scope.EntityAccess().get());
    return !players || players->ApplyProtectionDamage(EHANDLE(&player), gpGlobals->time,
        damageType, damage);
}

bool CSOL_UpdateScenarioPlayerBuffs(CBasePlayer& player)
{
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario()) return true;
    if (!scope.Current()) return false;
    const auto players = CSOL_ScenarioPlayerAuthority(scope.EntityAccess().get());
    if (!players || !players->Active()) return true; // Loading has no player effects.
    const EHANDLE handle(&player);
    const bool updated = players->UpdatePlayerBuffs(player, gpGlobals->time);
    if (!scope.Current() || handle.Get<CBaseEntity>() != &player) return false;
    if (updated) csol::raid::Input(player);
    if (!scope.Current() || handle.Get<CBaseEntity>() != &player) return false;
    if (!updated && !players->Error().message.empty())
        CSOL_RejectGameRules(players->Error().message.c_str());
    return updated;
}

bool CSOL_UpdateScenarioHud(CBasePlayer& player, bool force)
{
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario()) return true;
    if (!scope.Current()) return false;
    const auto players = CSOL_ScenarioPlayerAuthority(scope.EntityAccess().get());
    if (!players || !players->Active()) return true;
    const EHANDLE handle(&player);
    const bool updated = players->UpdateHud(player, gpGlobals->time, force);
    if (!scope.Current() || handle.Get<CBaseEntity>() != &player) return false;
    if (!updated && !players->Error().message.empty())
        CSOL_RejectGameRules(players->Error().message.c_str());
    if (updated)
    {
        const auto record = FindScenarioRules(g_pGameRules);
        if (!record || record->retired || !record->runtime->session) return false;
        CSOL_UpdateSirenHealth(*record->runtime->session, player, force);
        if (!scope.Current() || handle.Get<CBaseEntity>() != &player) return false;
    }
    if (updated && force)
    {
        const auto record = FindScenarioRules(g_pGameRules);
        if (!record || record->retired || record->runtime->Closing()) return false;
        auto* rules = dynamic_cast<CCSOLScenarioRules*>(record->rules);
#ifdef GOLDCRAFT_POSTGRES
        if (rules) rules->SyncItems(player, true);
        if (!scope.Current() || handle.Get<CBaseEntity>() != &player) return false;
#endif
        if (!rules || !rules->PublishPlayerClips(&player) || !scope.Current() ||
            handle.Get<CBaseEntity>() != &player || !rules->PublishRoundClock(&player) || !scope.Current() ||
            handle.Get<CBaseEntity>() != &player || !rules->PublishRetryBudget(&player) || !scope.Current() ||
            handle.Get<CBaseEntity>() != &player || !rules->PublishTeamKills(&player) || !scope.Current() ||
            handle.Get<CBaseEntity>() != &player) return false;
        const auto service = std::dynamic_pointer_cast<CCSOLScenarioDamageServices>(
            record->runtime->monsterDamageServices);
        if (service)
        {
            csol::scenario::ConfigError error;
            const bool replayed = service->ReplayBossHealth(handle, error);
            if (!scope.Current() || handle.Get<CBaseEntity>() != &player) return false;
            if (!replayed)
            {
                if (!error.message.empty()) CSOL_RejectGameRules(error.message.c_str());
                return false;
            }
        }
        csol::scenario::ConfigError kickError;
        if (!CSOL_UpdateHumanKick(record->runtime, player, kickError, true) && scope.Current() &&
            handle.Get<CBaseEntity>() == &player && !kickError.message.empty())
            ALERT(at_console, "CSOL kick state: %s\n", kickError.message.c_str());
    }
    return updated;
}

bool CSOL_ScenarioPlayerPostThink(CBasePlayer& player)
{
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario()) return true;
    if (!scope.Current()) return false;
    const auto record = FindScenarioRules(g_pGameRules);
    if (!record || record->retired || record->runtime->Closing()) return false;
    const auto runtime = record->runtime;
    const auto players = runtime->players;
    if (!players || !players->Active()) return true;
    const EHANDLE handle(&player);
    if (!players->Find(handle)) return true; // No module before player preparation.
    if (const auto environment = runtime->environment) environment->CheckNightFlashlight(player);
    if (!scope.Current() || handle.Get<CBaseEntity>() != &player) return false;
    csol::scenario::ConfigError kickError;
    if (!CSOL_UpdateHumanKick(runtime, player, kickError) && !kickError.message.empty())
    {
        if (!scope.Current() || handle.Get<CBaseEntity>() != &player) return false;
        CSOL_ResetHumanKick(player);
        if (!scope.Current() || handle.Get<CBaseEntity>() != &player) return false;
        ALERT(at_console, "CSOL kick cancelled: %s\n", kickError.message.c_str());
    }
    if (!scope.Current() || handle.Get<CBaseEntity>() != &player) return false;
    CSOLPlayerRecoveryCall call(runtime, handle,
        [](const void* value) { return static_cast<const CSOLScenarioSdkScope*>(value)->Current(); }, &scope);
    csol::scenario::ConfigError error;
    bool updated{};
    try
    {
        updated = players->UpdateCharacterSkill(call, error);
        if (!updated && call.Current())
        {
            players->DisableCharacterSkill(handle, error.message.c_str());
            return scope.Current();
        }
        if (updated && call.Current()) updated = players->UpdateBloodSucking(call, error);
    }
    catch (...)
    {
        if (!call.Current()) return false;
        error.message = "scenario player recovery update threw";
    }
    if (!call.Current() || !scope.Current()) return false;
    // Projectile hits may remove weapons or end a round. Invoke them only
    // after the host has finished walking its linked inventory for this tick.
    if (updated && csol::soul::OnPostThink)
    {
        csol::soul::OnPostThink(player, gpGlobals->frametime, runtime->session->Map().RoundGeneration());
        if (!call.Current() || !scope.Current()) return false;
    }
    if (!updated)
    {
        if (error.message.empty()) error.message = "scenario player recovery update failed";
        CSOL_RejectGameRules(error.message.c_str());
    }
    return updated;
}

bool CSOL_ScenarioPlayerRespawnThink(CBasePlayer& player)
{
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario()) return true;
    if (!scope.Current()) return false;
    const EHANDLE handle(&player);
    auto* rules = dynamic_cast<CCSOLScenarioRules*>(scope.Rules());
    return rules && rules->RespawnThink(player) && scope.Current() &&
        handle.Get<CBaseEntity>() == &player && !player.has_disconnected;
}

bool CSOL_ScenarioPlayerDeathClock(CBasePlayer& player)
{
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario()) return true;
    if (!scope.Current()) return false;
    const EHANDLE handle(&player);
    auto* rules = dynamic_cast<CCSOLScenarioRules*>(scope.Rules());
    return rules && rules->DeathClock(player) && scope.Current() &&
        handle.Get<CBaseEntity>() == &player && !player.has_disconnected;
}

void CSOL_ScenarioPlayerSpawnStarted(CBasePlayer& player)
{
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario() || !scope.Current()) return;
    CSOL_ResetHumanKick(player, false);
    if (const auto players = CSOL_ScenarioPlayerAuthority(scope.EntityAccess().get()))
        players->PlayerSpawnStarted(EHANDLE(&player));
    if (auto* rules = dynamic_cast<CCSOLScenarioRules*>(scope.Rules())) rules->SpawnStarted(player);
}

bool CSOL_ScenarioCharacterSkillCommand(CBasePlayer& player, const char* command)
{
    if (!command) return false;
#ifdef GOLDCRAFT_POSTGRES
    if (!Q_strcmp(command, "useitem"))
    {
        CSOLScenarioSdkScope scope;
        if (!scope.Scenario()) return false;
        if (!scope.Current() || !g_engfuncs.pfnCmd_Argc || !g_engfuncs.pfnCmd_Argv ||
            CMD_ARGC_() != 2 || !scope.Current()) return true;
        const char* name = CMD_ARGV_(1);
        if (!scope.Current() || !name) return true;
        const bool partial = !Q_strcmp(name, "zbs3");
        if (!partial && Q_strcmp(name, "zbs10")) return false;
        const auto slot = csol::scenario::loot::BindItems(player, scope.EntityAccess());
        if (slot && scope.Current() && csol::scenario::loot::ItemsOnline())
            if (auto* items = csol::scenario::loot::Items())
                items->Command(slot, "useitem", partial ? "zbs3" : "zbs10");
        return true;
    }
#endif
    const bool kick = !Q_strcmp(command, "csol_kick");
    const bool cheer = !Q_strcmp(command, "cheer");
    const bool sprintOn = !Q_strcmp(command, "sprintON");
    const bool sprintOff = !Q_strcmp(command, "sprintOFF");
    const bool sprintReady = !Q_strcmp(command, csol::scenario::custom::StandaloneInputReadyCommand);
    // Only menuselect for the open emotion menu (m_iMenu 15) is ours; every
    // stock menu keeps ReGameDLL's own menuselect handling.
    const bool select = !Q_strcmp(command, "menuselect") &&
        csol::scenario::skills::CharacterEmotionMenuOpen(player);
    if (!kick && !cheer && !select && !sprintOn && !sprintOff && !sprintReady && Q_strcmp(command, "buffclass_skill")) return false;
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario()) return false;
    if (!scope.Current()) return true;
    const auto record = FindScenarioRules(g_pGameRules);
    if (!record || record->retired || record->runtime->Closing()) return true;
    const auto runtime = record->runtime;
    const auto players = runtime->players;
    if (sprintReady)
    {
        if (!g_engfuncs.pfnCmd_Argc || !g_engfuncs.pfnCmd_Argv || CMD_ARGC_() != 3 || !scope.Current()) return true;
        const auto* life = CMD_ARGV_(1);
        const auto* revision = CMD_ARGV_(2);
        if (scope.Current() && life && revision) CSOL_ActionStaminaInputReady(runtime, player, life, revision);
        return true;
    }
    if (sprintOn || sprintOff)
    {
        if (!g_engfuncs.pfnCmd_Argc || !g_engfuncs.pfnCmd_Argv || CMD_ARGC_() != 2 || !scope.Current()) return true;
        const auto* life = CMD_ARGV_(1);
        if (scope.Current() && life) CSOL_ActionStaminaRunCommand(runtime, player, sprintOn, life);
        return true;
    }
    if (kick)
    {
        csol::scenario::ConfigError error;
        const EHANDLE handle(&player);
        if (!CSOL_TryHumanKick(runtime, player, error) && scope.Current() &&
            handle.Get<CBaseEntity>() == &player)
        {
            CSOL_ResetHumanKick(player);
            if (scope.Current() && handle.Get<CBaseEntity>() == &player && !error.message.empty())
                ALERT(at_console, "CSOL kick rejected: %s\n", error.message.c_str());
        }
        return true;
    }
    if (cheer)
    {
        csol::scenario::skills::OpenCharacterEmotionMenu(player);
        return true;
    }
    if (select)
    {
        const int slot = Q_atoi(CMD_ARGV_(1));
        // Same as ReGameDLL's JOINED menuselect: 10 closes the menu.
        if (slot == 10) { player.m_iMenu = Menu_OFF; return true; }
        const auto state = players && players->Active() ? players->Find(EHANDLE(&player)) : nullptr;
        if (!state) return true;
        csol::scenario::ConfigError error;
        if (!csol::scenario::skills::SelectCharacterEmotion(players, state, runtime->session, slot, error) &&
            !error.message.empty())
            ALERT(at_console, "CSOL emotion rejected: %s\n", error.message.c_str());
        return true;
    }
    if (!players || !players->Active() || !players->Find(EHANDLE(&player))) return true;
    CSOLPlayerRecoveryCall call(runtime, EHANDLE(&player),
        [](const void* value) { return static_cast<const CSOLScenarioSdkScope*>(value)->Current(); }, &scope);
    csol::scenario::ConfigError error;
    bool activated{};
    const bool success = players->ActivateCharacterSkill(call, activated, error);
    if (!call.Current() || !scope.Current()) return true;
    if (!success) players->DisableCharacterSkill(EHANDLE(&player), error.message.c_str());
    return true;
}

bool CSOL_ScenarioDodgeAllowsDamage(CBasePlayer& player)
{
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario()) return true;
    if (!scope.Current()) return false;
    const auto players = CSOL_ScenarioPlayerAuthority(scope.EntityAccess().get());
    if (!players || !players->Active()) return true;
    const EHANDLE handle(&player);
    const auto state = players->Find(handle);
    if (!state) return true;
    const auto life = state->skillLifeSerial;
    const auto current = [&]
    {
        return scope.Current() && players->Active() && players->Find(handle) == state &&
            handle.Get<CBasePlayer>() == &player && state->skillLifeSerial == life;
    };
    float chance{};
    if (!gpGlobals || !g_engfuncs.pfnRandomFloat ||
        !csol::scenario::PlayerDodgeChance(std::span<const CSOLScenarioStatBuff>(state->buffs),
            gpGlobals->time, chance))
    {
        players->DisableCharacterSkill(handle, "character dodge inputs are invalid");
        return current();
    }
    //114F4707..4753 samples even an empty collection, before incoming module
    // callbacks, energy shields and armor. Equality also evades the hit.
    const float roll = RANDOM_FLOAT(0.0f, 100.0f);
    if (!current()) return false;
    if (!std::isfinite(roll))
    {
        players->DisableCharacterSkill(handle, "character dodge random result is invalid");
        return current();
    }
    return chance < roll;
}

bool CSOL_ScenarioApplyIncomingBuffDamage(CBasePlayer& player, float& damage, int damageType)
{
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario()) return true;
    if (!scope.Current()) return false;
    //114F480F..481F restores the pre-multiplier value for this exact type.
    if (damageType == 0x08000000) return true;
    const auto players = CSOL_ScenarioPlayerAuthority(scope.EntityAccess().get());
    if (!players || !players->Active()) return true;
    const EHANDLE handle(&player);
    const auto state = players->Find(handle);
    if (!state) return true;
    const auto life = state->skillLifeSerial;
    const auto current = [&]
    {
        return scope.Current() && players->Active() && players->Find(handle) == state &&
            handle.Get<CBasePlayer>() == &player && state->skillLifeSerial == life;
    };
    float scaled{};
    if (!gpGlobals || !csol::scenario::PlayerIncomingDamage(
        std::span<const CSOLScenarioStatBuff>(state->buffs), gpGlobals->time, damage, scaled))
    {
        players->DisableCharacterSkill(handle, "character incoming damage modifiers are invalid");
        return current();
    }
    damage = scaled;
    return true;
}

bool CSOL_ScenarioNotifyBeforeProtectionSkillDamage(CBasePlayer& player,
    entvars_t* attacker, float& damage)
{
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario()) return true;
    if (!scope.Current()) return false;
    const auto record = FindScenarioRules(g_pGameRules);
    if (!record || record->retired || record->runtime->Closing()) return false;
    const auto runtime = record->runtime;
    const auto players = runtime->players;
    if (!players || !players->Active()) return true;
    const EHANDLE handle(&player);
    const auto state = players->Find(handle);
    if (!state) return true;
    const auto skill = std::dynamic_pointer_cast<CSOLScenarioControlledSkill>(state->activeSkill);
    if (!skill || state->retiringCharacterSkillEffects) return true;
    const auto life = state->skillLifeSerial;
    const auto current = [&]
    {
        return scope.Current() && !runtime->Closing() && runtime->players == players &&
            players->Active() && players->Find(handle) == state &&
            handle.Get<CBasePlayer>() == &player && state->skillLifeSerial == life &&
            state->activeSkill == skill;
    };
    const EHANDLE source(attacker ? CBaseEntity::Instance(attacker) : nullptr);
    if (!current()) return false;
    csol::scenario::ConfigError error;
    //108270D4 ->108F98A0 ->v2C accumulates even zero or negative damage.
    // The caller, not this notification, owns the later damage<=0 rejection.
    const bool success = skill->BeforeProtectionDamage(runtime, source, damage, error);
    if (!current()) return false;
    if (success) return true;
    players->DisableCharacterSkill(handle, error.message.c_str());
    // Disabling may retire this skill, but must not let a stale hit continue
    // against a respawned player or a replacement character from a callback.
    return scope.Current() && !runtime->Closing() && runtime->players == players &&
        players->Active() && players->Find(handle) == state &&
        handle.Get<CBasePlayer>() == &player && state->skillLifeSerial == life;
}

bool CSOL_ScenarioNotifyIncomingSkillDamage(CBasePlayer& player, entvars_t* attacker, float& damage)
{
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario()) return true;
    if (!scope.Current()) return false;
    const auto record = FindScenarioRules(g_pGameRules);
    if (!record || record->retired || record->runtime->Closing()) return false;
    const auto runtime = record->runtime;
    const auto players = runtime->players;
    if (!players || !players->Active()) return true;
    const EHANDLE handle(&player);
    const auto state = players->Find(handle);
    if (!state) return true;
    const auto skill = std::dynamic_pointer_cast<CSOLScenarioControlledSkill>(state->activeSkill);
    if (!skill || state->retiringCharacterSkillEffects) return true;
    const auto life = state->skillLifeSerial;
    const EHANDLE source(attacker ? CBaseEntity::Instance(attacker) : nullptr);
    csol::scenario::ConfigError error;
    //10824480 ->108F9150 ->skill v28: accepted incoming-hit notification
    // after armor/modules, before health. Shielded zero damage still arrives.
    const bool success = skill->IncomingDamage(runtime, source, damage, error);
    if (!scope.Current() || runtime->Closing() || runtime->players != players ||
        !players->Active() || players->Find(handle) != state ||
        handle.Get<CBasePlayer>() != &player || state->skillLifeSerial != life ||
        state->activeSkill != skill) return false;
    if (!success && state->activeSkill == skill)
        players->DisableCharacterSkill(handle, error.message.c_str());
    return scope.Current() && handle.Get<CBasePlayer>() == &player && state->skillLifeSerial == life;
}

bool CSOL_ScenarioAbsorbSkillDamage(CBasePlayer& player, entvars_t* attacker, float& damage)
{
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario()) return true;
    if (!scope.Current()) return false;
    const auto players = CSOL_ScenarioPlayerAuthority(scope.EntityAccess().get());
    if (!players) return true;
    const EHANDLE handle(&player);
    const EHANDLE source(attacker ? CBaseEntity::Instance(attacker) : nullptr);
    csol::scenario::ConfigError error;
    bool absorbed{};
    const bool success = csol::scenario::skills::AbsorbOtherSkillDamage(players, handle, source,
        damage, absorbed, error);
    if (!scope.Current() || handle.Get<CBasePlayer>() != &player) return false;
    if (!success) players->DisableCharacterSkill(handle, error.message.c_str());
    return scope.Current();
}

bool CSOL_ScenarioSkillReload(CBasePlayerWeapon& weapon)
{
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario()) return true;
    if (!scope.Current()) return false;
    const auto players = CSOL_ScenarioPlayerAuthority(scope.EntityAccess().get());
    if (!players) return true;
    const EHANDLE handle(&weapon);
    csol::scenario::ConfigError error;
    const bool success = players->CompleteSkillReload(weapon, error);
    if (!scope.Current() || handle.Get<CBasePlayerWeapon>() != &weapon) return false;
    if (!success && weapon.m_pPlayer)
        players->DisableCharacterSkill(EHANDLE(weapon.m_pPlayer), error.message.c_str());
    return scope.Current();
}

void CSOL_ScenarioPlayerSkillDied(CBasePlayer& player)
{
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario() || !scope.Current()) return;
    CSOL_ResetHumanKick(player, false);
    const auto players = CSOL_ScenarioPlayerAuthority(scope.EntityAccess().get());
    if (!players) return;
    csol::scenario::ConfigError error;
    players->ResetCharacterSkillState(EHANDLE(&player), error);
    if (scope.Current() && !error.message.empty()) players->DisableCharacterSkill(EHANDLE(&player), error.message.c_str());
}

bool CSOL_ScenarioSkillMaximumHealth(CBasePlayer& player, float base, float& maximum)
{
    maximum = base;
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario()) return true;
    if (!scope.Current()) return false;
    const auto players = CSOL_ScenarioPlayerAuthority(scope.EntityAccess().get());
    if (players && gpGlobals) maximum += players->SkillTemporaryHealth(EHANDLE(&player), gpGlobals->time);
    return scope.Current() && std::isfinite(maximum);
}

std::shared_ptr<CCSOLScenarioMusic> CSOL_ScenarioMusic(const CSOLScenarioEntityAccess* access)
{
    if (!access || !access->Allowed()) return {};
    const auto record = FindScenarioRules(g_pGameRules);
    if (!record || record->retired || record->runtime->Closing() ||
        record->runtime->session->Map().EntityAccess().get() != access) return {};
    return record->runtime->session->Music();
}
bool CSOL_ScenarioMusicPrecacheAllowed(const CSOLScenarioEntityAccess* access)
{
    if (!access || !access->Allowed()) return false;
    const auto record = FindScenarioRules(g_pGameRules);
    if (!record || record->retired || record->runtime->Closing() ||
        record->runtime->session->Map().EntityAccess().get() != access) return false;
    const auto state = record->runtime->session->State();
    return state == CSOLScenarioSessionState::Empty || state == CSOLScenarioSessionState::Precached;
}

std::shared_ptr<CCSOLScenarioPlayerRuntime> CSOL_ScenarioPlayerAuthority(
    const CSOLScenarioEntityAccess* access)
{
    if (!access || !access->Allowed()) return {};
    const auto record = FindScenarioRules(g_pGameRules);
    if (!record || record->retired || record->runtime->Closing() ||
        record->runtime->session->Map().EntityAccess().get() != access) return {};
    const auto players = record->runtime->players;
    return players && players->Active() ? players : nullptr;
}

std::shared_ptr<CCSOLScenarioRuntime> CSOL_ScenarioMasteryRuntime()
{
    // The active entity owner is already indexed by the rules installer.
    // Disabled and ordinary maps need no registry walk on weapon commands.
    const auto* record = entityRules.get();
    if (!record || record->rules != g_pGameRules || record->retired || record->runtime->Closing() ||
        !record->runtime->session || !record->runtime->session->Mastery()) return {};
    return record->runtime;
}

std::shared_ptr<CCSOLScenarioRuntime> CSOL_ScenarioRuntimeForAccess(const CSOLScenarioEntityAccess* access)
{
    if (!access || !access->Allowed()) return {};
    const auto record = FindScenarioRules(g_pGameRules);
    if (!record || record->retired || record->runtime->Closing() ||
        record->runtime->session->Map().EntityAccess().get() != access) return {};
    return record->runtime;
}

namespace
{
class ScenarioAdminService final : public csol::IScenarioAdminService
{
public:
    bool DifficultyInfo(csol::ScenarioDifficultyInfo& output) const override
    {
        return ReadInfo(output, false);
    }
    bool ReadInfo(csol::ScenarioDifficultyInfo& output, bool room) const
    {
        CSOLScenarioSdkScope scope;
        if (!scope.Scenario() || !scope.Current() || CSOL_LockedGameMode() != 2 ||
            !CSOL_GameModeIsolationReady() || CSOL_RulesRejected()) return false;
        const auto record = FindScenarioRules(scope.Rules());
        if (!record || record->retired || record->runtime->Closing()) return false;
        const auto session = record->runtime->session;
        if (session->State() != CSOLScenarioSessionState::Precached &&
            session->State() != CSOLScenarioSessionState::Active) return false;
        const auto* tables = session->Map().Tables();
        const auto& difficulty = session->Difficulty();
        if (!tables || !tables->mapId || !tables->difficultyLimit ||
            difficulty.State() != csol::scenario::DifficultyState::Ready) return false;
        const int ticket = session->Map().LoadedTicket().value_or(*tables->mapId);
        const int id = room ? ticket : *tables->mapId;
        if (difficulty.Classic())
        {
            // The room protocol carries a separate mode bit. Pawn uses a
            // zero-size grade range so map votes and replays still have an ID.
            const int grade = room ? 1 : 0;
            output = {id, grade, grade, grade};
            return true;
        }
        if (!difficulty.Table()) return false;
        const int maximum = std::min(*tables->difficultyLimit,
            static_cast<int>(difficulty.Table()->source.records.size()) - 1);
        if (maximum < 1 || maximum > 7 || !difficulty.SelectedRow() || difficulty.SelectedRow() > maximum)
            return false;
        std::uint16_t requested{};
        if (const auto* challenge = csol::scenario::FindChallenge(ticket))
        {
            if (difficulty.SelectedRow() != challenge->grade) return false;
            output = {id, challenge->grade, challenge->grade, room ? maximum : 0};
            return true;
        }
        if (!CSOL_RequestedScenarioDifficulty(requested) || requested > maximum) requested = 0;
        output = {id, difficulty.SelectedRow(), requested, maximum};
        return true;
    }

    bool RequestDifficulty(int mapId, int difficulty) override
    {
        CSOLScenarioSdkScope scope;
        csol::ScenarioDifficultyInfo info;
        if (m_writing || !scope.Scenario() || !scope.Current() || !DifficultyInfo(info) ||
            info.mapId != mapId || difficulty < 1 || difficulty > info.maximum) return false;
        // A CvarSetString hook may retire the map or invoke this API again.
        // Keep the owner pinned and reject nested writes to this same setting.
        m_writing = true;
        struct Reset { bool& value; ~Reset() { value = false; } } reset{m_writing};
        if (!CSOL_WriteScenarioDifficultyRequest(static_cast<std::uint16_t>(difficulty))) return false;
        return scope.Current() && DifficultyInfo(info) && info.mapId == mapId && info.requested == difficulty;
    }
private:
    bool m_writing{};
};
ScenarioAdminService scenarioAdmin;
class ScenarioCoinService final : public csol::IScenarioCoinService
{
public:
    bool Balance(int slot, std::int64_t& amount) const override
    {
        const CSOLScenarioSdkScope scope;
        if (!scope.Scenario() || !scope.Current() || slot < 1 || slot > gpGlobals->maxClients)
            return false;
        const auto runtime = CSOL_ScenarioRuntimeForAccess(scope.EntityAccess().get());
        if (!runtime || !runtime->drops || runtime->Closing()) return false;
        const auto drops = runtime->drops;
        auto* player = UTIL_PlayerByIndex(slot);
        if (!player || !scope.Current()) return false;
        const auto balance = drops->CoinBalance(*player);
        if (!balance || !scope.Current()) return false;
        amount = *balance;
        return true;
    }
} scenarioCoinService;

using csol::IScenarioCoinService;
EXPOSE_SINGLE_INTERFACE_GLOBALVAR(ScenarioCoinService, IScenarioCoinService,
    csol::ScenarioCoinServiceVersion, scenarioCoinService);

using csol::IScenarioAdminService;
EXPOSE_SINGLE_INTERFACE_GLOBALVAR(ScenarioAdminService, IScenarioAdminService,
    csol::ScenarioAdminServiceVersion, scenarioAdmin);

class ScenarioReplayService final : public csol::IScenarioReplayService
{
public:
    bool RequestReplay(int mapId) override
    {
        CSOLScenarioSdkScope scope;
        if (!scope.Scenario() || !scope.Current() || CSOL_LockedGameMode() != 2 ||
            !CSOL_GameModeIsolationReady() || CSOL_RulesRejected()) return false;
        auto* rules = dynamic_cast<CCSOLScenarioRules*>(scope.Rules());
        return rules && rules->RequestReplay(mapId) && scope.Current();
    }
};
ScenarioReplayService scenarioReplay;
using csol::IScenarioReplayService;
EXPOSE_SINGLE_INTERFACE_GLOBALVAR(ScenarioReplayService, IScenarioReplayService,
    csol::ScenarioReplayServiceVersion, scenarioReplay);

class ScenarioMapVoteService final : public csol::IScenarioMapVoteService
{
public:
    bool RequestMapVote(int mapId) override
    {
        CSOLScenarioSdkScope scope;
        if (!scope.Scenario() || !scope.Current() || CSOL_LockedGameMode() != 2 ||
            !CSOL_GameModeIsolationReady() || CSOL_RulesRejected()) return false;
        auto* rules = dynamic_cast<CCSOLScenarioRules*>(scope.Rules());
        return rules && rules->RequestMapVote(mapId) && scope.Current();
    }
};
ScenarioMapVoteService scenarioMapVote;
using csol::IScenarioMapVoteService;
EXPOSE_SINGLE_INTERFACE_GLOBALVAR(ScenarioMapVoteService, IScenarioMapVoteService,
    csol::ScenarioMapVoteServiceVersion, scenarioMapVote);
}

bool CSOL_ScenarioThink(CHalfLifeMultiplay& rules)
{
    CSOL_PollGameplaySettings();
    CSOLScenarioSdkScope sdkScope(&rules);
    if (sdkScope.Scenario() && !sdkScope.Current()) return true;
    auto* scenario = dynamic_cast<CCSOLScenarioRules*>(&rules);
    if (!scenario) return false;
    csol::rooms::worker.Report(scenarioAdmin);
    if (!sdkScope.Current()) return true;
    csol::scenario::loot::Poll();
    if (!sdkScope.Current()) return true;
    scenario->ScenarioThink();
    if (g_pGameRules == scenario) scenario->UpdateDamageScale();
    return true;
}

bool CSOL_ReadScenarioDamageScale(const CCSOLScenarioMap& map, float& value)
{
    const auto* scenario = dynamic_cast<const CCSOLScenarioRules*>(g_pGameRules);
    return scenario && scenario->ReadDamageScale(map, value);
}

bool CSOL_CompleteScenarioMonsterClearPoint(CSOLMonsterDeathCall& call,
    csol::scenario::ConfigError& error)
{
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario() || !scope.Current()) return false;
    auto* rules = dynamic_cast<CCSOLScenarioRules*>(scope.Rules());
    return rules && rules->CompleteMonsterClearPoint(call, error);
}

bool CSOL_ScenarioHeGrenadeCreated(CBaseEntity& grenade)
{
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario()) return true;
    if (!scope.Current()) return false;
    const auto* rules = dynamic_cast<const CCSOLScenarioRules*>(scope.Rules());
    const auto runtime = rules ? rules->Runtime() : nullptr;
    const auto weapons = runtime ? runtime->session->Weapons() : nullptr;
    csol::scenario::custom::MasteryCredit credit;
    if (weapons && runtime->session->Mastery() && grenade.pev->owner)
        if (auto* player = dynamic_cast<CBasePlayer*>(CBaseEntity::Instance(grenade.pev->owner)))
            credit = CSOL_MasteryPlayerCredit(*runtime, *player, WEAPON_HEGRENADE);
    if (!scope.Current()) return false;
    if (weapons && weapons->RecordHeGrenade(grenade, credit)) return true;
    CSOL_RejectGameRules("Scenario HE damage source could not be recorded.");
    return false;
}

bool CSOL_ScenarioSetK3Identity(CBasePlayerWeapon& weapon)
{
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario() || !scope.Current() ||
        (weapon.pev->flags & FL_KILLME) || weapon.pev->owner || weapon.m_pPlayer ||
        !CSOL_K3EmptyMonsterKillCallbacks(weapon)) return false;
    const auto* rules = dynamic_cast<const CCSOLScenarioRules*>(scope.Rules());
    const auto weapons = rules ? rules->Runtime()->session->Weapons() : nullptr;
    return weapons && weapons->Current() && weapons->SetItemIdentity(weapon, csol::k3::ItemId) && scope.Current();
}

bool CSOL_ScenarioSetMeleeIdentity(CBasePlayerWeapon& weapon)
{
    CSOLScenarioSdkScope scope;
    const auto item = CSOL_MeleeSelectionItem(weapon);
    if (!scope.Scenario() || !scope.Current() || !item ||
        (weapon.pev->flags & FL_KILLME) || weapon.pev->owner || weapon.m_pPlayer) return false;
    const auto* rules = dynamic_cast<const CCSOLScenarioRules*>(scope.Rules());
    const auto weapons = rules ? rules->Runtime()->session->Weapons() : nullptr;
    return weapons && weapons->Current() && weapons->SetItemIdentity(weapon, item) && scope.Current();
}

bool CSOL_ScenarioRefreshMeleeSelection(CBasePlayer& player, CBasePlayerWeapon& weapon)
{
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario() || !scope.Current() || !CSOL_ScenarioCanBuy()) return false;
    const auto* rules = dynamic_cast<const CCSOLScenarioRules*>(scope.Rules());
    const auto runtime = rules ? rules->Runtime() : nullptr;
    const auto players = runtime ? runtime->players : nullptr;
    const auto session = runtime ? runtime->session : nullptr;
    const auto weapons = session ? session->Weapons() : nullptr;
    const EHANDLE handle(&player);
    const auto state = players ? players->Find(handle) : nullptr;
    if (!state || !weapons) return false;
    const auto generation = state->generation;
    const bool refreshed = weapons->RefreshMeleeSelection(player, generation, weapon) && scope.Current() &&
        runtime->players == players && runtime->session == session && session->Weapons() == weapons &&
        players->Find(handle) == state && state->generation == generation;
    if (refreshed) CSOL_RebuyMeleeSelected(player, weapon.m_iId);
    return refreshed && scope.Current() && handle.Get<CBaseEntity>() == &player &&
        runtime->players == players && runtime->session == session && session->Weapons() == weapons &&
        players->Find(handle) == state && state->generation == generation;
}

int CSOL_ScenarioProjectileSource(const CBaseEntity& entity)
{
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario() || !scope.Current()) return 0;
    const auto* rules = dynamic_cast<const CCSOLScenarioRules*>(scope.Rules());
    const auto weapons = rules ? rules->Runtime()->session->Weapons() : nullptr;
    return weapons ? weapons->ProjectileSource(entity) : 0;
}

void CSOL_ScenarioRefreshMeleePaint(CBasePlayer& player,int selectedWeapon)
{
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario() || !scope.Current()) return;
    const auto* rules = dynamic_cast<const CCSOLScenarioRules*>(scope.Rules());
    const auto runtime = rules ? rules->Runtime() : nullptr;
    const auto players = runtime ? runtime->players : nullptr;
    const auto weapons = runtime && runtime->session ? runtime->session->Weapons() : nullptr;
    const EHANDLE handle(&player);
    const auto state = players ? players->Find(handle) : nullptr;
    auto* weapon = dynamic_cast<CBasePlayerWeapon*>(player.m_rgpPlayerItems[KNIFE_SLOT]);
    if (!state || !weapons || !weapon) return;
    const int item = selectedWeapon == WEAPON_KNIFE ? 161 :
        selectedWeapon == csol::melee::DragonSwordId ? csol::melee::DragonSwordItemId :
        selectedWeapon == csol::melee::SkullAxeId ? csol::melee::SkullAxeItemId :
        csol::balrog::knife9::Find(selectedWeapon) ? csol::balrog::knife9::Find(selectedWeapon)->itemId : 0;
    if (item && scope.Current()) weapons->RefreshMeleePaint(player, state->generation, *weapon, item);
}

bool CSOL_ScenarioRestartRound(CHalfLifeMultiplay& rules)
{
    CSOLScenarioSdkScope sdkScope(&rules);
    if (sdkScope.Scenario() && !sdkScope.Current()) return true;
    auto* scenario = dynamic_cast<CCSOLScenarioRules*>(&rules);
    if (!scenario) return false;
    scenario->ScenarioRestartRound();
    return true;
}

bool CSOL_ScenarioCheckWinConditions(CHalfLifeMultiplay& rules)
{
    CSOLScenarioSdkScope sdkScope(&rules);
    if (sdkScope.Scenario() && !sdkScope.Current()) return true;
    auto* scenario = dynamic_cast<CCSOLScenarioRules*>(&rules);
    if (!scenario) return false;
    scenario->ScenarioCheckWinConditions();
    return true;
}

bool CSOL_ScenarioPrepareSpawn(CHalfLifeMultiplay& rules, CBasePlayer& player)
{
    CSOLScenarioSdkScope sdkScope(&rules);
    if (sdkScope.Scenario() && !sdkScope.Current()) return true;
    auto* scenario = dynamic_cast<CCSOLScenarioRules*>(&rules);
    return scenario && scenario->PrepareSpawn(player);
}

void CSOL_ScenarioFinishDefaultEquipment(CBasePlayer& player)
{
    CSOLScenarioSdkScope sdk;
    if (!sdk.Scenario() || !sdk.Current()) return;
    auto* rules = dynamic_cast<CCSOLScenarioRules*>(sdk.Rules());
    if (!rules) return;
    const EHANDLE handle(&player);
    const int spawns = player.m_iNumSpawns;
    rules->FinishDefaultEquipment(player, sdk);

    // Spawn 114EF060 -> 10826140 runs after equipment. The host also
    // prepares the CoF owner in CBasePlayer::Spawn before entering this tail.
    if (!sdk.Current() || handle.Get<CBasePlayer>() != &player || player.m_iNumSpawns != spawns ||
        player.m_bJustConnected || player.has_disconnected || player.m_iTeam != CT || !player.IsAlive()) return;
    const auto runtime = rules->Runtime();
    if (!runtime || !runtime->players || !runtime->session) return;
    const auto players = runtime->players;
    const auto state = players->Find(handle);
    const auto serial = state ? state->nativeSpawnSerial : 0;
    const auto round = runtime->session->Map().RoundGeneration();
    CSOL_ChapterCarryRestore(*runtime, player, rules->IsGameStarted());

    // MP 114F1789 restores chapter equipment before 114F1B86 grants
    // protection. Equipment callbacks may have replaced the life or map.
    if (!sdk.Current() || runtime->Closing() || rules->Runtime() != runtime ||
        runtime->players != players || !runtime->session ||
        runtime->session->Map().RoundGeneration() != round || !state ||
        handle.Get<CBasePlayer>() != &player || player.m_iNumSpawns != spawns ||
        players->Find(handle) != state || state->nativeSpawnSerial != serial) return;
    if (!players->FinishSpawnProtection(handle, serial) && !players->Error().message.empty() &&
        g_engfuncs.pfnAlertMessage)
        ALERT(at_console, "[CSOL] Spawn protection: %s\n", players->Error().message.c_str());
}

CSOLScenarioDefaultPrimary CSOL_ScenarioGiveDefaultPrimary(CBasePlayer& player)
{
    CSOLScenarioSdkScope sdk;
    if (!sdk.Scenario()) return CSOLScenarioDefaultPrimary::Native;
    if (!sdk.Current()) return CSOLScenarioDefaultPrimary::Cancelled;
    auto* scenario = dynamic_cast<CCSOLScenarioRules*>(sdk.Rules());
    return scenario && scenario->GiveDefaultPrimary(player, sdk) ?
        CSOLScenarioDefaultPrimary::Granted : CSOLScenarioDefaultPrimary::Cancelled;
}

bool CSOL_ScenarioCanRespawn(CHalfLifeMultiplay& rules, CBasePlayer& player, bool& allowed)
{
    CSOLScenarioSdkScope sdkScope(&rules);
    if (sdkScope.Scenario() && !sdkScope.Current()) { allowed = false; return true; }
    auto* scenario = dynamic_cast<CCSOLScenarioRules*>(&rules);
    if (!scenario) return false;
    allowed = scenario->CanRespawn(player);
    return true;
}

bool CSOL_ScenarioTeamFull(CHalfLifeMultiplay& rules, int team, bool& full)
{
    CSOLScenarioSdkScope sdkScope(&rules);
    if (sdkScope.Scenario() && !sdkScope.Current()) { full = true; return true; }
    auto* scenario = dynamic_cast<CCSOLScenarioRules*>(&rules);
    if (!scenario) return false;
    full = scenario->TeamFull(team);
    return true;
}

bool CSOL_ScenarioHoldSpawn(CBasePlayer& player)
{
    CSOLScenarioSdkScope sdkScope;
    if (sdkScope.Scenario() && !sdkScope.Current()) return true;
    auto* rules = dynamic_cast<CCSOLScenarioRules*>(g_pGameRules);
    return rules && rules->HoldSpawn(player);
}

std::uint32_t CSOL_ScenarioPassMask(int playerIndex)
{
    CSOLScenarioSdkScope scope;
    if (!scope.Current()) return 0;
    auto* rules = dynamic_cast<CCSOLScenarioRules*>(g_pGameRules);
    return rules ? rules->PassMask(playerIndex) : 0;
}

bool CSOL_ScenarioSelecting()
{
    auto* rules = dynamic_cast<CCSOLScenarioRules*>(g_pGameRules);
    return rules && rules->Selecting();
}

void CSOL_ScenarioCharacterSelected(CBasePlayer& player)
{
    CSOLScenarioSdkScope sdkScope;
    if (sdkScope.Scenario() && !sdkScope.Current()) return;
    if (auto* rules = dynamic_cast<CCSOLScenarioRules*>(g_pGameRules)) rules->CharacterSelected(player);
}

bool CSOL_ScenarioSelectSpawn(CBasePlayer& player, edict_t*& spot)
{
    CSOLScenarioSdkScope sdkScope;
    if (sdkScope.Scenario() && !sdkScope.Current()) { spot = nullptr; return true; }
    auto* scenario = dynamic_cast<CCSOLScenarioRules*>(g_pGameRules);
    // ClientPutInServer initializes an unassigned player through Spawn too.
    // It needs the actual scenario camera point, never a stock CS spawn search.
    if (!scenario) return false;
    spot = scenario->SelectSpawn(player);
    return true;
}

void CSOL_ScenarioPlayerDisconnected(CBasePlayer& player)
{
    CSOLScenarioSdkScope sdkScope;
    if (sdkScope.Scenario() && !sdkScope.Current()) return;
    CSOL_ResetHumanKick(player, false);
    CSOL_ClearBodyStain(player);
    csol::scenario::enchant::Leave(player);
    if (!sdkScope.Current()) return;
    if (auto* scenario = dynamic_cast<CCSOLScenarioRules*>(g_pGameRules)) scenario->RemovePlayer(player);
}

bool CSOL_ShowScenarioTeamMenu(CBasePlayer& player)
{
    CSOLScenarioSdkScope sdkScope;
    if (sdkScope.Scenario() && !sdkScope.Current()) return true;
    if (!CSOL_UsesScenarioRules()) return false;
    const bool spectator = (allow_spectators.value != 0 || (player.pev->flags & FL_PROXY)) &&
        (g_pGameRules->IsFreezePeriod() || player.pev->deadflag != DEAD_NO);
    const bool joined = player.m_iJoiningState == JOINED;
    const int keys = MENU_KEY_2 | (spectator ? MENU_KEY_6 : 0) | (joined ? MENU_KEY_0 : 0);
    char menuName[32];
    Q_strncpy(menuName,
        joined ? (spectator ? "#IG_Team_Select_Spect" : "#IG_Team_Select") :
            (spectator ? "#Team_Select_Spect" : "#Team_Select"), sizeof(menuName));
    ShowVGUIMenu(&player, VGUI_Menu_Team, keys, menuName);
    return true;
}

bool CSOL_ScenarioAllowAppearance(CBasePlayer& player)
{
    CSOLScenarioSdkScope sdkScope;
    if (sdkScope.Scenario() && !sdkScope.Current()) return false;
    auto* rules = dynamic_cast<CCSOLScenarioRules*>(g_pGameRules);
    if (!rules) return true;
    const auto access = rules->EntityAccess();
    if (!access->Allowed()) return false;
    const EHANDLE handle(&player);
    int classId{};
    if (player.m_iTeam == CT)
    {
        bool selected = CSOL_CharacterScenarioClass(&player, classId, access);
        if (!access->Allowed() || g_pGameRules != rules || handle.Get<CBaseEntity>() != &player) return false;
        if (!selected && CSOL_EnsureScenarioBotCharacter(&player, access))
            selected = CSOL_CharacterScenarioClass(&player, classId, access);
        if (!access->Allowed() || g_pGameRules != rules || handle.Get<CBaseEntity>() != &player) return false;
        if (selected && rules->HasCharacterClass(classId)) return true;
    }
    // A stock joinclass command cannot create a missing CSOL character record
    // and must not turn one player's incomplete selection into a map failure.
    player.m_iMenu = Menu_ChooseAppearance;
    char menuName[] = "#CT_Select";
    ShowVGUIMenu(&player, VGUI_Menu_Class_CT,
        MENU_KEY_1 | MENU_KEY_2 | MENU_KEY_3 | MENU_KEY_4 | MENU_KEY_5, menuName);
    return false;
}

void CSOL_FreezeRejectedEntity(edict_t* entity)
{
    if (!entity || entity->free) return;
    auto& vars = entity->v;
    vars.velocity = vars.avelocity = vars.basevelocity = g_vecZero;
    vars.nextthink = 0;
    vars.movetype = MOVETYPE_NONE;
    vars.takedamage = DAMAGE_NO;
    vars.button = vars.impulse = 0;
    // Preserve world/brush solidity. Clients must not collide or issue attacks.
    if (vars.flags & (FL_CLIENT | FL_FAKECLIENT))
    {
        vars.flags |= FL_FROZEN | FL_SPECTATOR;
        vars.solid = SOLID_NOT;
        vars.effects |= EF_NODRAW;
        vars.deadflag = DEAD_DEAD;
        vars.maxspeed = 1;
    }
}

void CSOL_HoldRejectedPlayer(CBasePlayer& player)
{
    player.pev->flags |= FL_CLIENT;
    CSOL_FreezeRejectedEntity(player.edict());
    player.SetThink(nullptr);
    player.SetTouch(nullptr);
    player.m_iTeam = SPECTATOR;
    player.m_iJoiningState = JOINED;
    player.m_bJustConnected = false;
    player.m_bNotKilled = false;
    player.m_iMenu = Menu_OFF;
    player.m_afButtonPressed = player.m_afButtonReleased = player.m_afButtonLast = 0;
}

bool CSOL_PrepareRejectedPlayer(edict_t* entity)
{
    if (!entity || entity->free) return false;
    entity->v.flags |= FL_CLIENT;
    CSOL_FreezeRejectedEntity(entity);
    // GetClassPtr does not type-check an existing private object. In
    // particular, a plugin can have installed a non-player in a client slot.
    auto* player = entity->pvPrivateData ?
        dynamic_cast<CBasePlayer*>(CBaseEntity::Instance(entity)) :
        GetClassPtr<CCSPlayer>((CBasePlayer *)&entity->v);
    if (!player) return false;
    CSOL_HoldRejectedPlayer(*player);
    return true;
}

bool CSOL_RequestScenarioChapterMap(int mapId)
{
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario() || !scope.Current() || CSOL_LockedGameMode() != 2 ||
        !CSOL_GameModeIsolationReady() || CSOL_RulesRejected()) return false;
    auto* rules = dynamic_cast<CCSOLScenarioRules*>(scope.Rules());
    return rules && rules->RequestChapterMap(mapId);
}
