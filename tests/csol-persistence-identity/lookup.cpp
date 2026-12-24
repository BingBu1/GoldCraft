// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../external/ReHLDS/rehlds/public/rehlds/osconfig.h"
#include "../../external/ReHLDS/rehlds/public/rehlds/archtypes.h"
#include "../../external/ReHLDS/rehlds/public/rehlds/maintypes.h"
#include "../../external/ReHLDS/rehlds/public/rehlds/common_rehlds.h"
#include "../../external/ReHLDS/rehlds/public/rehlds/custom.h"
#include "../../external/ReHLDS/rehlds/public/rehlds/rehlds_api.h"
#include "../../native/csol/server/persistence/steam_identity.h"

void Check(bool, const char*);
void* Lookup(const char*);
namespace csol::persistence { PluginApiLookup SteamApprovalLookupFromEngine(IRehldsApi*); }
struct Api final : IRehldsApi
{
    int major = REHLDS_API_VERSION_MAJOR, minor = REHLDS_API_VERSION_MINOR;
    RehldsFuncs_t functions{};
    bool funcs = true;
    int GetMajorVersion() override { return major; }
    int GetMinorVersion() override { return minor; }
    const RehldsFuncs_t* GetFuncs() override { return funcs ? &functions : nullptr; }
    IRehldsHookchains* GetHookchains() override { std::abort(); }
    IRehldsServerStatic* GetServerStatic() override { std::abort(); }
    IRehldsServerData* GetServerData() override { std::abort(); }
    IRehldsFlightRecorder* GetFlightRecorder() override { std::abort(); }
    IMessageManager* GetMessageManager() override { std::abort(); }
};
void Resolver()
{
    using namespace csol::persistence;
    Api api; api.functions.GetPluginApi = Lookup;
    Check(SteamApprovalLookupFromEngine(&api) == Lookup, "matching actual engine SDK vtable resolves lookup");
    Check(!SteamApprovalLookupFromEngine(nullptr), "missing engine interface fails closed");
    api.major++; Check(!SteamApprovalLookupFromEngine(&api), "wrong engine major rejected"); api.major--;
    api.minor--; Check(!SteamApprovalLookupFromEngine(&api), "older engine minor rejected"); api.minor++;
    api.funcs = false; Check(!SteamApprovalLookupFromEngine(&api), "missing engine function table rejected"); api.funcs = true;
    api.functions.GetPluginApi = nullptr; Check(!SteamApprovalLookupFromEngine(&api), "missing engine registry lookup rejected");
    Check(!ResolveSteamApprovalLookup(), "standalone process without swds cannot authorize users");
}
