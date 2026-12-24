// SPDX-License-Identifier: GPL-3.0-or-later
// Real SDK objects/EHANDLE/engine ABI. Approval callbacks are controlled;
// no Steam network, gameplay virtual or database operation is performed.
#include "precompiled.h"
#include "../../native/csol/server/persistence/steam_identity.h"
#include "../../native/csol/server/scenario/core/scenario_entity_access.h"
#include "../../native/include/goldcraft/steam_approval_api.hpp"
#include <cstdio>
#include <functional>
#include <limits>
#include <stdexcept>

namespace approval = goldcraft::steamapproval;
using namespace csol::persistence;
unsigned checks{};
void Check(bool ok, const char* why) { ++checks; if (!ok) throw std::runtime_error(why); }
constexpr std::uint64_t Account = 76561198000000001ull;
std::function<void()> onLookup, onApproved, onCurrent, onUserid, onIndex;
approval::Identity trusted{sizeof(approval::Identity), 1, 7, 0, Account, 42};
bool available = true, granted = true, current = true;
unsigned queries{};
int Approved(std::uint32_t slot, std::int32_t userid, approval::Identity* out, std::uint32_t size)
{
    ++queries; Check(out && size == sizeof(*out), "real fixed-width approval output contract");
    const auto callback = onApproved; if (callback) callback();
    if (!granted || slot != trusted.slot || userid != trusted.userid) return 0;
    *out = trusted; return 1;
}
int CurrentApproval(const approval::Identity* value, std::uint32_t size)
{
    Check(value && size == sizeof(*value), "real current-identity contract");
    const auto callback = onCurrent; if (callback) callback();
    return current && *value == trusted ? 1 : 0;
}
approval::Api service{approval::ApiVersion, sizeof(approval::Api), Approved, CurrentApproval};
void* Lookup(const char* name)
{
    Check(std::strcmp(name, approval::ApiName) == 0, "exact engine API name");
    const auto callback = onLookup; if (callback) callback();
    return available ? &service : nullptr;
}
struct Engine
{
    inline static Engine* self{};
    globalvars_t globals{};
    edict_t entity{};
    CBasePlayer* player{};
    int userid = 7;
    Engine()
    {
        self = this; globals.maxClients = 32; gpGlobals = &globals; g_engfuncs = {};
        g_engfuncs.pfnPvAllocEntPrivateData = [](edict_t* e, int32 bytes) -> void*
            { return e->pvPrivateData = std::calloc(1, bytes); };
        g_engfuncs.pfnIndexOfEdict = [](const edict_t* e)
            { const auto callback = onIndex; if (callback) callback(); return e == &self->entity ? 1 : 0; };
        g_engfuncs.pfnPEntityOfEntIndex = [](int slot) -> edict_t*
            { const auto callback = onIndex; if (callback) callback(); return slot == 1 ? &self->entity : nullptr; };
        g_engfuncs.pfnGetPlayerUserId = [](edict_t*)
            { const auto callback = onUserid; if (callback) callback(); return self->userid; };
        entity.serialnumber = 1; entity.v.pContainingEntity = &entity;
        player = new(&entity.v) CBasePlayer;
        player->pev = &entity.v; player->m_pEntity = nullptr;
        player->pev->health = 100; player->pev->deadflag = DEAD_NO;
        player->pev->flags = FL_CLIENT; player->m_iNumSpawns = 1;
    }
    ~Engine() { player->~CBasePlayer(); std::free(player); self = nullptr; gpGlobals = nullptr; g_engfuncs = {}; }
};
void ResetApi()
{
    available = granted = current = true;
    service = {approval::ApiVersion, sizeof(service), Approved, CurrentApproval};
    trusted = {sizeof(trusted), 1, 7, 0, Account, 42};
    onLookup = onApproved = onCurrent = onUserid = onIndex = {};
}
void Resolver();
void Lifecycle()
{
    ResetApi(); Engine engine; SteamIdentity identities(Lookup);
    auto scope = std::make_shared<CSOLScenarioEntityAccess>();
    Check(!identities.ClientEntered(*engine.player), "no map authority rejects entry");
    Check(identities.Enter(scope) && identities.ClientEntered(*engine.player), "native client entry binds real SDK handle");
    Check(!identities.Registry().Get(1), "ClientEntered is not authentication");
    const auto first = identities.CurrentOwner(1); Check(first && identities.Current(*first), "approved identity published");
    Check(first->account == Account && first->connection == 42 && first->userid == 7 && first->life != 0, "exact trusted identity and life");
    Check(identities.Spawned(*engine.player) && identities.Current(*first), "duplicate Spawn hook is idempotent");
    engine.entity.v.deadflag = DEAD_DYING;
    Check(identities.Died(*engine.player), "original death transition accepted");
    const auto death = identities.CurrentOwner(1);
    Check(death && death->life > first->life && !identities.Current(*first), "death invalidates alive receipt");
    Check(identities.Died(*engine.player) && identities.Current(*death), "duplicate death hook preserves dead life");
    engine.entity.v.deadflag = DEAD_DEAD;
    Check(identities.Current(*death), "dead animation phases do not invent a new life");
    engine.entity.v.deadflag = DEAD_NO; ++engine.player->m_iNumSpawns;
    const auto revived = identities.CurrentOwner(1);
    Check(revived && revived->life > death->life && !identities.Current(*death), "read detects missed spawn callback and rejects dead receipt");
    Check(identities.Spawned(*engine.player) && identities.Current(*revived), "late explicit Spawn callback is idempotent");
    identities.RetireMap(); Check(!identities.Registry().Get(1) && !identities.Current(*revived), "map retirement removes cached approval");
    Check(identities.Enter(std::make_shared<CSOLScenarioEntityAccess>()) && identities.ClientEntered(*engine.player), "same connection enters new map");
    const auto nextMap = identities.CurrentOwner(1);
    Check(nextMap && nextMap->life > revived->life, "life generation never resets across maps");
    identities.Disconnected(1, 6); Check(identities.Current(*nextMap), "stale disconnect userid cannot clear occupant");
    identities.Disconnected(1, 7); Check(!identities.Registry().Get(1) && !identities.CurrentOwner(1), "exact disconnect clears identity");
}
void RejectionCases()
{
    for (int kind = 0; kind < 16; ++kind)
    {
        ResetApi(); Engine engine; SteamIdentity ids(Lookup); auto scope = std::make_shared<CSOLScenarioEntityAccess>();
        Check(ids.Enter(scope) && ids.ClientEntered(*engine.player), "case enters native client");
        auto owner = ids.CurrentOwner(1); Check(bool(owner), "case starts approved");
        switch (kind)
        {
        case 0: available = false; break;
        case 1: granted = false; break;
        case 2: current = false; break;
        case 3: service.version = 2; break;
        case 4: service.size = 0; break;
        case 5: service.getApproved = nullptr; break;
        case 6: service.isCurrent = nullptr; break;
        case 7: trusted.size = 0; break;
        case 8: trusted.reserved = 1; break;
        case 9: trusted.connection = 0; break;
        case 10: trusted.account = 0; break;
        case 11: engine.entity.v.flags |= FL_FAKECLIENT; break;
        case 12: engine.entity.v.flags |= FL_PROXY; break;
        case 13: engine.player->has_disconnected = true; break;
        case 14: scope->Revoke(); break;
        case 15: ++engine.entity.serialnumber; break;
        }
        Check(!ids.Current(*owner) && !ids.Registry().Get(1), "rejection actively revokes old registry approval");
    }
    ResetApi(); Engine engine; SteamIdentity ids(Lookup);
    Check(ids.Enter(std::make_shared<CSOLScenarioEntityAccess>()) && ids.ClientEntered(*engine.player), "replacement case binds");
    const auto before = ids.CurrentOwner(1);
    ++trusted.connection;
    const auto after = ids.CurrentOwner(1);
    Check(before && after && after->life > before->life && after->connection != before->connection && !ids.Current(*before), "new approval connection invalidates old-life receipt");
    available = false; Check(!ids.CurrentOwner(1), "temporary API failure clears approval");
    available = true; const auto recovered = ids.CurrentOwner(1);
    Check(recovered && recovered->life > after->life && !ids.Current(*after), "same engine identity after failure never resurrects old receipt");
    ++engine.userid; ++trusted.userid; ++trusted.connection;
    Check(!ids.CurrentOwner(1), "slot userid drift rejects until actual entry");
    Check(ids.ClientEntered(*engine.player), "new occupant entry accepted");
    const auto occupant = ids.CurrentOwner(1);
    Check(occupant && occupant->life > recovered->life && !ids.Current(*recovered), "slot reuse cannot inherit previous life");
}
void ReentryCases()
{
    for (int boundary = 0; boundary < 5; ++boundary)
    {
        ResetApi(); Engine engine; SteamIdentity ids(Lookup);
        Check(ids.Enter(std::make_shared<CSOLScenarioEntityAccess>()) && ids.ClientEntered(*engine.player), "reentry setup");
        const auto owner = ids.CurrentOwner(1); Check(bool(owner), "reentry begins approved");
        auto action = [&] { ids.RetireMap(); };
        if (boundary == 0) onLookup = action;
        if (boundary == 1) onApproved = action;
        if (boundary == 2) onCurrent = action;
        if (boundary == 3) onUserid = action;
        if (boundary == 4) onIndex = action;
        Check(!ids.Current(*owner) && !ids.Registry().Get(1), "map retired inside engine boundary fails closed");
        onLookup = onApproved = onCurrent = onUserid = onIndex = {};
    }
    ResetApi(); Engine engine; SteamIdentity ids(Lookup);
    Check(ids.Enter(std::make_shared<CSOLScenarioEntityAccess>()) && ids.ClientEntered(*engine.player), "lifecycle callback setup");
    const auto owner = ids.CurrentOwner(1);
    onCurrent = [&] { engine.entity.v.deadflag = DEAD_DYING; };
    Check(!ids.Current(*owner) && !ids.Registry().Get(1), "death during final approval validation rejects receipt");
    onCurrent = {}; const auto dead = ids.CurrentOwner(1);
    Check(dead && dead->life > owner->life, "next dead snapshot gets new life");
}
int main()
{
    try { Resolver(); Lifecycle(); RejectionCases(); ReentryCases(); }
    catch (const std::exception& error) { std::printf("FAIL after %u: %s\n", checks, error.what()); return 1; }
    std::printf("Steam GameDLL identity checks=%u\n", checks); return 0;
}
