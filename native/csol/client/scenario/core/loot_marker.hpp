// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

struct cl_entity_s;

namespace csol::client
{
void InitializeRoadSupplyMarkers();
void DrawRoadSupplyMarkers(int intermission);
void PrepareScenarioLootMarker();
void SetScenarioLootMarkerTime(float time);
void CollectScenarioLootMarker(int type, const cl_entity_s& entity);
void DrawScenarioLootMarkers(bool resourcesAllowed);
void InvalidateScenarioLootMarkerResources();
void ResetScenarioLootMarkers();
}
