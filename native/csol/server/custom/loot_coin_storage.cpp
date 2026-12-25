// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "loot_coin_storage.h"

#include <cstdlib>

#ifdef GOLDCRAFT_POSTGRES
#include "../persistence/runtime_config.hpp"
#include "../persistence/steam_identity.h"
#include "../../../include/goldcraft/steam_approval_api.hpp"
#include "../persistence/worker.hpp"
#include "../scenario/core/scenario_entity_lookup.h"
#include "../scenario/core/scenario_item_bridge.h"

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
    EHANDLE player;
    int spawns{};
    bool dead{};
    std::chrono::steady_clock::time_point retry{};
};

struct Storage
{
    explicit Storage(const persistence::Configuration& config)
        : ledger(config.database.ledger),
          worker(config.outbox, ledger, persistence::MakePostgresStore(config.database)),
          adapter(worker), host(consumables::LiveGateway()),
          items(host, adapter, identity.Registry(), claims, ledger) {}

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
        {
            balance = {};
            balance.account = owner->account;
            balance.connection = owner->connection;
        }
        if (!access->Allowed() || handle.Get<CBasePlayer>() != &player) return {};
        balance.player = handle;
        balance.spawns = player.m_iNumSpawns;
        balance.dead = vars.deadflag != DEAD_NO;
        return owner;
    }

    persistence::EventId ledger;
    persistence::Worker worker;
    persistence::SteamIdentity identity;
    persistence::EffectClaims claims;
    consumables::WorkerLedger adapter;
    consumables::SdkHost host;
    consumables::Service items;
    bool polling{};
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

#ifdef GOLDCRAFT_POSTGRES
consumables::Service* Items() { return storage ? &storage->items : nullptr; }

bool ItemsOnline()
{
    if (!storage || storage->worker.State() != persistence::WorkerState::Ready) return false;
    const auto last = storage->worker.LastOutcome();
    return last == persistence::Outcome::Applied || last == persistence::Outcome::Insufficient;
}

unsigned BindItems(CBasePlayer& player, std::shared_ptr<const CSOLScenarioEntityAccess> access)
{
    if (!storage || !player.pev) return 0;
    const auto owner = storage->Identify(player, std::move(access));
    return owner ? owner->slot : 0;
}

std::optional<persistence::Owner> BoundOwner(unsigned slot, CBasePlayer*& player)
{
    player = nullptr;
    if (!storage || !storage->access || !storage->access->Allowed()) return {};
    const auto owner = storage->identity.Registry().Get(slot);
    if (!owner) return {};
    const auto& binding = storage->balances[slot];
    auto* entity = binding.player.Get<CBasePlayer>();
    if (!entity || !entity->pev || entity->has_disconnected ||
        entity->pev->flags & (FL_FAKECLIENT | FL_PROXY | FL_DORMANT | FL_KILLME) ||
        binding.account != owner->account || binding.connection != owner->connection ||
        binding.spawns != entity->m_iNumSpawns || binding.dead != (entity->pev->deadflag != DEAD_NO))
        return {};
    player = entity;
    return owner;
}
#endif

void NotifyCredit(CBasePlayer& player, int amount, PickupSource source)
{
    if (amount <= 0 || !player.pev || player.has_disconnected || !(player.pev->flags & FL_CLIENT) ||
        (player.pev->flags & (FL_FAKECLIENT | FL_PROXY | FL_DORMANT | FL_KILLME))) return;
    char message[64];
    Q_snprintf(message, sizeof(message), source == PickupSource::RoadSupply
        ? "【补给箱】获得 %d 金币\n" : "战利品到账：+%d 金币\n", amount);
    ClientPrint(player.pev, HUD_PRINTTALK, message);
}

namespace
{
void CoinStatus()
{
    if (!persistent) { SERVER_PRINT("[coins] map-only (no permanent account configured)\n"); return; }
#ifdef GOLDCRAFT_POSTGRES
    if (!storage) { SERVER_PRINT("[coins] unavailable: check private configuration\n"); return; }
    auto& worker = storage->worker;
    if (worker.State() == persistence::WorkerState::StorageFailed)
    {
        SERVER_PRINT("[coins] unavailable: outbox locked, damaged or inaccessible\n");
        return;
    }
    const auto last = worker.LastOutcome();
    const char* state = (last == persistence::Outcome::Applied ||
        last == persistence::Outcome::Insufficient) ? "verified" :
        last == persistence::Outcome::Cancelled ? "waiting" :
        last == persistence::Outcome::Unavailable ? "offline" :
        last == persistence::Outcome::WrongLedger ? "wrong-ledger" : "rejected";
    namespace approval = goldcraft::steamapproval;
    const auto lookup = persistence::ResolveSteamApprovalLookup();
    const auto* api = lookup ? static_cast<const approval::Api*>(lookup(approval::ApiName)) : nullptr;
    const bool compatible = api && api->version == approval::ApiVersion && api->size == sizeof(*api) &&
        api->getApproved && api->isCurrent;
    char message[160]{};
    Q_snprintf(message, sizeof(message), "[coins] PostgreSQL last=%s pending=%u engine=%s\n",
        state, static_cast<unsigned>(worker.Pending()),
        compatible ? "present" : "missing");
    SERVER_PRINT(message);
    worker.CheckNow();
#else
    SERVER_PRINT("[coins] unavailable: PostgreSQL was not compiled in\n");
#endif
}
}

void Initialize()
{
    if (initialized) return;
    initialized = true;
    if (g_engfuncs.pfnAddServerCommand) ADD_SERVER_COMMAND("csol_coin_status", CoinStatus);
    const char* directory = std::getenv("GOLDCRAFT_CSO_PERSISTENCE_ROOT");
    persistent = directory && *directory;
#ifdef GOLDCRAFT_POSTGRES
    try
    {
        char gameDirectory[512]{};
        if (g_engfuncs.pfnGetGameDir) GET_GAME_DIR(gameDirectory);
        gameDirectory[sizeof(gameDirectory) - 1] = 0;
        if (*gameDirectory)
        {
            const auto game = std::filesystem::absolute(std::filesystem::u8path(gameDirectory)).lexically_normal();
            const auto server = game.parent_path();
            const std::array roots{game, server / L"cstrike_downloads", server / L"launcher-public"};
            persistence::Configuration config;
            std::string diagnostic;
            // Room workers live under <root>/.bingsang-rooms/slot-N/cs.
            // Share the deployment's account service without cloning private
            // files. Each worker keeps a stable, separately locked journal.
            const auto parent = server.parent_path();
            const bool room = parent.parent_path().filename() == L".bingsang-rooms";
            const auto slot = parent.filename().wstring();
            if (room && (server.filename() != L"cs" || game.filename() != L"cstrike" ||
                slot.size() != 7 || !slot.starts_with(L"slot-") ||
                slot[5] < L'0' || slot[5] > L'9' || slot[6] < L'0' || slot[6] > L'9' ||
                slot == L"slot-00"))
            {
                persistent = true;
                SERVER_PRINT("[coins] invalid room directory\n");
                return;
            }
            bool loaded{};
            if (persistent)
            {
                const persistence::RuntimeFiles files{EnvironmentPath(L"GOLDCRAFT_CSO_PERSISTENCE_ROOT"),
                    EnvironmentPath(L"PGSERVICEFILE"), EnvironmentPath(L"PGPASSFILE")};
                loaded = persistence::LoadRuntimeConfiguration(files, roots, config, diagnostic);
            }
            else
            {
                // The packaged dedicated server starts in <root>/cs. The
                // installer creates a private sibling outside all game trees.
                if (_wcsicmp(server.filename().c_str(), L"cs") ||
                    _wcsicmp(game.filename().c_str(), L"cstrike")) return;
                const auto deployment = room ? parent.parent_path().parent_path() : parent;
                const auto local = deployment / persistence::CoinDirectory;
                std::error_code error;
                const auto status = std::filesystem::symlink_status(local, error);
                if (status.type() == std::filesystem::file_type::not_found)
                {
                    if (g_engfuncs.pfnServerPrint) SERVER_PRINT("[coins] map-only. Run Install-Coins.cmd to enable PostgreSQL.\n");
                    return;
                }
                // A broken or unreadable installation cannot silently award
                // disposable map coins. Explicit service settings take precedence.
                persistent = true;
                if (std::getenv("PGPASSWORD") || std::getenv("PGSERVICE"))
                    diagnostic = "Clear PGPASSWORD/PGSERVICE for the dedicated local coin login";
                else loaded = persistence::LoadLocalCoins(local, roots, config, diagnostic);
            }
            if (loaded)
            {
                if (config.enabled)
                {
                    if (room) config.outbox += L"-" + slot;
                    storage = std::make_unique<Storage>(config);
                    if (g_engfuncs.pfnServerPrint)
                        SERVER_PRINT("[coins] PostgreSQL configured. Run csol_coin_status to check the ledger.\n");
                }
                else persistent = false;
                return;
            }
            ALERT(at_console, "GoldCraft loot coins: %s\n", diagnostic.c_str());
            return;
        }
    }
    catch (...) {}
    persistent = true;
    if (g_engfuncs.pfnAlertMessage) ALERT(at_console, "GoldCraft loot coins: PostgreSQL initialization failed.\n");
#else
    if (persistent) ALERT(at_console, "GoldCraft loot coins: this build has no PostgreSQL support.\n");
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
    if (!storage || storage->polling) return;
    auto& service = *storage;
    struct PollGuard
    {
        Storage* value;
        ~PollGuard() { if (storage.get() == value) value->polling = false; }
    } guard{&service};
    service.polling = true;
    for (unsigned delivered = 0; delivered < 8; ++delivered)
    {
        const auto notice = service.worker.Poll();
        if (!notice) break;
        const auto& request = notice->request;
        if (!request.asset.empty() && notice->kind != persistence::NoticeKind::Durable)
        {
            // The only consumer of Worker::Poll. Revalidate before the SDK
            // checks the stamp, even if a different player now owns the slot.
            if (request.owner.slot && request.owner.slot < service.balances.size())
            {
                auto* entity = service.balances[request.owner.slot].player.Get<CBasePlayer>();
                if (entity) service.Identify(*entity, service.access);
                if (storage.get() != &service) return;
            }
            service.items.Receipt(*notice);
            if (storage.get() != &service) return;
            if (request.operation == persistence::Operation::CreditCoins ||
                request.operation == persistence::Operation::RefundDebit)
            {
                for (unsigned slot = 1; slot < service.balances.size(); ++slot)
                {
                    auto& cached = service.balances[slot];
                    if (cached.account != request.account) continue;
                    auto* entity = cached.player.Get<CBasePlayer>();
                    if (entity && service.Identify(*entity, service.access) && storage.get() == &service)
                        service.items.Award(slot, *notice);
                    if (storage.get() != &service) return;
                }
            }
        }
        const auto receipt = service.receipts.find(request.event);
        std::optional<PickupSource> notify;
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
                if (!notice->recovered && request.operation == persistence::Operation::CreditCoins &&
                    notice->reply.outcome == persistence::Outcome::Applied)
                    notify = receipt->second->source;
                service.receipts.erase(receipt);
            }
        }
        if (notice->kind != persistence::NoticeKind::Finished &&
            notice->kind != persistence::NoticeKind::JournalFailed) continue;
        // Recovered journal records have no live slot. A snapshot obtained
        // immediately after reconnect can also precede an older credit. Only
        // the same approved account may receive the newer absolute balance.
        // Never deliver an old pickup notification to its next connection.
        if (notice->kind == persistence::NoticeKind::Finished &&
            request.operation == persistence::Operation::CreditCoins &&
            notice->reply.outcome == persistence::Outcome::Applied)
        {
            for (auto& cached : service.balances)
            {
                if (cached.account == request.account && cached.revision >= 0 &&
                    cached.revision < notice->reply.revision)
                {
                    cached.amount = notice->reply.coins;
                    cached.revision = notice->reply.revision;
                }
            }
        }
        if (request.owner.slot == 0 || request.owner.slot >= service.balances.size()) continue;
        auto& balance = service.balances[request.owner.slot];
        if (balance.account != request.account || balance.connection != request.owner.connection) continue;
        if (request.operation == persistence::Operation::Snapshot && request.asset.empty() &&
            (notice->kind == persistence::NoticeKind::JournalFailed ||
             notice->reply.outcome != persistence::Outcome::Unavailable))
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
            {
                NotifyCredit(*player, static_cast<int>(request.amount), *notify);
                if (storage.get() != &service) return;
                static constexpr const char* bonus[] = {
                    "战利品额外获得：30% 生命恢复剂 ×1\n", "战利品额外获得：全效生命恢复剂 ×1\n",
                    "战利品额外获得：战斗复活 ×1\n", "战利品额外获得：回合重置 ×1\n"};
                for (unsigned i = 0; i < consumables::Assets.size(); ++i)
                    if (request.asset == consumables::Assets[i] && access->Allowed() &&
                        handle.Get<CBasePlayer>() == player && service.identity.Current(*current) &&
                        handle.Get<CBasePlayer>() == player && access->Allowed())
                        ClientPrint(player->pev, HUD_PRINTTALK, bonus[i]);
            }
            if (storage.get() != &service) return;
        }
    }
    service.items.Pump();
    if (storage.get() != &service) return;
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
    std::shared_ptr<const CSOLScenarioEntityAccess> access, int amount, PickupSource source, unsigned bonus)
{
#ifdef GOLDCRAFT_POSTGRES
    if (storage && bonus <= consumables::Assets.size() && storage->receipts.size() < 256 && amount > 0 && amount <= 1000)
    {
        const auto owner = storage->Identify(player, std::move(access));
        if (!owner) return {};
        const auto event = persistence::EventId::Generate();
        if (!event) return {};
        auto receipt = std::make_shared<PickupReceipt>();
        receipt->source = source;
        const auto [position, inserted] = storage->receipts.emplace(*event, receipt);
        if (!inserted) return {};
        auto request = MakeRequest(*storage, *owner, persistence::Operation::CreditCoins, *event, amount);
        if (bonus) request.asset = consumables::Assets[bonus - 1];
        if (storage->worker.Submit(request) == persistence::Submission::Queued) return receipt;
        storage->receipts.erase(position);
    }
#else
    (void)player;
    (void)access;
    (void)amount;
    (void)source;
    (void)bonus;
#endif
    return {};
}
}
