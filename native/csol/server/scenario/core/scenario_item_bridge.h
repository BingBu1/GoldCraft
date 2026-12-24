// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "scenario_consumables_host.h"

class CSOLScenarioEntityAccess;

bool CSOL_RefillRetryAmmo(CBasePlayer&, const std::shared_ptr<const CSOLScenarioEntityAccess>&);

namespace csol::scenario::consumables
{
// Process service, current-map gateway. No map owns an outbox or worker.
Gateway& LiveGateway();
}

namespace csol::scenario::loot
{
consumables::Service* Items();
// Enter through the engine approval boundary only at a main-thread event.
// A gateway read below merely validates the cached handle and lifetime.
unsigned BindItems(CBasePlayer&, std::shared_ptr<const CSOLScenarioEntityAccess>);
std::optional<persistence::Owner> BoundOwner(unsigned slot, CBasePlayer*& player);
bool ItemsOnline();
}
