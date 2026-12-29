// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <optional>

class CBasePlayer;

namespace csol::scenario::loot
{
// Main-thread entry points. Only a server-owned, single-use token crosses
// this boundary. The owner, slot and authenticated account come from the SDK.
struct ScenarioCoinWallet
{
    struct Intent
    {
        std::uint64_t mapGeneration{}, roundGeneration{}, token{};
        int price{};
    };
    enum class Result { Pending, Applied, Insufficient, Unavailable, Stale, Busy, StorageFailure, DebitNotInstalled };
    using Grant = bool(*)(CBasePlayer&, const Intent&);
    using Done = void(*)(int slot, int userid, const Intent&, Result);

    // Grant must revalidate the exact intent/quote, then atomically commit
    // game state. Return false for a refund, without granting any benefits.
    // Only Pending invokes Done later. Callers must guard both the userid
    // and token in Done, which can refer to a player who has since left.
    static Result Purchase(CBasePlayer&, Intent, Grant, Done);
    static bool Pending(CBasePlayer&);
    static std::optional<std::int64_t> Balance(CBasePlayer&);
};
}
