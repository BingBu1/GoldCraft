// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace csol::persistence {
// Append only. Array position is the field revision. The first entry is the
// R13f grant guard. New entries describe nullable, default-free mp_ columns.
inline constexpr char ScenarioFields[] = "{account.scenario_started.bool}";
// scenario_fields acquires the transaction lock before reading the ledger.
// An earlier scenario_ledger() call would hold a schema_version read lock
// while waiting for a peer that needs to add the registry to that table.
inline constexpr char VerifyFields[] =
    "SELECT CASE WHEN goldcraft_inventory.scenario_fields($1::uuid,$2::text[],$3::boolean)=$1::uuid "
    "THEN goldcraft_inventory.scenario_ledger()=$1::uuid ELSE false END";
}
