// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ammo_enchant.hpp"
#include <algorithm>

namespace csol::client
{
struct EnchantEquipment
{
    int active{}, viewmodel{}, weaponmodel{};
    scenario::enchant::Slot slots[2]{};
    scenario::enchant::Hud hud{};
    bool detailed{};
    float chargedFor{};

    const scenario::enchant::Slot& Current() const noexcept
    {
        static constexpr scenario::enchant::Slot empty{};
        return active ? slots[active - 1] : empty;
    }
};

struct EnchantCache
{
    std::array<EnchantEquipment, 33> players{};
    std::array<scenario::enchant::Style, scenario::enchant::Count + 1> styles{};
    std::uint32_t armed{};
    int owner{}, viewmodel{}, weapon{}, tip{};
    float tipRemaining{};
    int feedback{};
    float feedbackRemaining{};
    std::array<int, 3> pending{};
    unsigned queued{};
    bool enabled{}, glint{}, observing{};

    void Notify(int message) noexcept
    {
        namespace w = scenario::enchant;
        const auto important = [](int code) { return code >= w::Promotion && code <= w::Core; };
        if (message == w::Medical || message == w::Blood)
        {
            feedback = message;
            feedbackRemaining = 3;
        }
        if (important(tip))
        {
            if (!important(message)) return;
            if (message == tip) { tipRemaining = 3; return; }
            for (unsigned i = 0; i < queued; ++i)
                if (pending[i] == message) return;
            if (queued < pending.size()) pending[queued++] = message;
            return;
        }
        // A sustained trickle of hits must not keep a notice transparent.
        tipRemaining = message == tip ? std::max(tipRemaining, 2.7f) : 3.f;
        tip = message;
    }

    static bool Player(int player) noexcept { return player >= 1 && player <= 32; }

    void Observe(int local, int mode, int target, float hp, int model, int id) noexcept
    {
        constexpr int inEye = 4;
        const int selected = mode == inEye ? target : !mode ? local : 0;
        owner = hp > 0 && Player(selected) ? selected : 0;
        observing = owner && mode == inEye;
        viewmodel = owner ? model : 0;
        weapon = owner ? id : 0;
    }

    // Only decoded packets reach this point. Reset is also the barrier on a
    // settings change. Preserve the locally decoded camera across that barrier.
    void Apply(const scenario::enchant::Packet& packet) noexcept
    {
        using namespace scenario::enchant;
        if (packet.kind == Kind::Reset)
        {
            enabled = packet.enabled;
            glint = packet.enabled && packet.glint;
            armed = queued = 0;
            tip = feedback = 0;
            tipRemaining = feedbackRemaining = 0;
            players = {};
            for (int i = 1; i <= Count; ++i) styles[i] = DefaultStyle(i);
            return;
        }
        // A private audition is never equipment and has no player slot.
        if (!enabled || packet.kind == Kind::Laser || packet.kind == Kind::Preview) return;
        if (packet.kind == Kind::Style) { styles[packet.id] = packet.style; return; }
        if (packet.kind == Kind::Tip) { Notify(packet.tip); return; }
        auto& current = players[packet.player];
        if (packet.kind == Kind::Hud)
        {
            if (!current.detailed) return;
            if (!current.Current().id)
            {
                // An unenchanted gun in a purifier field carries timing only.
                if (current.viewmodel && !packet.hud.flags && !packet.hud.stacks && !packet.hud.charge &&
                    packet.hud.reloadTime == 1.f && packet.hud.shotTime == .75f)
                    current.hud = packet.hud;
                return;
            }
            if (current.Current().id == 22 && (packet.hud.flags & BeamReady) &&
                !(current.hud.flags & BeamReady)) current.chargedFor = 1;
            current.hud = packet.hud;
            return;
        }
        const bool detailed = packet.kind == Kind::Self;
        if (current.active != packet.active || current.viewmodel != packet.viewmodel ||
            current.weaponmodel != packet.weaponmodel || current.detailed != detailed ||
            (packet.active && current.Current().id != packet.slots[packet.active - 1].id))
        {
            // The throttled HUD snapshot can trail a weapon change. Never let
            // its old effects or speed apply to the newly selected slot.
            current.hud = {};
            current.chargedFor = 0;
        }
        current.detailed = detailed;
        current.active = packet.active;
        current.viewmodel = packet.viewmodel;
        current.weaponmodel = packet.weaponmodel;
        current.slots[0] = packet.slots[0];
        current.slots[1] = packet.slots[1];
        const auto bit = std::uint32_t{1} << (packet.player - 1);
        if (current.Current().id) armed |= bit;
        else armed &= ~bit;
    }

    const EnchantEquipment* Equipped() const noexcept
    {
        if (!enabled || !owner || viewmodel <= 0) return nullptr;
        const auto& entry = players[owner];
        return entry.viewmodel == viewmodel && entry.Current().id ? &entry : nullptr;
    }

    EnchantHudView HudView() const noexcept
    {
        EnchantHudView result{};
        result.previewEnabled = enabled && owner && !observing;
        if (!enabled || !owner) return result;
        result.observing = observing;
        result.tip = tip;
        result.tipRemaining = tipRemaining;
        result.feedback = feedback;
        result.feedbackRemaining = feedbackRemaining;
        if (const auto* active = Equipped())
        {
            result.active = active->active;
            result.slot = active->Current();
            if (active->detailed && (!weapon || active->hud.weapon == weapon))
                result.hud = active->hud;
        }
        return result;
    }

    void Tick(float seconds) noexcept
    {
        tipRemaining = std::max(0.f, tipRemaining - seconds);
        if (!tipRemaining && queued)
        {
            tip = pending[0];
            for (unsigned i = 1; i < queued; ++i) pending[i - 1] = pending[i];
            --queued;
            tipRemaining = 3;
        }
        else if (!tipRemaining) tip = 0;
        feedbackRemaining = std::max(0.f, feedbackRemaining - seconds);
        if (!feedbackRemaining) feedback = 0;
        if (owner)
        {
            auto& time = players[owner].chargedFor;
            time = std::max(0.f, time - seconds * 2.5f);
        }
    }
};
}
