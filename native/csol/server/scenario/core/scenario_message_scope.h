// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace csol::scenario
{
// GoldSrc has one open message on its server thread. The guard must survive
// map replacement from a hook between MessageBegin and MessageEnd. Check it
// before entering a sender, including temporary entities and dynamic sounds.
inline bool g_scenarioMessageOpen{};
struct ScenarioMessageScope final
{
    ScenarioMessageScope() noexcept { g_scenarioMessageOpen = true; }
    ~ScenarioMessageScope() { g_scenarioMessageOpen = false; }
    ScenarioMessageScope(const ScenarioMessageScope&) = delete;
    ScenarioMessageScope& operator=(const ScenarioMessageScope&) = delete;
};
}
