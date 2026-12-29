// SPDX-License-Identifier: GPL-3.0-or-later
// Standalone SDK test. Share the existing anonymous Fixture in this TU only.
// Supply the test engine approval boundary instead of linking the actual
// swds resolver. Game, identity validation, outbox and PostgreSQL are real.
#include "../csol-scenario-rules-session/drops.cpp"
#include "../../native/csol/server/custom/loot_coin_storage.h"
#include "../../native/csol/server/custom/scenario_coin_wallet.h"
#include "../../native/csol/server/scenario/core/game_rules_gate.h"
#include "../../native/csol/server/scenario/core/scenario_runtime.h"
#include "../../native/csol/server/persistence/steam_identity.h"
#include "../../native/include/goldcraft/steam_approval_api.hpp"
#include <chrono>
#include <thread>

namespace ap = goldcraft::steamapproval;
namespace loot = csol::scenario::loot;
using namespace sdk_test;

namespace {
constexpr std::uint64_t account = 76561197960267421ull;
std::uint64_t generation = 1;
unsigned notifications{}, rolls{}, extraNotices{};
int ticket{40};
std::string extraText;
auto actualRandom = g_engfuncs.pfnRandomLong;
bool approved{true};
bool swapped{};

int Approved(std::uint32_t slot, std::int32_t user, ap::Identity* out, std::uint32_t size)
{
    if (!approved || !out || size != sizeof(*out) || (slot != 1 && slot != 2) || user != int(slot)) return 0;
    *out = {sizeof(*out), slot, user, 0, account + unsigned((slot == 2) != swapped), generation * 2 + slot};
    return 1;
}
int Current(const ap::Identity* identity, std::uint32_t size)
{
    ap::Identity result{};
    return identity && Approved(identity->slot, identity->userid, &result, size) && result == *identity;
}
void* Lookup(const char* api)
{
    static ap::Api service{ap::ApiVersion, sizeof(ap::Api), Approved, Current};
    return std::strcmp(api, ap::ApiName) == 0 ? &service : nullptr;
}

void CurrencyText(const char* value)
{
    if (value && std::string_view(value).starts_with("战利品到账")) ++notifications;
    if (value && std::string_view(value).starts_with("战利品额外获得"))
    {
        ++extraNotices;
        extraText = value;
    }
}

template<class Test> void Until(Test test, const char* label)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(14);
    do
    {
        loot::Poll();
        if (test()) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    } while (std::chrono::steady_clock::now() < end);
    Require(false, label);
}

void Balance(Fixture& f, CBasePlayer* player, std::int64_t expected)
{
    Until([&] { return f.drops->CoinBalance(*player) == expected; }, "account balance readback");
    Check(f.drops->CoinBalance(*player) == expected, "second read keeps confirmed balance");
}

void Pick(Engine& e, Fixture& f, edict_t* box)
{
    const int money = f.player->m_iAccount;
    // Touch just after the normal expiration tick, the worst case for
    // accidentally polling the receipt on the one-second expiration clock.
    e.api.pfnThink(box);
    Require(box->v.nextthink > e.globals.time, "ordinary expiry check is not a per-frame poll");
    const auto start = std::chrono::steady_clock::now();
    e.api.pfnTouch(box, f.player->edict());
    e.api.pfnTouch(box, f.player->edict());
    Check((box->v.effects & EF_NODRAW) && box->v.nextthink > 0 && box->v.nextthink <= e.globals.time,
          "accepted touch immediately hides the box and schedules the next physics pass");
    Check(!(box->v.flags & FL_KILLME), "a merely queued pickup is not consumed");
    auto retry = std::chrono::steady_clock::now() + std::chrono::milliseconds(550);
    Until([&] {
        // Keep touching while the first connection attempt is in progress.
        // The production pickup enforces its own half-second retry window.
        if (std::chrono::steady_clock::now() >= retry)
        {
            e.globals.time += 0.55f;
            retry += std::chrono::milliseconds(550);
            e.api.pfnTouch(box, f.player->edict());
        }
        e.globals.time += .01f;
        if (box->v.nextthink > 0 && box->v.nextthink <= e.globals.time)
            e.api.pfnThink(box);
        return (box->v.flags & FL_KILLME) != 0;
    }, "durable outbox receipt retires the actual pickup");
    e.api.pfnTouch(box, f.player->edict());
    std::cout << "touchToRemovalMs=" <<
        std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now() - start).count() << '\n';
    Check(f.drops->Rewards().empty() && f.drops->PendingRewardCount() == 2, "one reward despite repeated Touch");
    Check(f.player->m_iAccount == money, "CS money untouched");
}


using Wallet = loot::ScenarioCoinWallet;
using Payment = Wallet::Result;

struct Order
{
    Wallet::Intent intent;
    bool accept{true};
    std::optional<Payment> result;
    int grants{};
    Engine* engine{};
    edict_t* box{};
};
Order order;

void Paid(int slot, int userid, const Wallet::Intent& intent, Payment result)
{
    Check(slot == 1 && userid == 1 && intent.token == order.intent.token &&
        intent.mapGeneration == order.intent.mapGeneration &&
        intent.roundGeneration == order.intent.roundGeneration &&
        intent.price == order.intent.price && !order.result, "exactly one result bound to the original intent");
    order.result = result;
}

bool Grant(CBasePlayer& player, const Wallet::Intent& intent)
{
    Check(++order.grants == 1 && intent.token == order.intent.token, "single-use gameplay callback");
    Check(Wallet::Pending(player) &&
        Wallet::Purchase(player, intent, Grant, Paid) == Payment::Busy, "reentrant purchase rejected");
    if (order.box) order.engine->api.pfnTouch(order.box, player.edict());
    return order.accept;
}

void InstallWallet(Engine& e, Fixture& f)
{
    CSOLScenarioSdkScope scope;
    auto runtime = CSOL_ScenarioRuntimeForAccess(scope.EntityAccess().get());
    Require(scope.Scenario() && scope.Current() && runtime && runtime->session == f.session,
        "real SDK scope matches the fixture's active scenario");
    // The drop fixture installs the session but builds its players and drops
    // independently. The production wallet must bind the same live services.
    runtime->players = f.players;
    runtime->drops = f.drops;
    f.player->m_iJoiningState = JOINED;
    e.Set("csol_custom_loot_coins", "1");
    e.Set("csol_custom_loot_coins_max_1", "200");
    e.Set("csol_custom_loot_coins_min_1", "200");
}

void StartOrder(Fixture& f, int price, Payment expected, bool accept = true, edict_t* box = nullptr)
{
    static std::uint64_t token;
    order = {};
    order.intent = {f.session->Map().SpawnPoints().Generation(),
        f.session->Map().RoundGeneration(), ++token, price};
    order.accept = accept;
    order.box = box;
    order.engine = &f.engine;
    auto result = Payment::Busy;
    Until([&]
    {
        result = Wallet::Purchase(*f.player, order.intent, Grant, Paid);
        return result != Payment::Busy;
    }, "wallet submission");
    if (result != expected)
        std::cerr << "FAIL token=" << token << " expected=" << int(expected) << " returned=" << int(result) << '\n';
    Require(result == expected && !order.result, "submission result precedes callback");
    Check(Wallet::Pending(*f.player) == (result == Payment::Pending), "only asynchronous orders retain a lock");
    if (result == Payment::Pending)
        Check(Wallet::Purchase(*f.player, order.intent, Grant, Paid) == Payment::Busy && !order.grants,
            "a double click has no second payment or early gameplay callback");
}

void WaitOrder(Payment expected, int grants)
{
    Until([] { return order.result.has_value(); }, "main-thread purchase completion");
    Check(order.result == expected && order.grants == grants, "only an eligible charge can reach gameplay");
}

void WalletScenario(Engine& e, std::string_view mode, std::int64_t expected)
{
    const bool local = mode == "wallet-local";
    Require(loot::Persistent() != local, "wallet persistence mode");
    {
        Fixture f(e);
        InstallWallet(e, f);
        const int money = f.player->m_iAccount;
        Balance(f, f.player, expected);
        Require(Wallet::Balance(*f.player) == expected, "wallet reads the actual drop balance");
        if (mode == "wallet-restart")
        {
            Check(!Wallet::Pending(*f.player) && !order.grants && !order.result,
                "recovery never replays gameplay or binds a new slot to the old order");
            return;
        }
        if (mode == "wallet-abandon")
        {
            StartOrder(f, 40, Payment::Pending);
            // The controller checks the actual committed debit on a second
            // database connection. End this process before delivering Poll.
            std::cout << "wallet-awaiting-restart" << std::endl;
            std::string disposition;
            Require(bool(std::getline(std::cin, disposition)) && disposition == "shutdown", "restart signal");
            Check(!order.grants && !order.result, "no gameplay disposition before process restart");
            loot::Shutdown();
            return;
        }
        if (mode == "wallet-legacy")
        {
            StartOrder(f, 40, Payment::DebitNotInstalled);
            auto receipt = loot::Credit(*f.player, f.session->Map().EntityAccess(),
                loot::MaxPickupCoins, loot::PickupSource::Personal, 1);
            Require(bool(receipt), "legacy reward still accepted");
            Balance(f, f.player, expected+1000);
            Check(!order.grants && f.player->m_iAccount == money,
                "legacy ledger blocks spending and preserves the base reward");
            return;
        }
        Require(local || mode == "wallet-pg", "known wallet scenario");
        auto stale = Wallet::Intent{f.session->Map().SpawnPoints().Generation(),
            f.session->Map().RoundGeneration(), 456, 40};
        ++stale.mapGeneration;
        Check(Wallet::Purchase(*f.player, stale, Grant, Paid) == Payment::Stale, "changed map quote");
        --stale.mapGeneration;
        ++stale.roundGeneration;
        Check(Wallet::Purchase(*f.player, stale, Grant, Paid) == Payment::Stale, "changed round quote");
        --stale.roundGeneration;
        stale.price = 0;
        Check(Wallet::Purchase(*f.player, stale, Grant, Paid) == Payment::Stale, "zero price rejected");
        stale.price = 40;
        f.player->pev->flags |= FL_FAKECLIENT;
        Check(!Wallet::Balance(*f.player) &&
            Wallet::Purchase(*f.player, stale, Grant, Paid) == Payment::Stale, "fake client blocked");
        f.player->pev->flags &= ~FL_FAKECLIENT;
        f.ThreeBoxes();
        const auto boxes = f.Boxes();
        if (local)
        {
            StartOrder(f, 40, Payment::Insufficient);
            Check(!order.grants && Wallet::Balance(*f.player) == expected, "insufficient map coins");
            e.api.pfnTouch(boxes[0], f.player->edict());
            expected += 200;
            Require(Wallet::Balance(*f.player) == expected, "actual local pickup");
            StartOrder(f, 40, Payment::Stale, false, boxes[1]);
            expected += 200;
            Check(order.grants == 1 && Wallet::Balance(*f.player) == expected,
                "failed quote refunded exactly even with a nested pickup");
            for (const auto price : {40, 15, 60, 120})
            {
                StartOrder(f, price, Payment::Applied);
                expected -= price;
                Check(order.grants == 1 && Wallet::Balance(*f.player) == expected &&
                    f.player->m_iAccount == money, "map purchase spends only loot coins");
            }
            return;
        }
        Pick(e, f, boxes[0]);
        expected += 200;
        Balance(f, f.player, expected);
        auto receipt = loot::Credit(*f.player, f.session->Map().EntityAccess(),
            loot::MaxPickupCoins, loot::PickupSource::Personal, 1);
        Require(bool(receipt), "bonus with a 15 percent coin boost");
        expected += loot::MaxPickupCoins;
        Balance(f, f.player, expected);
        StartOrder(f, int(expected+1), Payment::Pending);
        WaitOrder(Payment::Insufficient, 0);
        Check(!Wallet::Pending(*f.player) && Wallet::Balance(*f.player) == expected,
            "insufficient coins unlock the buyer");
        StartOrder(f, 40, Payment::Pending);
        WaitOrder(Payment::Applied, 1);
        expected -= 40;
        Balance(f, f.player, expected);
        StartOrder(f, 17, Payment::Pending, false);
        WaitOrder(Payment::Stale, 1);
        Balance(f, f.player, expected);
        StartOrder(f, 61, Payment::Pending);
        ++f.player->m_iNumSpawns;
        WaitOrder(Payment::Stale, 0);
        Balance(f, f.player, expected);
        StartOrder(f, 126, Payment::Pending);
        approved = false;
        WaitOrder(Payment::Stale, 0);
        Check(!Wallet::Balance(*f.player), "revoked identity cannot see a cached balance");
        approved = true;
        ++generation;
        Balance(f, f.player, expected);
        StartOrder(f, 244, Payment::Pending);
        f.player->has_disconnected = true;
        WaitOrder(Payment::Stale, 0);
        ++generation;
        f.player->has_disconnected = false;
        Balance(f, f.player, expected);
        StartOrder(f, 39, Payment::Pending);
        ++generation;
        swapped = true;
        WaitOrder(Payment::Stale, 0);
        Balance(f, f.player, 0);
        ++generation;
        swapped = false;
        Balance(f, f.player, expected);
        Check(f.player->m_iAccount == money, "real PostgreSQL transactions leave CS money alone");
        StartOrder(f, 20, Payment::Pending);
    }
    {
        Fixture next(e);
        InstallWallet(e, next);
        WaitOrder(Payment::Stale, 0);
        Balance(next, next.player, expected);
        Check(!Wallet::Pending(*next.player) && Wallet::Balance(*next.player) == expected,
            "old map's pending order cannot lock or charge the next map");
    }
}

void Scenario(Engine& e, std::string_view mode, std::int64_t expected)
{
    if (mode.starts_with("wallet-")) { WalletScenario(e, mode, expected); return; }
    const bool local = mode == "local";
    Require(loot::Persistent() != local, "correct persistence mode");
    if (local) { PickupAndClose(e); return; }
    {
        Fixture f(e);
        f.ThreeBoxes();
        e.Set("csol_custom_loot_coins", "1");
        e.Set("csol_custom_loot_coins_max_1", "200");
        e.Set("csol_custom_loot_coins_min_1", "200");
        const auto boxes = f.Boxes();
        auto* other = f.CreatePlayer(2);
        Require(CSOL_ReadLootCoinRange(1)[0] == 200, "fixed test amount");
        actualRandom = g_engfuncs.pfnRandomLong;
        g_engfuncs.pfnRandomLong = [](int32 low, int32 high) -> int32
        {
            if (low == 1 && high == 40)
            {
                ++rolls;
                return rolls == 1 ? ticket : ticket == 40 ? 1 : 40;
            }
            return actualRandom(low, high);
        };
        approved = false;
        Check(!f.drops->CoinBalance(*f.player), "unapproved player never receives a temporary balance");
        e.api.pfnTouch(boxes[0], f.player->edict());
        e.api.pfnThink(boxes[0]);
        Check(!(boxes[0]->v.flags & FL_KILLME) && f.drops->PendingRewardCount() == 3, "pending identity cannot collect");
        Check(!(boxes[0]->v.effects & EF_NODRAW), "an unaccepted submission stays visible");
        approved = true;
        e.globals.time += 1.0f;
        e.api.pfnTouch(boxes[0], other->edict());
        Check(f.drops->PendingRewardCount() == 3, "foreign player denied");
        if (mode == "denied")
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            Check(!f.drops->CoinBalance(*f.player), "invalid configuration does not fall back");
            e.api.pfnTouch(boxes[0], f.player->edict());
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            loot::Poll();
            e.api.pfnThink(boxes[0]);
            Check(!f.drops->CoinBalance(*f.player) && !(boxes[0]->v.flags & FL_KILLME) &&
                !(boxes[0]->v.effects & EF_NODRAW), "broken configuration preserves a visible box");
            return;
        }
        if (mode == "offline" || mode == "resume")
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(350));
            Pick(e, f, boxes[0]);
            Check(notifications == 0 && !f.drops->CoinBalance(*f.player), "outbox alone does not show an applied credit");
            if (mode == "offline") return;
            std::cout << "durable while offline" << std::endl;
            expected += 200;
            Balance(f, f.player, expected);
            Check(notifications == 1, "the connected player is notified on recovery");
        }
        Balance(f, f.player, expected);
        Balance(f, other, 0);
        Check(notifications == unsigned(mode == "resume"), "snapshots do not emit extra receipts");
        if (mode == "credit")
        {
            Pick(e, f, boxes[0]);
            expected += 200;
            Balance(f, f.player, expected);
            Check(notifications == 1, "single notification for a confirmed credit");
            e.globals.time += 10.0f;
            e.api.pfnThink(boxes[1]);
            Check(f.drops->PendingRewardCount() == 1, "timeouts never pay");
        }
        if (mode == "credit" || mode == "resume")
        {
            static constexpr std::string_view names[] = {
                "30% 生命恢复剂", "全效生命恢复剂", "战斗复活", "回合重置"};
            Check(rolls == 1, "identity delay and repeated Touch do not reroll a personal box");
            Check(extraNotices == unsigned(ticket <= 4), "only four of the forty tickets add an item");
            if (ticket <= 4) Check(extraText.find(names[ticket - 1]) != std::string::npos,
                "receipt matches the awarded item");
            std::cout << "ticket=" << ticket << " rolls=" << rolls << " extras=" << extraNotices << '\n';
        }
        g_engfuncs.pfnRandomLong = actualRandom;
        approved = false;
        Check(!f.drops->CoinBalance(*f.player), "approval revocation hides cached amount");
        ++generation; swapped = true; approved = true;
        Balance(f, other, expected);
        Balance(f, f.player, 0);
        ++generation; swapped = false;
        Balance(f, f.player, expected);
        Balance(f, other, 0);
    }
    // Retire the actual rules, entities and player registries, then start a
    // fresh map in the very same process. A new player can occupy either slot.
    {
        Fixture next(e);
        e.Set("csol_custom_loot_coins", "1");
        Balance(next, next.player, expected);
        Check(notifications == unsigned(mode == "credit" || mode == "resume"), "no duplicate after map change");
    }
    std::cout << "confirmed coins=" << expected << " notices=" << notifications << " reconnect=1 map=1\n";
}
}

namespace csol::persistence {
PluginApiLookup ResolveSteamApprovalLookup() { return Lookup; }
}

int main(int argc, char** argv)
{
    std::unique_ptr<Engine> engine;
    try
    {
        Require(argc == 4 || argc == 5, "mode, test resource root, expected balance, optional ticket");
        if (argc == 5) ticket = std::stoi(argv[4]);
        Require(ticket >= 1 && ticket <= 40, "valid controlled roll");
        const std::string_view mode(argv[1]);
        Require(mode == "credit" || mode == "read" || mode == "offline" || mode == "local" || mode == "denied" || mode == "resume" ||
            mode.starts_with("wallet-"), "known mode");
        Require(std::filesystem::exists("../isolated-coin-test.marker") &&
            std::filesystem::is_directory("cstrike") && std::filesystem::current_path().filename() == "cs" &&
            !std::filesystem::equivalent("cstrike", argv[2]), "isolated test server only");
        engine = std::make_unique<Engine>();
        g_engfuncs.pfnWriteString = CurrencyText;
        ServiceResources resources(argv[2]);
        Scenario(*engine, mode, std::stoll(argv[3]));
    }
    catch (const std::exception& error)
    {
        ++failures;
        std::cerr << "FAIL " << error.what() << '\n';
    }
    loot::Shutdown();
    if (engine && failures) for (const auto& line : engine->events)
        if (line.starts_with("alert:") || line.starts_with("print:[coins]")) std::cerr << line.substr(0, 240) << '\n';
    engine.reset();
    std::cout << "coin-sdk checks=" << checks << " failures=" << failures << '\n';
    return failures ? 1 : 0;
}
