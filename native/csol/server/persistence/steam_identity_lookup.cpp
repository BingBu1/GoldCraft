// SPDX-License-Identifier: GPL-3.0-or-later
// Like scenario_playerclip_models.cpp, keep the engine SDK separate from
// ReGameDLL precompiled.h: the two trees define different model/BSP types.
#include "../../../../external/ReHLDS/rehlds/public/rehlds/osconfig.h"
#include "../../../../external/ReHLDS/rehlds/public/rehlds/archtypes.h"
#include "../../../../external/ReHLDS/rehlds/public/rehlds/maintypes.h"
#include "../../../../external/ReHLDS/rehlds/public/rehlds/common_rehlds.h"
#include "../../../../external/ReHLDS/rehlds/public/rehlds/custom.h"
#include "../../../../external/ReHLDS/rehlds/public/rehlds/rehlds_api.h"
#include "steam_identity.h"
#include <type_traits>

namespace csol::persistence
{
static_assert(std::is_same_v<PluginApiLookup, decltype(RehldsFuncs_t::GetPluginApi)>);

// Kept separate so the actual SDK vtable/version contract can be exercised
// without loading a game module in the controlled test.
PluginApiLookup SteamApprovalLookupFromEngine(IRehldsApi* api)
{
    if (!api || api->GetMajorVersion() != REHLDS_API_VERSION_MAJOR ||
        api->GetMinorVersion() < REHLDS_API_VERSION_MINOR) return nullptr;
    const auto* functions = api->GetFuncs();
    return functions ? functions->GetPluginApi : nullptr;
}

PluginApiLookup ResolveSteamApprovalLookup()
{
#ifdef _WIN32
    const auto module = GetModuleHandleA("swds.dll");
    const auto factory = module ? reinterpret_cast<CreateInterfaceFn>(GetProcAddress(module, "CreateInterface")) : nullptr;
#else
    const auto module = dlopen("engine_i486.so", RTLD_NOW | RTLD_NOLOAD);
    const auto factory = module ? reinterpret_cast<CreateInterfaceFn>(dlsym(module, "CreateInterface")) : nullptr;
#endif
    auto* api = factory ? reinterpret_cast<IRehldsApi*>(factory(VREHLDS_HLDS_API_VERSION, nullptr)) : nullptr;
    const auto lookup = SteamApprovalLookupFromEngine(api);
#ifndef _WIN32
    if (module) dlclose(module);
#endif
    return lookup;
}
}
