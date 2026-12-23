// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "loot_coin_storage.h"

#include <cstdlib>

#ifdef GOLDCRAFT_POSTGRES
#include "../persistence/runtime_config.hpp"
#include "../persistence/steam_identity.h"
#include "../persistence/worker.hpp"
#include "../scenario/core/scenario_entity_lookup.h"

#include <array>
#include <unordered_map>
#endif

namespace csol::scenario::loot
{
namespace
{
bool initialized{}, persistent{};

#ifdef GOLDCRAFT_POSTGRES
struct Balance
{
    std::uint64_t account{}, connection{};
    std::int64_t amount{}, revision{-1};
    bool reading{};
    std::chrono::steady_clock::time_point retry{};
};

struct Storage
{
    explicit Storage(const persistence::Configuration& config)
        : ledger(config.database.ledger),
          worker(config.outbox, ledger, persistence::MakePostgresStore(config.database)) {}

    std::optional<persistence::Owner> Identify(CBasePlayer& player,
        std::shared_ptr<const CSOLScenarioEntityAccess> current)
    {
        if (!current || !current->Allowed()) return {};
        if (access != current)
        {
            balances = {};
            if (!identity.Enter(current)) return {};
            access = std::move(current);
        }
        const auto& vars = *player.pev;
        const EHANDLE handle(&player);
        const int slot = player.entindex();
        if (slot < 1 || slot >= static_cast<int>(balances.size()) ||
            !access->Allowed() || handle.Get<CBasePlayer>() != &player ||
            vars.flags & (FL_FAKECLIENT | FL_PROXY | FL_DORMANT | FL_KILLME)) return {};
        if (!identity.ClientEntered(player)) return {};
        const auto owner = identity.CurrentOwner(slot);
        if (!owner) return {};
        auto& balance = balances[slot];
        if (balance.account != owner->account || balance.connection != owner->connection)
            balance = {owner->account, owner->connection};
        return owner;
    }

    persistence::EventId ledger;
    persistence::Worker worker;
    persistence::SteamIdentity identity;
    std::shared_ptr<const CSOLScenarioEntityAccess> access;
    std::array<Balance, 33> balances{};
    std::unordered_map<persistence::EventId, std::shared_ptr<PickupReceipt>, persistence::EventHash> receipts;
};

std::unique_ptr<Storage> storage;

std::filesystem::path EnvironmentPath(const wchar_t* name)
{
    const auto* value = _wgetenv(name);
    return value ? std::filesystem::path(value) : std::filesystem::path{};
}

persistence::Request MakeRequest(const Storage& storage, const persistence::Owner& owner,
    persistence::Operation operation, const persistence::EventId& event, int amount = 0)
{
    return {storage.ledger, event, {}, owner.account, operation, {}, amount, owner};
}
#endif
}

bool Persistent() { return persistent; }

void NotifyCredit(CBasePlayer& player, int amount)
{
    if (amount <= 0 || !player.pev || player.has_disconnected || !(player.pev->flags & FL_CLIENT) ||
        (player.pev->flags & (FL_FAKECLIENT | FL_PROXY | FL_DORMANT | FL_KILLME))) return;
    char message[64];
    Q_snprintf(message, sizeof(message), "战利品到账：+%d 金币\n", amount);
    ClientPrint(player.pev, HUD_PRINTTALK, message);
}

void Initialize()
{
    if (initialized) return;
    initialized = true;
    const char* directory = std::getenv("GOLDCRAFT_CSO_PERSISTENCE_ROOT");
    persistent = directory && *directory;
    if (!persistent) return;
#ifdef GOLDCRAFT_POSTGRES
    try
    {
        char gameDirectory[512]{};
        GET_GAME_DIR(gameDirectory);
        gameDirectory[sizeof(gameDirectory) - 1] = 0;
        if (*gameDirectory)
        {
            const auto game = std::filesystem::absolute(std::filesystem::u8path(gameDirectory)).lexically_normal();
            const std::array roots{game, game.parent_path() / L"cstrike_downloads"};
            const persistence::RuntimeFiles files{EnvironmentPath(L"GOLDCRAFT_CSO_PERSISTENCE_ROOT"),
                EnvironmentPath(L"PGSERVICEFILE"), EnvironmentPath(L"PGPASSFILE")};
            persistence::Configuration config;
            std::string diagnostic;
            if (persistence::LoadRuntimeConfiguration(files, roots, config, diagnostic))
            {
                if (config.enabled) storage = std::make_unique<Storage>(config);
                else persistent = false;
                return;
            }
            ALERT(at_console, "GoldCraft loot coins: %s\n", diagnostic.c_str());
            return;
        }
    }
    catch (...) {}
    ALERT(at_console, "GoldCraft loot coins: PostgreSQL initialization failed.\n");
#else
    ALERT(at_console, "GoldCraft loot coins: this build has no PostgreSQL support.\n");
#endif
}

void Shutdown()
{
#ifdef GOLDCRAFT_POSTGRES
    if (storage) storage->worker.RequestStop();
    storage.reset();
#endif
    initialized = persistent = false;
}

void Poll()
{
#ifdef GOLDCRAFT_POSTGRES
    if (!storage) return;
    auto& service = *storage;
    for (unsigned delivered = 0; delivered < 8; ++delivered)
    {
        const auto notice = service.worker.Poll();
        if (!notice) break;
        const auto& request = notice->request;
        const auto receipt = service.receipts.find(request.event);
        bool notify{};
        if (receipt != service.receipts.end())
        {
            if (notice->kind == persistence::NoticeKind::Durable)
                receipt->second->state = PickupState::Saved;
            else if (notice->kind == persistence::NoticeKind::JournalFailed)
            {
                receipt->second->state = PickupState::Failed;
                service.receipts.erase(receipt);
            }
            else if (notice->kind == persistence::NoticeKind::Finished &&
                     notice->reply.outcome != persistence::Outcome::Unavailable)
            {
                notify = !notice->recovered && request.operation == persistence::Operation::CreditCoins &&
                    notice->reply.outcome == persistence::Outcome::Applied;
                service.receipts.erase(receipt);
            }
        }
        if (notice->kind != persistence::NoticeKind::Finished &&
            notice->kind != persistence::NoticeKind::JournalFailed) continue;
        if (request.owner.slot == 0 || request.owner.slot >= service.balances.size()) continue;
        auto& balance = service.balances[request.owner.slot];
        if (balance.account != request.account || balance.connection != request.owner.connection) continue;
        if (request.operation == persistence::Operation::Snapshot &&
            notice->reply.outcome != persistence::Outcome::Unavailable)
            balance.reading = false;
        if (notice->kind != persistence::NoticeKind::Finished) continue;
        if (notice->reply.outcome == persistence::Outcome::Applied && balance.revision <= notice->reply.revision)
        {
            balance.amount = notice->reply.coins;
            balance.revision = notice->reply.revision;
        }
        if (notify)
        {
            const auto access = service.access;
            auto* player = dynamic_cast<CBasePlayer*>(CSOL_ScenarioPlayerEntity(request.owner.slot, access));
            if (storage.get() != &service) return;
            if (!player) continue;
            const EHANDLE handle(player);
            const auto current = service.identity.CurrentOwner(request.owner.slot);
            if (storage.get() != &service) return;
            if (current && current->connection == request.owner.connection &&
                current->userid == request.owner.userid && current->account == request.account &&
                access->Allowed() && handle.Get<CBasePlayer>() == player && access->Allowed())
                NotifyCredit(*player, static_cast<int>(request.amount));
            if (storage.get() != &service) return;
        }
    }
    if (service.worker.State() == persistence::WorkerState::StorageFailed)
    {
        for (const auto& entry : service.receipts)
            if (entry.second->state == PickupState::Saving) entry.second->state = PickupState::Failed;
        service.receipts.clear();
    }
#endif
}

std::optional<std::int64_t> ReadBalance(CBasePlayer& player,
    std::shared_ptr<const CSOLScenarioEntityAccess> access)
{
#ifdef GOLDCRAFT_POSTGRES
    if (storage)
    {
        const auto owner = storage->Identify(player, std::move(access));
        if (!owner) return {};
        auto& balance = storage->balances[owner->slot];
        if (balance.revision >= 0) return balance.amount;
        const auto now = std::chrono::steady_clock::now();
        if (!balance.reading && now >= balance.retry)
        {
            balance.retry = now + std::chrono::seconds(2);
            if (const auto event = persistence::EventId::Generate())
            {
                const auto request = MakeRequest(*storage, *owner, persistence::Operation::Snapshot, *event);
                balance.reading = storage->worker.Submit(request) == persistence::Submission::Queued;
            }
        }
    }
#else
    (void)player;
    (void)access;
#endif
    return {};
}

std::shared_ptr<const PickupReceipt> Credit(CBasePlayer& player,
    std::shared_ptr<const CSOLScenarioEntityAccess> access, int amount)
{
#ifdef GOLDCRAFT_POSTGRES
    if (storage && storage->receipts.size() < 256 && amount > 0 && amount <= 1000)
    {
        const auto owner = storage->Identify(player, std::move(access));
        if (!owner) return {};
        const auto event = persistence::EventId::Generate();
        if (!event) return {};
        auto receipt = std::make_shared<PickupReceipt>();
        const auto [position, inserted] = storage->receipts.emplace(*event, receipt);
        if (!inserted) return {};
        const auto request = MakeRequest(*storage, *owner, persistence::Operation::CreditCoins, *event, amount);
        if (storage->worker.Submit(request) == persistence::Submission::Queued) return receipt;
        storage->receipts.erase(position);
    }
#else
    (void)player;
    (void)access;
    (void)amount;
#endif
    return {};
}
}
