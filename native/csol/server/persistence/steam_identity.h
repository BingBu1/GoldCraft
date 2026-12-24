// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "types.hpp"
#include <memory>

class CBasePlayer;
class CSOLScenarioEntityAccess;

namespace csol::persistence
{
// Exact RehldsFuncs_t::GetPluginApi signature. This is an engine registry
// lookup, never a Pawn/plugin forward or a client-provided authentication ID.
using PluginApiLookup = void* (*)(const char*);
PluginApiLookup ResolveSteamApprovalLookup();

// Main-thread, process-lifetime owner. Queries may revoke stale local records
// but never send messages, invoke gameplay virtuals or modify player state.
// Registry() is the same registry consumed by the inventory Service; always
// revalidate Current(owner) before applying an asynchronous gameplay receipt.
class SteamIdentity final
{
public:
    explicit SteamIdentity(PluginApiLookup lookup = ResolveSteamApprovalLookup());
    ~SteamIdentity();
    SteamIdentity(const SteamIdentity&) = delete;
    SteamIdentity& operator=(const SteamIdentity&) = delete;

    bool Enter(std::shared_ptr<const CSOLScenarioEntityAccess> access);
    void RetireMap();
    bool ClientEntered(CBasePlayer& player);
    bool Spawned(CBasePlayer& player); // after the original successful Spawn
    bool Died(CBasePlayer& player); // after original Killed changed deadflag
    void Disconnected(unsigned slot, int userid);
    void ApprovalChanged(unsigned slot); // refresh approval or revoke locally

    std::optional<Owner> CurrentOwner(unsigned slot);
    bool Current(const Owner& owner);
    Identities& Registry();
    const Identities& Registry() const;

private:
    struct State;
    std::unique_ptr<State> state_;
};
}
