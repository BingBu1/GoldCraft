// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "../../ammo_enchant_effects.h"
#include "scenario_consumables_host.h"
#include "../../../scenario/core/classic_damage.hpp"
#include "scenario_player_runtime.h"
#include "scenario_runtime.h"
#include <cmath>

namespace csol::scenario::consumables
{
namespace
{
struct Busy
{
    explicit Busy(bool& value) : flag(value) { flag = true; }
    ~Busy() { flag = false; }
    bool& flag;
};

struct Binding
{
    const Gateway& gateway;
    HostSnapshot snapshot;
    std::shared_ptr<CCSOLScenarioSession> session;
    std::shared_ptr<CCSOLScenarioPlayerRuntime> players;
    std::shared_ptr<const CSOLScenarioEntityAccess> access;
    std::shared_ptr<const CSOLScenarioPlayerRuntimeState> state;
    EHANDLE handle;
    std::uint64_t generation{}, round{}, life{};

    bool Current() const
    {
        const auto& runtime = snapshot.runtime;
        if (!runtime || runtime->Closing() || runtime->Generation() != generation ||
            runtime->session != session || runtime->players != players || !session || !players ||
            !access || !access->Allowed() || session->Map().EntityAccess() != access ||
            session->Map().RoundGeneration() != round || !players->Active()) return false;
        const auto owner = gateway.Owner(snapshot.value.stamp.owner.slot);
        if (!owner || *owner != snapshot.value.stamp.owner) return false;
        auto* entity = handle.Get<CBasePlayer>();
        return entity && entity == snapshot.entity && entity->pev &&
            !(entity->pev->flags & (FL_KILLME | FL_DORMANT)) && !entity->has_disconnected &&
            state && players->Find(handle) == state && state->skillLifeSerial == life;
    }

    bool Load(unsigned slot, const Stamp* expected = nullptr)
    {
        if (!slot || slot > MAX_CLIENTS || !gateway.Read(slot, snapshot)) return false;
        const auto& value = snapshot.value;
        const auto& stamp = value.stamp;
        if (stamp.owner.slot != slot || !stamp.owner.account || !stamp.owner.connection ||
            !stamp.owner.life || stamp.owner.userid <= 0 || !stamp.map || !stamp.round ||
            (expected && stamp != *expected) || !value.scenario || !std::isfinite(value.now) ||
            value.now < 0 || !snapshot.runtime || snapshot.runtime->Closing()) return false;
        session = snapshot.runtime->session;
        players = snapshot.runtime->players;
        if (!session || !players || !players->Active() || !snapshot.entity ||
            !snapshot.entity->pev || !snapshot.entity->pev->pContainingEntity) return false;
        access = session->Map().EntityAccess();
        generation = snapshot.runtime->Generation();
        round = session->Map().RoundGeneration();
        if (round != stamp.round) return false;
        handle = EHANDLE(snapshot.entity->pev->pContainingEntity);
        if (handle.Get<CBasePlayer>() != snapshot.entity) return false;
        state = players->Find(handle);
        if (!state) return false;
        life = state->skillLifeSerial;
        return Current();
    }
};

bool RecoveryReady(const Binding& binding, const Effect& effect)
{
    const auto& value = binding.snapshot.value;
    auto* player = binding.handle.Get<CBasePlayer>();
    if (!player || value.classic != binding.session->Difficulty().Classic() ||
        (!value.classic && !binding.snapshot.runtime->recoveryNotice) || value.terminating ||
        !value.useItemsEnabled || player->pev->deadflag != DEAD_NO ||
        !std::isfinite(effect.amount) || effect.amount <= 0) return false;
    const float health = player->pev->health;
    float maximum = player->pev->max_health;
    if (!value.classic && binding.state->profile.weaponEffectsBlocked21F2)
    {
        if (!binding.state->specialRecoveryMaximum) return false;
        maximum = *binding.state->specialRecoveryMaximum;
    }
    if (!std::isfinite(health) || !std::isfinite(maximum) || health <= 0 || maximum <= health ||
        value.health != health || value.maximumHealth != maximum) return false;
    const float expected = RecoveryAmount(value, effect.item);
    return std::isfinite(expected) && effect.amount == expected;
}

bool Ready(const Binding& binding, const Effect& effect, bool* locked = nullptr)
{
    // Gate's Clock owns all free automatic respawn. This SDK adapter only
    // applies inventory effects already claimed by the process service.
    if (effect.automatic || !binding.Current()) return false;
    switch (effect.item)
    {
    case Item::Recovery30:
    case Item::Recovery100:
        // Prepare runs before debit and again on receipt. Apply checks once
        // more after claiming the transaction, before any effect is written.
        if (enchant::fx::HealthLocked(*binding.snapshot.entity))
        {
            if (locked) *locked = true;
            return false;
        }
        return RecoveryReady(binding, effect);
    case Item::Revival:
        return binding.gateway.PrepareRevival(effect) && binding.Current();
    case Item::Retry:
        return effect.retryPhase && effect.retryPhase == binding.snapshot.value.retryPhase &&
            binding.gateway.PrepareRetry(effect) && binding.Current();
    }
    return false;
}

// MP 114C06C0 / 114C091A and 101F6450 / 101F6533. Use the short
// action for both profiles. Service also sends nine-byte inventory updates
// on replay, so a state update alone must never trigger feedback.
void RecoveryFeedback(const Binding& binding, const Effect& effect) noexcept
{
    try
    {
        const auto* vars = binding.snapshot.entity->pev;
        if (vars->deadflag != DEAD_NO || !std::isfinite(vars->health) ||
            vars->health <= binding.snapshot.value.health) return;
        const auto messages = binding.session->Messages();
        messages.SendClassicRecoverySound(binding.handle.Get());
        // Modern client 02A5B139 clears the screen effect for a zero cooldown.
        if ((binding.snapshot.value.classic || effect.cooldown.hudDuration > 0) && binding.Current())
            messages.SendClassicRecovery(binding.handle.Get(), effect.item == Item::Recovery100);
    }
    catch (...) { /* Feedback cannot invalidate a completed health write. */ }
}

template<class Send>
void Message(Gateway& gateway, bool& busy, const Stamp& stamp, Send send)
{
    if (busy) return;
    Busy guard(busy);
    try
    {
        Binding binding{gateway};
        if (!binding.Load(stamp.owner.slot, &stamp)) return;
        const auto messages = binding.session->Messages();
        auto* recipient = binding.handle.Get();
        if (!recipient || !binding.Current()) return;
        // Each existing writer owns its packet/reentry guard and performs no
        // entity-index lookup. Nothing is committed after its engine callbacks.
        send(messages, recipient);
    }
    catch (...) { /* HUD delivery never authorizes another inventory debit. */ }
}
}

bool SdkHost::Read(unsigned slot, Player& value) const
{
    value = {};
    if (busy_) return false;
    Busy guard(busy_);
    try
    {
        Binding binding{gateway_};
        if (!binding.Load(slot)) return false;
        value = binding.snapshot.value;
        return true;
    }
    catch (...) { return false; }
}

bool SdkHost::Prepare(const Effect& effect) const
{
    if (busy_) return false;
    Busy guard(busy_);
    try
    {
        Binding binding{gateway_};
        return binding.Load(effect.stamp.owner.slot, &effect.stamp) && Ready(binding, effect);
    }
    catch (...) { return false; }
}

Applied SdkHost::Apply(const Effect& effect) noexcept
{
    if (busy_) return Applied::Indeterminate;
    Busy guard(busy_);
    try
    {
        Binding binding{gateway_};
        bool locked{};
        if (!binding.Load(effect.stamp.owner.slot, &effect.stamp) || !Ready(binding, effect, &locked))
            return locked ? Applied::Declined : Applied::Indeterminate;
        if (effect.item == Item::Revival) return gateway_.ApplyRevival(effect);
        if (effect.item == Item::Retry) return gateway_.ApplyRetry(effect);
        if (binding.snapshot.value.classic)
        {
            // 101F6360. This is a direct item write, independent of the
            // modern character's healing bonuses and recovery block timer.
            auto* vars = binding.snapshot.entity->pev;
            const bool full = effect.item == Item::Recovery100;
            vars->health = full ? vars->max_health : classic::Recovery30(vars->health, vars->max_health);
            RecoveryFeedback(binding, effect);
            return Applied::Yes;
        }
        CSOLPlayerRecoveryCall call(binding.snapshot.runtime, binding.handle,
            [](const void* context) { return static_cast<const Binding*>(context)->Current(); }, &binding);
        bool applied{};
        ConfigError error;
        const bool completed = binding.players->ApplyRecovery(call, effect.amount, applied, error);
        // Blocked/DAMAGE_NO is a completed original no-op; the item remains
        // spent. Partial writes and interrupted notification stay uncertain.
        if (!completed || call.Cancelled() || !binding.Current() || !call.Current())
            return Applied::Indeterminate;
        if (applied) RecoveryFeedback(binding, effect);
        return Applied::Yes;
    }
    catch (...) { return Applied::Indeterminate; }
}

void SdkHost::Visibility(const Stamp& stamp, std::uint16_t mask)
{
    Message(gateway_, busy_, stamp, [&](const auto& messages, auto* recipient)
    { messages.SendConsumableVisibility(recipient, mask); });
}

void SdkHost::Inventory(const Stamp& stamp, Item item, float cooldown, std::int16_t count)
{
    Message(gateway_, busy_, stamp, [&](const auto& messages, auto* recipient)
    { messages.SendConsumableState(recipient, static_cast<unsigned>(item), cooldown, count); });
}

void SdkHost::Countdown(const Stamp& stamp, bool automatic, int seconds)
{
    Message(gateway_, busy_, stamp, [&](const auto& messages, auto* recipient)
    {
        if (automatic) messages.SendRespawnCountdown(recipient, true, seconds);
        else messages.SendRespawnReloadWait(recipient, seconds);
    });
}

void SdkHost::RevivalHint(const Stamp& stamp, bool retry)
{
    Message(gateway_, busy_, stamp, [&](const auto& messages, auto* recipient)
    { messages.SendRevivalHint(recipient, retry); });
}

void SdkHost::RespawnUnavailable(const Stamp& stamp)
{
    Message(gateway_, busy_, stamp, [](const auto& messages, auto* recipient)
    { messages.SendRespawnUnavailable(recipient); });
}

void SdkHost::StorageNotice(const Stamp& stamp, persistence::Outcome outcome)
{
    if (busy_) return;
    Busy guard(busy_);
    try
    {
        Binding binding{gateway_};
        if (binding.Load(stamp.owner.slot, &stamp)) gateway_.StorageNotice(stamp, outcome);
    }
    catch (...) { /* Notification failure cannot settle or repeat an effect. */ }
}
}
