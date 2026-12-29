// SPDX-License-Identifier: GPL-3.0-or-later
#include "native/csol/server/scenario/core/scenario_enchant_claims.hpp"
#include "native/csol/scenario/core/enchant_pickup.hpp"
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace
{
using namespace csol::scenario::enchant::pickup;
unsigned checks{};
void Check(bool success, const char* test)
{
    ++checks;
    if (success) return;
    std::fprintf(stderr, "FAIL %s\n", test);
    std::exit(1);
}

void Registrations()
{
    Claims claims;
    for (int bad : {-1,0,33,100})
    {
        Check(!claims.Begin(bad, 1) && !claims.Claimed(bad, 1), "reject invalid slot");
        claims.Finish(bad, true);
    }
    Check(!claims.Begin(1, 0) && !claims.AnyClaimed(), "reject invalid generation");
    for (int i = 1; i <= 32; ++i)
    {
        Check(claims.Open(i, i), "each player starts unclaimed");
        Check(claims.Begin(i, i) && !claims.Begin(i, i), "reservation blocks recursive pickup");
        Check(!claims.Begin(i, 100+i), "slot cannot hijack an in-flight receipt");
    }
    Check(claims.Pending() == UINT32_MAX && !claims.AnyClaimed(), "all 32 may wait independently");
    for (int i = 1; i <= 32; ++i)
    {
        const bool saved = i % 2;
        claims.Finish(i, saved);
        claims.Finish(i, !saved);
        Check(claims.Claimed(i, i) == saved && claims.Open(i, i) != saved,
            "only initial completion unlocks or consumes");
        if (!saved)
        {
            Check(claims.Begin(i, i), "storage rejection permits retry");
            claims.Finish(i, true);
        }
        Check(!claims.Open(i, i), "a new life with the same registration cannot double claim");
        Check(claims.Open(i, 100+i) && claims.Begin(i, 100+i), "slot reuse by a new registration");
        claims.Finish(i, true);
        Check(claims.Claimed(i, 100+i) && !claims.Claimed(i, i), "previous owner is not retained");
    }
    Check(!claims.Pending() && claims.AnyClaimed(), "all receipts settled");
    Claims next;
    Check(next.Open(1, 101) && !next.AnyClaimed(), "a different entity starts empty");
}

void Balancing()
{
    for (const float p : {0.f,.01f,.7f,1.f,18.37f,33.333f,99.99f,100.f})
        for (int roll = 0; roll < 10000; ++roll)
            Check(PassesRoll(roll, p, 1.f) == (float(roll) < p * 100.f), "unmodified float probability");
    Check(PassesRoll(1199,10,1.2f) && !PassesRoll(1200,10,1.2f), "Lv2 drop chance");
    Check(PassesRoll(1349,10,1.35f) && !PassesRoll(1350,10,1.35f), "Lv3 drop chance");
    Check(PassesRoll(9999,80,1.35f) && !PassesRoll(0,0,1.35f), "100% saturation and zero");
    for (int coins = 1; coins <= 1000; ++coins)
    {
        Check(CoinAmount(coins,1,1150) == coins, "unenhanced currency amount");
        Check(CoinAmount(coins,1.15f,1150) == (coins * 115 + 50) / 100, "Lv3 nearest integer");
    }
    Check(CoinAmount(1000,1.15f,1000) == 1000, "legacy cap");
    Check(CoinAmount(32,std::numeric_limits<float>::quiet_NaN(),1150) == 32, "invalid data");
}

void Visibility()
{
    Check(Visual(true,false,63,231,255) == Kind::Core, "crystal halo");
    Check(Visual(false,true,255,183,37) == Kind::Bounty, "gold bag");
    Check(Visual(false,true,63,231,255) == Kind::None, "ordinary box cannot become a crystal");
    Check(Visual(true,false,255,183,37) == Kind::None, "halo cannot become a bag");
    Check(Visual(false,false,63,231,255) == Kind::None, "invalid model ignored");
    Check(Visual(true,false,63,230,255) == Kind::None, "single-byte mismatch");
    Check(Visual(false,true,255,183,36) == Kind::None, "single-byte mismatch on bag");
    std::array<std::uint64_t,MaxCores> serials{};
    Check(Oldest(serials)==MaxCores, "no eviction candidate");
    serials = {7,2,4,8,6,5};
    for (const auto expected : {1,2,5,4,0,3})
    {
        const auto index = Oldest(serials);
        Check(index == expected, "oldest first with non-contiguous slots");
        serials[index] = 0;
    }
}
}

int main()
{
    Registrations();
    Balancing();
    Visibility();
    std::printf("PASS %u pickup-ledger, visual, pool and balance checks\n", checks);
}
