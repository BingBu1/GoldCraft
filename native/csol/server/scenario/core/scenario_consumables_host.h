// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "scenario_consumables.h"

class CBasePlayer;
class CCSOLScenarioRuntime;

namespace csol::scenario::consumables
{
struct HostSnapshot
{
    Player value;
    std::shared_ptr<CCSOLScenarioRuntime> runtime;
    CBasePlayer* entity{};
};

// Implemented by the process-owned Gate adapter. Read/Owner/Prepare are
// synchronous pure reads: no engine callbacks, entity-index lookups, Spawn,
// message writes, lazy initialization, or gameplay mutation. Closing/replacing
// a map must revoke its runtime before a different snapshot can be published.
class Gateway
{
public:
    virtual ~Gateway() = default;
    virtual bool Read(unsigned slot, HostSnapshot&) const = 0;
    virtual std::optional<persistence::Owner> Owner(unsigned slot) const = 0;
    // Check the exact native Spawn permit/location or continuation phase.
    // Missing capability denies; neither function may fabricate a fallback.
    virtual bool PrepareRevival(const Effect&) const = 0;
    virtual bool PrepareRetry(const Effect&) const = 0;
    // The Gate owns one-player permits and native lifecycle callbacks. It
    // rechecks ownership after every callback, allowing only the deliberate
    // life transition of a successful Spawn. Retry preserves TRG/wave state.
    virtual Applied ApplyRevival(const Effect&) noexcept = 0;
    virtual Applied ApplyRetry(const Effect&) noexcept = 0;
    virtual void StorageNotice(const Stamp&, persistence::Outcome) noexcept = 0;
};

class SdkHost final : public Host
{
public:
    explicit SdkHost(Gateway& gateway) : gateway_(gateway) {}
    bool Read(unsigned slot, Player&) const override;
    bool Prepare(const Effect&) const override;
    Applied Apply(const Effect&) noexcept override;
    void Visibility(const Stamp&, std::uint16_t mask) override;
    void Inventory(const Stamp&, Item, float cooldown, std::int16_t count) override;
    void Countdown(const Stamp&, bool automatic, int seconds) override;
    void RevivalHint(const Stamp&, bool retry) override;
    void RespawnUnavailable(const Stamp&) override;
    void StorageNotice(const Stamp&, persistence::Outcome) override;

private:
    Gateway& gateway_;
    mutable bool busy_{};
};
}
