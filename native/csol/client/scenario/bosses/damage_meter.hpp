// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../../../scenario/bosses/damage_meter.hpp"
#include <iosfwd>

namespace vgui { class ISurface; }

namespace csol::client::meter
{
damage_meter::Result Receive(std::span<const std::byte> data);
void Reset();
bool Active();
void Prepare(vgui::ISurface& surface, unsigned long chatFont);
void Paint(vgui::ISurface& surface, int width);
void Release(vgui::ISurface* surface, bool shutdown = false);
void Diagnostics(std::ostream&);
}
