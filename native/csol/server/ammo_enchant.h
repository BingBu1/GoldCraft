// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

class CBasePlayer;
class CCSOLScenarioRuntime;
struct edict_s;
struct entity_state_s;

namespace csol::scenario::enchant
{
// Server thread only. No wallet or configuration access on the disabled path.
bool Enabled() noexcept;
void LinkMessage();
void Precache();
void Shutdown();
void Activate(CCSOLScenarioRuntime& runtime);
void Wave(CCSOLScenarioRuntime& runtime, bool replay);
void Close(CCSOLScenarioRuntime& runtime);
void Frame(CCSOLScenarioRuntime& runtime);
void Join(CBasePlayer& player);
void Leave(CBasePlayer& player);
void Death(CBasePlayer& player);
void RefreshCapability(CBasePlayer& player);
void PackEntity(const edict_s& ent, entity_state_s& state);
}
