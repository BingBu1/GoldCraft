// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <iosfwd>
#include <utility>
#include "../../../hud_style.hpp"
#include "../../../scenario/core/classic_upgrades.hpp"
namespace csol::client
{
// Keep HP.res at its original physical offset whenever possible.
// Leave the same six-pixel gutter between the panel and the host weapon HUD.
constexpr std::pair<int,int> ClassicPanelOrigin(int width, int height, hud_style::Rect weapon)
{
    constexpr int panelWidth = 204, panelHeight = 85, gap = 6;
    int x = width - panelWidth - gap, y = height - 205;
    if (weapon.width > 0 && weapon.y < y + panelHeight + gap)
    {
        if (weapon.y >= panelHeight + gap)
            y = int(weapon.y) - panelHeight - gap;
        else
            x = int(weapon.x) - panelWidth - gap;
    }
    return {x, y};
}

// CHudFirst, 01A87E8C. A receipt starts the half-second overlay once.
inline int ClassicRecoveryAlpha(float now, float end)
{
    if (!(end > now && now >= 0)) return 0;
    const double elapsed = double(now) - (double(end) - 0.5);
    if (elapsed <= 0) return 0;
    const float remaining = end - now;
    if (elapsed < 0.1) return int(elapsed * 10.0 * 255.0);
    return remaining < 0.1 ? int(double(remaining) * 10.0 * 255.0) : 255;
}

void InitializeScenarioUpgrades();
void ResetScenarioUpgrades();
void ShutdownScenarioUpgrades();
void ScenarioUpgradesFrame();
void ScenarioUpgradesVideoInit();
void DrawScenarioUpgrades(float time,int intermission);
void ScenarioUpgradesDiagnostics(std::ostream&);
std::optional<scenario::classic::Levels> ClassicUpgrades();
int ScenarioHudLevel(); // -1 on servers without scenario upgrade state.
}
