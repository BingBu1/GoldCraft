// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../../../scenario/custom/monster_buff.hpp"
#include <algorithm>
#include <cstddef>
#include <vector>

namespace csol::special
{
class Scp682Regeneration
{
public:
    void Reset(float now)
    {
        // Two seconds of distinct hit times at the default 100 Hz and room to compact.
        hits_.reserve(512);
        ClearHits();
        sampledAt_ = lastDamageAt_ = now;
        suppressedUntil_ = now;
        fastCuePending_ = false;
        regeneration_.Reset(now);
    }

    // Returns true once per injury when the fast portion actually restores health.
    bool Advance(float now, float& health, float maximum)
    {
        // Suppression expires 2.5 s after a hit. Combat recovery expires 4 s after
        // the most recent hit, so the two boundaries always occur in this order.
        auto healTo = [&](float end, float factor)
        {
            if (end <= sampledAt_) return;
            scenario::custom::MonsterPhaseBuff buff;
            buff.regenerationPerSecond = maximum * .02f * factor;
            regeneration_.Tick(end, buff, true, health, maximum);
            sampledAt_ = end;
        };
        healTo(std::min(now, suppressedUntil_), .5f);
        healTo(std::min(now, lastDamageAt_ + 4.f), 1.f);
        const float beforeFast = health;
        healTo(now, 2.5f);
        const bool started = fastCuePending_ && health > beforeFast;
        if (started || health <= 0 || health >= maximum) fastCuePending_ = false;
        return started;
    }

    void Pause(float until)
    {
        // Skip only the disabled interval. Never catch up the missing heal on wake.
        sampledAt_ = std::max(sampledAt_,until);
        regeneration_.Reset(sampledAt_);
    }

    void RecordDamage(float now, float dealt, float maximum)
    {
        // Callbacks from different players can carry slightly different game times.
        // Keep committed hits ordered and never backdate a change of healing rate.
        now = std::max({now, sampledAt_, lastDamageAt_});
        lastDamageAt_ = now;
        fastCuePending_ = true;
        while (first_ < hits_.size() && now - hits_[first_].time >= 2.f)
            total_ -= hits_[first_++].damage;

        if (first_ == hits_.size()) ClearHits();
        else if (first_ >= hits_.size() - first_)
        {
            hits_.erase(hits_.begin(), hits_.begin() + first_);
            first_ = 0;
        }

        total_ += dealt;
        if (total_ >= maximum * .10f)
        {
            suppressedUntil_ = now + 2.5f;
            ClearHits();
            return;
        }
        if (!hits_.empty() && hits_.back().time == now) hits_.back().damage += dealt;
        else hits_.push_back({now, dealt});
    }

private:
    struct Hit { float time; double damage; };

    void ClearHits()
    {
        hits_.clear();
        first_ = 0;
        total_ = 0;
    }

    scenario::custom::MonsterPhaseRegeneration regeneration_;
    std::vector<Hit> hits_;
    std::size_t first_{};
    double total_{};
    bool fastCuePending_{};
    float sampledAt_{}, lastDamageAt_{}, suppressedUntil_{};
};
}
