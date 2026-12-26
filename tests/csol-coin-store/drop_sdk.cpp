// SPDX-License-Identifier: GPL-3.0-or-later
// Standalone SDK test. Share the existing anonymous Fixture in this TU only.
// Supply the test engine approval boundary instead of linking the actual
// swds resolver. Game, identity validation, outbox and PostgreSQL are real.
#include "../csol-scenario-rules-session/drops.cpp"
#include "../../native/csol/server/custom/loot_coin_storage.h"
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

void Scenario(Engine& e, std::string_view mode, std::int64_t expected)
{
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
        Require(mode == "credit" || mode == "read" || mode == "offline" || mode == "local" || mode == "denied" || mode == "resume", "known mode");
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
