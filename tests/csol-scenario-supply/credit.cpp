// SPDX-License-Identifier: GPL-3.0-or-later
// Link this test against the server in place of the engine identity lookup.
// The isolated account approval is the only platform fixture. The inventory,
// ledger, supply, Touch, Think and network snapshot are the shipping code.
#define GOLDCRAFT_SUPPLY_FIXTURE_ONLY
#include "server.cpp"
#include "../../native/csol/server/custom/loot_coin_storage.h"
#include "../../native/csol/server/persistence/steam_identity.h"
#include "../../native/include/goldcraft/steam_approval_api.hpp"
#include <chrono>
#include <thread>

namespace {
namespace approval = goldcraft::steamapproval;
namespace ledger = csol::scenario::loot;
using namespace supply_test;

int Approved(std::uint32_t slot, std::int32_t user, approval::Identity* out, std::uint32_t size)
{
    if (!out || size != sizeof(*out) || slot != 1 || user != 71) return 0;
    *out = {sizeof(*out), slot, user, 0, 76561197960267421ull, 3};
    return 1;
}
int Current(const approval::Identity* id, std::uint32_t size)
{
    approval::Identity result{};
    return id && Approved(id->slot, id->userid, &result, size) && result == *id;
}
void* Lookup(const char* name)
{
    static approval::Api service{approval::ApiVersion, sizeof(approval::Api), Approved, Current};
    return std::strcmp(name, approval::ApiName) == 0 ? &service : nullptr;
}

using Clock = std::chrono::steady_clock;
template<typename Predicate>
void Until(Predicate done)
{
    const auto deadline = Clock::now() + std::chrono::seconds(15);
    do
    {
        ledger::Poll();
        if (done()) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    } while (Clock::now() < deadline);
    Require(false, "timed out waiting for a real outbox or account result");
}

void Run(const fs::path& root, std::int64_t expected, bool credit, bool respawn)
{
    Fixture f(root,false,false,2);
    World(f);
    Load(f,root);
    Open(f,arm::Svd);
    auto& p = *f.player;
    auto& drops = *f.runtime->drops;
    f.engine.Set("csol_custom_loot_coins","1");
    f.engine.Set("csol_custom_loot_coins_max_2","200");
    f.engine.Set("csol_custom_loot_coins_min_2","200");
    Require(ledger::Persistent() && CSOL_ReadLootCoinRange(2)[0] == 200, "isolated persistent supply");
    Until([&] { return drops.CoinBalance(p) == expected; });
    if (!credit) return;
    rewardRoll = 4;
    drops.UpdateSupplies(true);
    Counts(f,1);
    auto* box = Boxes().front();
    const int cash = p.m_iAccount;
    const auto start = Clock::now();
    f.engine.api.pfnTouch(box, p.edict());
    Check((box->v.effects & EF_NODRAW) && box->v.nextthink > 0 && box->v.nextthink <= gpGlobals->time,
          "accepted touch immediately hides public box and arms next frame");
    Check(!(box->v.flags & FL_KILLME) && pickupCues == 0, "unconfirmed touch never sounds or deletes");
    drops.UpdateSupplies(true);
    Check(snapshots.back().size() == 1 && snapshots.back()[0] == 0, "pending supply has no public marker");
    f.engine.api.pfnTouch(box, p.edict());
    if (respawn) ++p.m_iNumSpawns;
    Until([&] {
        gpGlobals->time += .01f;
        if (box->v.nextthink > 0 && box->v.nextthink <= gpGlobals->time) f.engine.api.pfnThink(box);
        return bool(box->v.flags & FL_KILLME);
    });
    std::cout << "touchToRemovalMs=" << std::chrono::duration<double,std::milli>(Clock::now()-start).count() << '\n';
    f.engine.api.pfnTouch(box, p.edict());
    Until([&] { return drops.CoinBalance(p) == expected + 200; });
    drops.UpdateSupplies(true);
    Counts(f,0);
    Check(pickupCues == int(!respawn), "one sound for the collecting life only");
    Check(p.m_iAccount == cash && f.debits.empty(), "public credit leaves CS money alone");
    Check(notices.size() == 1 && notices.front() == "【补给箱】获得 200 金币\n",
          "a public box produces one confirmed notice");
}
}

namespace csol::persistence {
PluginApiLookup ResolveSteamApprovalLookup() { return Lookup; }
}

int main(int argc, char** argv)
{
    try
    {
        Require(argc == 5 && (std::string_view(argv[1]) == "read" || std::string_view(argv[1]) == "credit"),
                "expected read or credit, test resource root, prior balance and life case");
        Require(fs::current_path().filename() == "cs" && fs::exists("../isolated-coin-test.marker") &&
                fs::is_directory("cstrike") && !fs::equivalent("cstrike",argv[2]), "isolated test server only");
        Run(fs::absolute(argv[2]),std::stoll(argv[3]),std::string_view(argv[1]) == "credit",std::stoi(argv[4]) == 2);
    }
    catch (const std::exception& failure)
    {
        ++sdk_test::failures;
        std::cerr << "FAIL " << failure.what() << '\n';
    }
    ledger::Shutdown();
    std::cout << "supply-credit checks=" << sdk_test::checks << " failures=" << sdk_test::failures << '\n';
    return sdk_test::failures ? 1 : 0;
}
