// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "steam_identity.h"
#include "../scenario/core/scenario_entity_access.h"
#include "../../../include/goldcraft/steam_approval_api.hpp"
#include <limits>

namespace csol::persistence
{
namespace approval = goldcraft::steamapproval;
struct SteamIdentity::State
{
    struct Entry
    {
        EHANDLE handle;
        CBasePlayer* object{}; // compared only after the EHANDLE is current
        int userid{}, spawns{};
        bool dead{}, approved{};
        std::uint64_t life{};
        approval::Identity identity{};
    };
    Identities registry;
    std::array<Entry, 33> entries{};
    std::shared_ptr<const CSOLScenarioEntityAccess> access;
    PluginApiLookup lookup{};
    std::uint64_t serial{}; // Never reset by map retirement or approval loss.
    bool busy{};

    explicit State(PluginApiLookup value) : lookup(value) {}
    bool Active() const { return access && access->Allowed(); }
    std::uint64_t NextLife()
    {
        if (serial == std::numeric_limits<std::uint64_t>::max()) return 0;
        return ++serial;
    }
    void Revoke(unsigned slot)
    {
        auto& entry = entries[slot];
        if (entry.approved)
        {
            registry.Disconnect(slot, entry.identity.userid, entry.identity.connection);
            entry.life = NextLife();
        }
        entry.approved = false;
        entry.identity = {};
    }
    void Forget(unsigned slot) { Revoke(slot); entries[slot] = {}; }
    void Retire()
    {
        access.reset();
        for (unsigned slot = 1; slot < entries.size(); ++slot) Forget(slot);
    }
    bool Matches(unsigned slot) const
    {
        if (!Active() || slot == 0 || slot >= entries.size() || !gpGlobals ||
            slot > static_cast<unsigned>(gpGlobals->maxClients) ||
            !g_engfuncs.pfnPEntityOfEntIndex || !g_engfuncs.pfnGetPlayerUserId) return false;
        const auto& entry = entries[slot];
        auto* edict = entry.handle.Get();
        if (!edict || !entry.object || !entry.userid || !entry.life ||
            edict->pvPrivateData != entry.object || &edict->v != entry.object->pev) return false;
        if (entry.object->has_disconnected || !(edict->v.flags & FL_CLIENT) ||
            edict->v.flags & (FL_FAKECLIENT | FL_PROXY | FL_DORMANT | FL_KILLME)) return false;
        const auto scope = access;
        if (INDEXENT(slot) != edict || !scope->Allowed() || access != scope || entry.handle.Get() != edict) return false;
        const int userid = GETPLAYERUSERID(edict);
        return Active() && access == scope && entry.handle.Get() == edict &&
            edict->pvPrivateData == entry.object && userid == entry.userid;
    }
    bool Bind(CBasePlayer& player)
    {
        if (!Active() || !player.pev || !g_engfuncs.pfnIndexOfEdict || !g_engfuncs.pfnGetPlayerUserId) return false;
        auto* edict = player.edict();
        const EHANDLE handle(edict);
        const auto scope = access;
        const int index = edict ? ENTINDEX(edict) : 0;
        if (index < 1 || index >= static_cast<int>(entries.size())) return false;
        if (access != scope || !Active() || handle.Get() != edict || edict->pvPrivateData != &player) return false;
        auto& entry = entries[index];
        const int userid = GETPLAYERUSERID(edict);
        if (access != scope || !Active() || handle.Get() != edict || edict->pvPrivateData != &player || userid <= 0)
            { Forget(index); return false; }
        if (entry.handle.Get() != edict || entry.object != &player || entry.userid != userid)
        {
            Forget(index);
            entry.handle.Set(edict);
            entry.object = &player;
            entry.userid = userid;
            entry.spawns = player.m_iNumSpawns;
            entry.dead = player.pev->deadflag != DEAD_NO;
            entry.life = NextLife();
        }
        if (!Matches(index)) { Forget(index); return false; }
        SyncLife(index);
        return entry.life != 0;
    }
    void SyncLife(unsigned slot)
    {
        auto& entry = entries[slot];
        const auto* player = entry.object;
        const bool dead = player->pev->deadflag != DEAD_NO;
        if (entry.spawns == player->m_iNumSpawns && entry.dead == dead) return;
        entry.spawns = player->m_iNumSpawns;
        entry.dead = dead;
        entry.life = NextLife();
        if (entry.approved)
        {
            if (!entry.life || !registry.Life(slot, entry.userid, entry.identity.connection, entry.life))
                Revoke(slot);
        }
    }
    std::optional<Owner> Read(unsigned slot)
    {
        if (slot == 0 || slot >= entries.size()) return {};
        if (!Matches(slot)) { Forget(slot); return {}; }
        SyncLife(slot);
        auto& entry = entries[slot];
        const auto scope = access;
        const auto life = entry.life;
        const auto* api = lookup ? static_cast<const approval::Api*>(lookup(approval::ApiName)) : nullptr;
        const auto unchanged = [&]()
        {
            return access == scope && Matches(slot) && entry.life == life &&
                entry.spawns == entry.object->m_iNumSpawns &&
                entry.dead == (entry.object->pev->deadflag != DEAD_NO);
        };
        if (!unchanged() || !api || api->version != approval::ApiVersion || api->size != sizeof(*api) ||
            !api->getApproved || !api->isCurrent) { Revoke(slot); return {}; }
        // Copy the table before calling it; a different registered table next
        // time must be resolved again and cannot retain an old authorization.
        const approval::Api functions = *api;
        approval::Identity identity{};
        if (functions.getApproved(slot, entry.userid, &identity, sizeof(identity)) != 1 ||
            !unchanged() || identity.size != sizeof(identity) || identity.slot != slot ||
            identity.userid != entry.userid || identity.reserved || !identity.connection ||
            !ValidSteamAccount(identity.account) || functions.isCurrent(&identity, sizeof(identity)) != 1 ||
            !unchanged()) { Revoke(slot); return {}; }
        if (entry.approved && entry.identity != identity) Revoke(slot);
        if (!entry.life) return {};
        if (!entry.approved)
        {
            if (!registry.Approve(slot, identity.userid, identity.connection, identity.account, false, false, false) ||
                !registry.Life(slot, identity.userid, identity.connection, entry.life))
            {
                registry.Disconnect(slot, identity.userid, identity.connection);
                return {};
            }
            entry.identity = identity;
            entry.approved = true;
        }
        return registry.Get(slot);
    }
};

SteamIdentity::SteamIdentity(PluginApiLookup lookup) : state_(std::make_unique<State>(lookup)) {}
SteamIdentity::~SteamIdentity() { state_->Retire(); }
bool SteamIdentity::Enter(std::shared_ptr<const CSOLScenarioEntityAccess> access)
{
    state_->Retire();
    if (state_->busy || !access || !access->Allowed()) return false;
    state_->access = std::move(access);
    return true;
}
void SteamIdentity::RetireMap() { state_->Retire(); }
bool SteamIdentity::ClientEntered(CBasePlayer& player)
{
    if (state_->busy) return false;
    struct Busy { bool& value; ~Busy() { value = false; } } guard{state_->busy};
    state_->busy = true;
    return state_->Bind(player);
}
bool SteamIdentity::Spawned(CBasePlayer& player)
{
    return player.pev && player.pev->deadflag == DEAD_NO && ClientEntered(player);
}
bool SteamIdentity::Died(CBasePlayer& player)
{
    return player.pev && player.pev->deadflag != DEAD_NO && ClientEntered(player);
}
void SteamIdentity::Disconnected(unsigned slot, int userid)
{
    if (slot > 0 && slot < state_->entries.size() && state_->entries[slot].userid == userid)
        state_->Forget(slot);
}
void SteamIdentity::ApprovalChanged(unsigned slot) { (void)CurrentOwner(slot); }
std::optional<Owner> SteamIdentity::CurrentOwner(unsigned slot)
{
    if (state_->busy) return {};
    struct Busy { bool& value; ~Busy() { value = false; } } guard{state_->busy};
    state_->busy = true;
    return state_->Read(slot);
}
bool SteamIdentity::Current(const Owner& owner)
{
    const auto current = CurrentOwner(owner.slot);
    return current && *current == owner && state_->registry.Current(owner);
}
Identities& SteamIdentity::Registry() { return state_->registry; }
const Identities& SteamIdentity::Registry() const { return state_->registry; }
}
