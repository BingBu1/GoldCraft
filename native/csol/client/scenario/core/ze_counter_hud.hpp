// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
namespace csol::client
{
// CSO CZBECounterUI (ze_counter countdown). See scenario/core/ze_counter.hpp.
void InitializeZeCounterHud();
// HUD_Redraw: prepares resources/layout outside the paint callback.
void PrepareZeCounterHud(int intermission);
void ResetZeCounterHud();
void InvalidateZeCounterResources();
void ShutdownZeCounterHud();
}
