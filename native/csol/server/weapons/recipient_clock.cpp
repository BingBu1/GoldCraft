// SPDX-License-Identifier: GPL-3.0-or-later
#include "recipient_clock.h"
// Use the running engine's public API. ReGameDLL's bundled SDK predates
// IGameClient::GetSvTimeBase and cannot supply this vtable.
#include "../../../../external/ReHLDS/rehlds/public/rehlds/osconfig.h"
#include "../../../../external/ReHLDS/rehlds/public/rehlds/archtypes.h"
#include "../../../../external/ReHLDS/rehlds/public/rehlds/maintypes.h"
#include "../../../../external/ReHLDS/rehlds/public/rehlds/common_rehlds.h"
#include "../../../../external/ReHLDS/rehlds/public/rehlds/custom.h"
#include "../../../../external/ReHLDS/rehlds/public/rehlds/rehlds_api.h"

namespace
{
decltype(RehldsFuncs_t::GetHostClient) currentRecipient{};
}

void CSOL_ActivateRecipientClock()
{
#ifdef _WIN32
    auto factory = Sys_GetFactory("swds.dll");
#else
    auto factory = Sys_GetFactory("engine_i486.so");
#endif
    auto* api = factory ? reinterpret_cast<IRehldsApi*>(factory(VREHLDS_HLDS_API_VERSION, nullptr)) : nullptr;
    const auto* funcs = api && api->GetMajorVersion() == REHLDS_API_VERSION_MAJOR &&
        api->GetMinorVersion() >= REHLDS_API_VERSION_MINOR ? api->GetFuncs() : nullptr;
    currentRecipient = funcs ? funcs->GetHostClient : nullptr;
}

void CSOL_DeactivateRecipientClock()
{
    currentRecipient = nullptr;
}

bool CSOL_ReadRecipientCommandEnd(const edict_s* recipient, double& commandEnd)
{
    auto* client = currentRecipient ? currentRecipient() : nullptr;
    if (!client || !recipient || client->GetEdict() != recipient || !client->IsConnected() ||
        !client->IsActive() || !client->IsSpawned() || client->IsProxy() || client->IsFakeClient())
        return false;
    commandEnd = client->GetSvTimeBase();
    return true;
}
