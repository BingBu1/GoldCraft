// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "config.hpp"

#include <span>

namespace csol::scenario
{
struct TriggerRuleTable;
struct ChaosRouteTable;
class TriggerVolumes;
bool ReadMapTriggerResource(std::span<const std::byte> encoded, TriggerVolumes& output, ConfigError& error);
// Import raw .cso resource bytes from the game filesystem. The caller selects
// encrypted input explicitly; there is no reliable format magic to autodetect.
// Decode a private copy, trim only terminal NUL padding, then validate the CSV.
// Failure preserves both the original bytes and the previously loaded table.
bool ReadWaveResource(std::span<const std::byte> encoded, WaveTable& output, ConfigError& error,
    std::string_view mapName = {});
bool ReadRoundResource(std::span<const std::byte> encoded, RoundTable& output, ConfigError& error);
// Explicit original service mode for MP1138E0C0's physical row/column layout.
// It is not the scenario subtype. Keep the named-column entry above unchanged.
bool ReadPositionalRoundResource(std::span<const std::byte> encoded, int originalServiceMode,
    RoundTable& output, ConfigError& error);
bool ReadTriggerRuleResource(std::span<const std::byte> encoded, TriggerRuleTable& output, ConfigError& error);
bool ReadChaosRouteResource(std::span<const std::byte> encoded, ChaosRouteTable& output, ConfigError& error);
}
