// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <chrono>
#include <numeric>
#include <random>

namespace csol::scenario::custom
{
// Cosmetic only. Each owner keeps its own order across map changes, without
// drawing from the engine's spawn, music or weapon random streams.
template<unsigned Count>
class TipRotation final
{
    static_assert(Count > 1);
public:
    TipRotation() noexcept
    {
        std::iota(order_.begin(), order_.end(), 0u);
    }

    unsigned Next() noexcept
    {
        if (cursor_ == Count)
        {
            std::shuffle(order_.begin(), order_.end(), random_);
            if (order_.front() == last_) std::swap(order_.front(), order_.back());
            cursor_ = 0;
        }
        last_ = order_[cursor_++];
        return last_;
    }

private:
    std::minstd_rand random_{static_cast<unsigned>(std::chrono::steady_clock::now().time_since_epoch().count())};
    std::array<unsigned, Count> order_{};
    unsigned cursor_{Count}, last_{Count};
};
}
