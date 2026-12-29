// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace guest::cof
{
// A closing animation may follow cancellation, loss of ammunition or a clip
// changed by another skill. Only a round inserted by this reload can complete it.
struct SingleRoundReload
{
    bool inserted{};

    bool Insert(int& clip, int& reserve, int capacity, bool freeReload) noexcept
    {
        if (clip < 0 || clip >= capacity || reserve < 0 || (!reserve && !freeReload)) return false;
        ++clip;
        if (!freeReload) --reserve;
        inserted = true;
        return true;
    }

    bool Finish(bool cancelled) noexcept
    {
        const bool completed = inserted && !cancelled;
        inserted = false;
        return completed;
    }
};
}
