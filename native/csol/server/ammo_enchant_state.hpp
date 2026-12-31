// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../scenario/custom/ammo_enchant.hpp"
#include "custom/enchant_menu.h"
#include <array>
#include <algorithm>
#include <cmath>
#include <limits>

namespace csol::scenario::enchant
{
struct PendingRollSession
{
    int packId{};
    std::array<int,3> candidates{};
    int rerollCount{};
    bool valid{};
    bool Contains(int id) const
    {
        return valid && (candidates[0] == id || candidates[1] == id || candidates[2] == id);
    }
};
struct Progress
{
    int id{}, level{}, branch{}, xp{};
    PendingRollSession roll;
    bool awakening{};
};
// The only state carried into the next chapter. It contains no player
// identity, payment intent, pointer, cooldown or combat effect.
struct Carry
{
    Progress hands[2]{};
    int tickets{};
};

Carry Capture(CBasePlayer& player);
void Restore(CBasePlayer& player, const Carry& state);

using Action = MenuOrder::Action;
constexpr bool ValidHand(int hand) { return hand == 1 || hand == 2; }
constexpr bool ValidPack(int pack) { return pack >= 1 && pack <= 3; }
constexpr bool ValidBranch(int branch) { return branch == 1 || branch == 2; }

template<class Rules> bool Available(const Rules& rules, int id)
{
    return ValidId(id) && rules.entries[id].enabled;
}
template<class Rules> int PoolSize(const Rules& rules, int pack)
{
    int count = 0;
    for (int id = 1; id <= Count; ++id)
        if (rules.entries[id].enabled && rules.entries[id].pack == pack) ++count;
    return count;
}
template<class Rules> int Required(const Rules& rules, int level)
{
    return level >= 1 && level <= 3 ? rules.xp[level - 1] : 0;
}
template<class Rules> int Quote(const Rules& rules, const Progress& slot)
{
    const int need = Required(rules, slot.level);
    if (!need || slot.awakening || !Available(rules, slot.id)) return 0;
    const int full = rules.upgrade[slot.level - 1];
    const int saved = int(double(full) * rules.discount * std::clamp(slot.xp, 0, need) / need);
    return (std::max)(1, full - saved);
}
template<class Rules> bool Award(const Rules& rules, Progress& slot, int xp)
{
    if (xp <= 0 || !Available(rules, slot.id) || slot.level < 1 || slot.level >= 4 || slot.awakening) return false;
    const int old = slot.xp, level = slot.level;
    // The third bar funds a discount. MAX always requires an explicit branch.
    std::int64_t credit = static_cast<std::int64_t>(old) + xp;
    while (slot.level < 3 && credit >= Required(rules, slot.level))
    {
        credit -= Required(rules, slot.level);
        ++slot.level;
    }
    const int limit = Required(rules, slot.level);
    slot.xp = credit > limit ? limit : int(credit);
    return old != slot.xp || level != slot.level;
}

template<class Rules> bool CanApply(const Rules& rules, const Carry& state, const MenuOrder& order)
{
    if (!rules.enabled || !ValidHand(order.hand) || order.price < 0) return false;
    const auto& slot = state.hands[order.hand-1];
    const auto& roll = slot.roll;
    const auto priceMatches = [&](int price) {
        return order.ticket ? state.tickets > 0 && order.price == 0 : price > 0 && order.price == price;
    };
    switch (order.action)
    {
        case Action::Roll:
            return !roll.valid && ValidPack(order.value) && PoolSize(rules, order.value) >= 3 &&
                priceMatches(rules.prices[order.value-1]);
        case Action::Reroll:
            return roll.valid && order.value == 0 && ValidPack(roll.packId) && !order.ticket &&
                roll.rerollCount < (std::numeric_limits<int>::max)() &&
                PoolSize(rules, roll.packId) > 3 && priceMatches(rules.reroll);
        case Action::Select:
            return order.price == 0 && !order.ticket && roll.Contains(order.value) &&
                Available(rules, order.value) && rules.entries[order.value].pack == roll.packId;
        case Action::Upgrade:
            return Available(rules, slot.id) && order.value == 0 && !slot.awakening &&
                (slot.level == 1 || slot.level == 2) && priceMatches(Quote(rules, slot));
        case Action::Awaken:
            if (!Available(rules, slot.id) || !ValidBranch(order.value) || slot.branch) return false;
            if (slot.awakening) return slot.level >= 3 && !order.ticket && order.price == 0;
            return slot.level == 3 && priceMatches(Quote(rules, slot));
        default: return false;
    }
}

// Uniform sampling without replacement. First exhaust all unseen entries,
// then sample the smallest possible number of candidates from the old hand.
template<class Rules, class Pick>
PendingRollSession Draw(const Rules& rules, int pack, const PendingRollSession& old, Pick&& pick)
{
    std::array<int,Count> ids{};
    int fresh = 0, repeat = 0;
    for (int id = 1; id <= Count; ++id)
    {
        if (!Available(rules, id) || rules.entries[id].pack != pack) continue;
        if (old.Contains(id)) ids[Count-1-repeat++] = id;
        else ids[fresh++] = id;
    }
    if (fresh + repeat < 3 || (old.valid && old.rerollCount == (std::numeric_limits<int>::max)())) return {};
    PendingRollSession next{pack, {}, old.valid ? old.rerollCount + 1 : 0, true};
    for (auto& id : next.candidates)
    {
        if (fresh)
        {
            const int index = pick(fresh);
            id = ids[index];
            ids[index] = ids[--fresh];
        }
        else
        {
            const int index = Count - 1 - pick(repeat);
            id = ids[index];
            ids[index] = ids[Count - repeat--];
        }
    }
    return next;
}
template<class Rules, class Pick>
bool Apply(const Rules& rules, Carry& state, const MenuOrder& order, Pick&& pick)
{
    if (!CanApply(rules, state, order)) return false;
    auto& slot = state.hands[order.hand-1];
    switch (order.action)
    {
        case Action::Roll:
        case Action::Reroll:
        {
            const int pack = order.action == Action::Roll ? order.value : slot.roll.packId;
            const auto next = Draw(rules, pack, slot.roll, pick);
            if (!next.valid) return false;
            slot.roll = next;
            break;
        }
        case Action::Select:
        {
            if (!rules.inherit || !slot.level) slot = {order.value, 1};
            else if (slot.id != order.value)
            {
                slot.id = order.value;
                slot.branch = 0;
                slot.awakening = slot.awakening || slot.level == 4;
            }
            slot.roll = {};
            break;
        }
        case Action::Upgrade:
            ++slot.level; slot.xp = 0;
            break;
        case Action::Awaken:
            slot.level = 4; slot.branch = order.value; slot.xp = 0; slot.awakening = false;
            break;
        default: return false;
    }
    if (order.ticket) --state.tickets;
    return true;
}
// Returns 1/2 for a dedicated free awakening, 0 for a ticket, -1 if
// capacity is exhausted. A full player can spend a ticket and return.
template<class Rules> int RedeemCore(const Rules& rules, Carry& state, int active)
{
    if (!rules.enabled) return -1;
    const int preferred = active == 2 ? 2 : 1;
    for (int hand : {preferred, 3 - preferred})
    {
        auto& slot = state.hands[hand - 1];
        if (!Available(rules, slot.id) || slot.level != 3 || slot.awakening || slot.branch) continue;
        slot.awakening = true;
        return hand;
    }
    if (state.tickets >= 2) return -1;
    ++state.tickets;
    return 0;
}
// Prefer the held hand, then the other purchased hand. A player with no
// enchant receives a starter element and still chooses the actual branch.
template<class Rules> int BloodReward(const Rules& rules, Carry& state, int active)
{
    if (!rules.enabled) return -1;
    const int first = active == 2 ? 2 : 1;
    for (int hand : {first, 3 - first})
    {
        auto& item = state.hands[hand - 1];
        if (!Available(rules, item.id) || item.awakening || item.branch || item.level >= 4) continue;
        item.level = 3;
        item.xp = 0;
        item.awakening = true;
        return hand;
    }
    for (int hand : {first, 3 - first})
    {
        auto& item = state.hands[hand - 1];
        if (item.id) continue;
        for (int id = 1; id <= Count; ++id)
        {
            if (!Available(rules, id)) continue;
            item.id = id;
            item.level = 3;
            item.awakening = true;
            return hand;
        }
    }
    return RedeemCore(rules, state, active);
}
}
