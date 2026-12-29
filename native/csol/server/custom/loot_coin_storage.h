// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <memory>
#include <optional>

class CBasePlayer;
class CSOLScenarioEntityAccess;

namespace csol::scenario::loot
{
// Exactly four of forty equiprobable integer outcomes. Zero is a plain
// coin credit, including every public supply. Only personal boxes roll.
constexpr unsigned BonusForTicket(int ticket)
{
    return ticket >= 1 && ticket <= 4 ? static_cast<unsigned>(ticket) : 0;
}

// 1000 base coins plus the configured point-gold bonus (at most 15%).
inline constexpr int MaxPickupCoins = 1150;

enum class PickupSource { Personal, RoadSupply };
enum class PickupState { Saving, Saved, Failed };

struct PickupReceipt
{
    PickupState state{PickupState::Saving};
    PickupSource source{PickupSource::Personal};
};

bool Persistent();
void Initialize();
void Shutdown();
void Poll();
void NotifyCredit(CBasePlayer& player, int amount, PickupSource source);
std::optional<std::int64_t> ReadBalance(CBasePlayer& player,
    std::shared_ptr<const CSOLScenarioEntityAccess> access);
std::shared_ptr<const PickupReceipt> Credit(CBasePlayer& player,
    std::shared_ptr<const CSOLScenarioEntityAccess> access, int amount, PickupSource source, unsigned bonus = 0);
}
