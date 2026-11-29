// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
struct model_s;
// The implementation is compiled independently of ReGameDLL's older CSSDK
// ReHLDS headers. Call only while the owning map's entity access is current.
model_s* CSOL_ScenarioBrushModel(int modelIndex);

class IRehldsServerData;
struct hull_s;
struct edict_s;
struct CSOLBrushScene
{
    const hull_s* world{};
    const edict_s* entities{};
    int count{};
};
IRehldsServerData* CSOL_ScenarioCollisionSource();
CSOLBrushScene CSOL_ScenarioBrushScene(IRehldsServerData& data);
const hull_s* CSOL_ScenarioSolidHull(IRehldsServerData& data, int modelIndex);
