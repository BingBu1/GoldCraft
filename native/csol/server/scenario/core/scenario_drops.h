// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "scenario_player_runtime.h"
#include "scenario_death_owner.h"
#include "../../../scenario/custom/road_supply.hpp"
#include "../../../scenario/core/enchant_pickup.hpp"
#include <map>
#include <optional>

struct entity_state_s;
namespace csol::scenario::loot { struct ScenarioCoinWallet; }

// The original event 0x22 carries an opaque reward ID. A local request is not
// an inventory grant: an explicit account/reward consumer must acknowledge it.
struct CSOLScenarioDropReward
{
    enum class Status { AwaitingHandler, Delivered, Rejected };
    std::uint64_t sequence{}, playerGeneration{};
    EHANDLE player;
    std::int32_t rewardId{};
    Status status{Status::AwaitingHandler};
};

class CCSOLScenarioDropItem;
class CCSOLRoadSupply;
class CCSOLEnchantPickup;

class CCSOLScenarioDrops final : public std::enable_shared_from_this<CCSOLScenarioDrops>
{
public:
    CCSOLScenarioDrops(std::shared_ptr<CCSOLScenarioSession> session,
        std::shared_ptr<CCSOLScenarioPlayerRuntime> players)
        : m_session(std::move(session)), m_players(std::move(players)) {}
    static void Precache();
    bool Activate();
    bool Active() const;
    // Counts are the rules' cached CT snapshot, not freshly scanned counts.
    bool MonsterKilled(CSOLMonsterDeathCall& call, int aliveCt, int totalCt,
        csol::scenario::ConfigError& error);
    bool DropSpecialCoins(CSOLMonsterDeathCall& call);
    bool DropEnchantCore(CSOLMonsterDeathCall& call);
    bool SpawnTestCore(CBasePlayer& at);
    void RiftLoot(CBasePlayer& player,const Vector& at);
    bool SpawnBounty(CBasePlayer& at, int coins);
    void ClearEnchantItems();
    // Called while player identity is still valid, before map/round teardown.
    // Removing an unclaimed box follows the same event path as the original.
    void RemoveItems();
    void UpdateSupplies(bool combat);
    void RefreshSupplyMarkers() { if (m_supplyClock.active) m_markersDirty = true; }
    void Deactivate();
    // Live private objects, not handles queued for removal or reward tickets.
    std::size_t RegisteredCount() const { return m_registered; }
    bool Busy() const { return m_removing || m_searching || m_claiming || m_spawningPickup || m_clearingPickups; }
    std::span<const CSOLScenarioDropReward> Rewards() const { return m_rewards; }
    // Issued tickets are not submitted event22 requests. Shutdown persistence
    // records them separately and never infers successful delivery.
    const std::map<std::uint64_t, CSOLScenarioDropReward>& PendingRewards() const { return m_pendingRewards; }
    std::optional<std::int64_t> CoinBalance(CBasePlayer& player) const;
    std::size_t PendingRewardCount() const { return m_pendingRewards.size(); }
    bool Acknowledge(std::uint64_t sequence, std::uint64_t playerGeneration,
        CSOLScenarioDropReward::Status status);

private:
    friend struct csol::scenario::loot::ScenarioCoinWallet;
    friend class CCSOLScenarioDropItem;
    friend class CCSOLRoadSupply;
    friend class CCSOLEnchantPickup;
    bool SpawnEnchantItem(CSOLMonsterDeathCall* call, CBasePlayer* at, int coins, const Vector* point = nullptr);
    bool PlaceEnchantItem(CSOLMonsterDeathCall* call, const EHANDLE& at, Vector& result, const Vector* point);
    static constexpr int PickupLimit = csol::scenario::enchant::pickup::MaxCores +
        csol::scenario::enchant::pickup::MaxBags;
    std::array<EHANDLE, PickupLimit> m_pickups{};
    std::uint64_t m_pickupGeneration{1}, m_pickupSerial{};
    bool m_spawningPickup{}, m_clearingPickups{};
    bool SupplyCurrent(std::uint64_t round) const;
    void ClearSupplies();
    bool SpawnSupply(std::size_t slot, std::uint64_t round);
    void PublishSupplies();
    std::array<EHANDLE, csol::scenario::supply::Limit> m_supplies{};
    csol::scenario::supply::Clock m_supplyClock;
    std::vector<EHANDLE> m_supplyHazards;
    bool m_hazardsReady{}, m_markersDirty{}, m_searching{}, m_claiming{};
    CBasePlayer* Recipient(const EHANDLE& player, std::uint64_t generation) const;
    // Register while the box is configured. Only an issued ticket can submit
    // after shutdown; this does not resolve a disconnected/recycled player.
    std::uint64_t RegisterReward(const EHANDLE& player, std::uint64_t generation, std::int32_t reward);
    bool SubmitReward(std::uint64_t ticket);
    void DiscardReward(std::uint64_t ticket);
    bool SameMap() const;
    bool Position(CSOLMonsterDeathCall& call, const Vector& source, const EHANDLE& recipient,
        std::size_t created, Vector& result);
    bool SpawnItem(CSOLMonsterDeathCall& call, const csol::scenario::DropItemRule& rule,
        const EHANDLE& recipient, std::size_t& created, bool coinsOnly = false, float coinMultiplier = 1.0f);

    struct CoinRow
    {
        std::uint64_t generation{};
        std::int64_t amount{}, reserved{};
    };
    std::optional<int> CreditLocal(CBasePlayer& player, int amount);

    std::array<CoinRow, 33> m_coins{};
    std::shared_ptr<CCSOLScenarioSession> m_session;
    std::shared_ptr<CCSOLScenarioPlayerRuntime> m_players;
    std::vector<EHANDLE> m_items;
    std::vector<CSOLScenarioDropReward> m_rewards;
    std::map<std::uint64_t, CSOLScenarioDropReward> m_pendingRewards;
    std::uint64_t m_sequence{}, m_mapGeneration{};
    std::size_t m_registered{};
    bool m_active{}, m_removing{}, m_closing{};
};

// ReGameDLL's UpdateOnRemove is nonvirtual. UTIL_Remove calls this narrow
// dispatch before FL_KILLME; raw private-data release also enters OnDestroy.
bool CSOL_ScenarioItemRemoving(CBaseEntity* entity);
void CSOL_PackScenarioDropMarker(const edict_s& box, edict_s& viewer, entity_state_s& state);
