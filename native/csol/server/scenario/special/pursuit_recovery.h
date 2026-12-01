// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "vector.h"

namespace csol::special
{
// Per-life history. Only the movement owner records actual, supported foot positions.
class PursuitRecovery
{
public:
    enum class Action { Chase, Sidestep, Backtrack, Relocate };

    void Placed(const Vector& feet)
    {
        last_ = previous_ = feet;
        Resume();
    }

    void Resume() { blockedSince_ = -1; }

    void Walked(const Vector& feet)
    {
        if (blockedSince_ >= 0 && (feet - obstruction_).LengthSquared() >= 48 * 48) Resume();
        if ((feet - last_).LengthSquared() < 64 * 64) return;
        previous_ = last_;
        last_ = feet;
    }

    void Blocked(const Vector& feet, float now)
    {
        if (blockedSince_ >= 0) return;
        obstruction_ = feet;
        anchor_ = (feet - last_).LengthSquared() >= 24 * 24 ? last_ : previous_;
        blockedSince_ = now;
        nextSide_ = now;
        nextSite_ = now + 18;
    }

    Action Next(const Vector& feet, float now)
    {
        if (blockedSince_ < 0) return Action::Chase;
        const float elapsed = now - blockedSince_;
        if (elapsed < 2 && now >= nextSide_)
        {
            nextSide_ = now + .45f;
            return Action::Sidestep;
        }
        if (elapsed >= 6 && elapsed < 10 && (feet - anchor_).LengthSquared() > 18 * 18)
            return Action::Backtrack;
        if (now >= nextSite_)
        {
            nextSite_ = now + 5;
            return Action::Relocate;
        }
        return Action::Chase;
    }

    const Vector& Anchor() const { return anchor_; }
    bool Active() const { return blockedSince_ >= 0; }

private:
    Vector last_{}, previous_{}, obstruction_{}, anchor_{};
    float blockedSince_{-1}, nextSide_{}, nextSite_{};
};
}
