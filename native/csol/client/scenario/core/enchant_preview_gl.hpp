// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../../scenario/custom/action_hud_layout.hpp"
#include "../../../scenario/custom/ammo_enchant.hpp"
#include <iosfwd>

namespace csol::client::preview
{
// Only HUD_Frame prepares the stage, using the active VFS generation.
// The content rectangle excludes the VGUI title and time strip.
bool WarmPreviewGraphics() noexcept;
void ResetPreviewGraphics() noexcept;
bool DrawPreviewGraphics(int id, float seconds, const scenario::enchant::Style& style,
    scenario::custom::ActionHudRect bounds, int width, int height) noexcept;
void PreviewGraphicsDiagnostics(std::ostream& out);
} // namespace csol::client::preview
