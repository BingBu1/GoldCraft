// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <memory>
#include <optional>

class CBasePlayer;
class CSOLScenarioEntityAccess;

namespace csol::scenario::loot
{
enum class PickupState { Saving, Saved, Failed };

struct PickupReceipt
{
    PickupState state{PickupState::Saving};
};

bool Persistent();
void Initialize();
void Shutdown();
void Poll();
void NotifyCredit(CBasePlayer& player, int amount);
std::optional<std::int64_t> ReadBalance(CBasePlayer& player,
    std::shared_ptr<const CSOLScenarioEntityAccess> access);
std::shared_ptr<const PickupReceipt> Credit(CBasePlayer& player,
    std::shared_ptr<const CSOLScenarioEntityAccess> access, int amount);
}
