// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "monster_types.hpp"

#include <algorithm>
#include <array>
#include <limits>

namespace csol::scenario
{
// A reservation belongs to a formation, not a particular edict. In particular
// a replacement champion with the same appearance cannot satisfy a warning.
class WaveReservations
{
public:
    enum Group : unsigned char
    {
        None, Thrower, Shadow, Gravity, Tracker, Heavy, Crusher, Mist, Shaman,
        Giant, Reward, Beast, Count
    };
    bool classic{};
    bool survival{};
    bool heavyMother{};
    bool shamanMother{};
    bool throwing{};
    static constexpr std::array<unsigned, 3> ClassicLimits{40, 4, 1};

    Group Kind(const MonsterType& type) const
    {
        if (type.champion || type.priority < 0 || type.priority > 1) return None;
        if (throwing && type.skill == 6) return Thrower;
        switch (type.eventClass)
        {
        case 102: return Thrower;
        case 111: return Shadow;
        case 113: return Gravity;
        case 114: return Tracker;
        case 120: case 122: return heavyMother ? None : Heavy;
        case 121: return Heavy;
        case 123: return Crusher;
        case 131: return Mist;
        case 140: case 143: return shamanMother ? None : Shaman;
        case 141: return Shaman;
        case 150: return Giant;
        case 160: return Reward;
        case 170: return type.id == 2843 && type.skill == 1000 ? Beast : None;
        default: return None;
        }
    }

    // Called only while building the round, before any lease exists.
    void Reserve(Group group, unsigned priority, unsigned count, int last)
    {
        if (group == None || group >= Count || priority > 1 || !count) return;
        auto& entry = groups_[priority][group];
        if (entry.target) return;
        if (classic) count = std::min(count, ClassicLimits[priority] - vacancies_[priority]);
        if (!count) return;
        entry.target = static_cast<unsigned char>(std::min(count, 255u));
        entry.last = last;
        vacancies_[priority] += entry.target;
        expiry_ = std::min(expiry_, last);
    }

    void Advance(float elapsed)
    {
        // Retain the original one-second catch-up window of a single shot.
        if (elapsed <= static_cast<float>(expiry_) + 1.f) return;
        expiry_ = std::numeric_limits<int>::max();
        for (unsigned p = 0; p < groups_.size(); ++p)
            for (auto& entry : groups_[p])
            {
                if (!entry.target) continue;
                if (elapsed > static_cast<float>(entry.last) + 1.f)
                {
                    vacancies_[p] -= entry.Vacant();
                    entry.target = entry.held = 0;
                }
                else expiry_ = std::min(expiry_, entry.last);
            }
    }

    bool Protects(const MonsterType& type) const
    {
        if (!survival) return false;
        if (type.skill == 6 && !type.champion) return true;
        const Group kind = Kind(type);
        return kind != None && (kind == Tracker || kind == Reward || kind == Gravity ||
            kind == Thrower || kind == Giant || kind == Crusher || groups_[type.priority][kind].target);
    }

    unsigned Vacant(unsigned priority) const
    { return priority < vacancies_.size() ? vacancies_[priority] : 0; }

    bool Claims(const MonsterType& type) const
    {
        const auto kind = Kind(type);
        return kind != None && groups_[type.priority][kind].Vacant();
    }

    bool Allows(const MonsterType& type, std::size_t used, std::size_t limit) const
    {
        return used < limit && (limit - used > Vacant(type.priority) || Claims(type));
    }

    // Only the unspent reservations of an actual expanded wave can outlive
    // the surge. A death after it ends never renews this extra allowance.
    void HoldHordeSeats()
    {
        if (!changed_ || !survival) return;
        for (auto& tier : groups_)
            for (auto& entry : tier)
                entry.held = static_cast<unsigned char>(entry.Vacant());
        changed_ = false;
    }

    bool Held(const MonsterType& type) const
    {
        const auto group = Kind(type);
        return group != None && groups_[type.priority][group].held;
    }

    Group Acquire(const MonsterType& type)
    {
        if (!survival) return None;
        const auto group = Kind(type);
        if (group == None) return None;
        auto& entry = groups_[type.priority][group];
        if (!entry.target) return None;
        if (entry.Vacant())
        {
            --vacancies_[type.priority];
            if (entry.held) --entry.held;
            changed_ = true;
        }
        ++entry.active;
        return group;
    }

    void Return(unsigned priority, Group group)
    {
        if (group == None) return;
        auto& entry = groups_[priority][group];
        if (--entry.active < entry.target)
        {
            ++vacancies_[priority];
            changed_ = true;
        }
    }

private:
    struct Formation
    {
        int last{};
        unsigned char target{}, active{}, held{};
        unsigned Vacant() const { return target > active ? target - active : 0; }
    };
    std::array<std::array<Formation, Count>, 2> groups_{};
    std::array<unsigned, 2> vacancies_{};
    int expiry_{std::numeric_limits<int>::max()};
    bool changed_{true};
};
}
