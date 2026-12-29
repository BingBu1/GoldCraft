// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../core/human_kick.hpp"
#include <cmath>
#include <utility>

namespace csol::scenario::enchant
{
// Emergency kicks admit another action as soon as the existing sequence ends.
// One kill shortens the current sequence or the next successful kick. Further
// grants refresh a single pending use and never multiply the playback rate.
class KickRecovery final
{
public:
    bool Grant(float now, float seconds, float duration) noexcept
    {
        if (!std::isfinite(now) || !std::isfinite(seconds) || seconds <= 0 || seconds > .5f ||
            !std::isfinite(duration) || duration <= 0 || !std::isfinite(now + duration)) return false;
        seconds_ = seconds;
        until_ = now + duration;
        return true;
    }
    bool Pending() const noexcept { return seconds_ > 0; }
    bool Applied() const noexcept { return playback_ > 0; }
    void Apply(float now, bool active, float& playback) noexcept
    {
        if (!Pending() || Applied()) return;
        const float seconds = std::exchange(seconds_, 0.f);
        if (!active || !(now < until_) || playback != 1.f) return;
        // The full 256-frame animation is shorter by the configured seconds.
        // Mid-kick grants speed up only its unplayed portion, without jumping
        // frames, skipping the impact, or touching any weapon timers.
        constexpr float length = 256.f / human_kick::PlayerFrameRate;
        playback = playback_ = length / (length - seconds);
    }
    void Finish(float& playback) noexcept
    {
        if (Applied() && playback == playback_) playback = 1.f;
        playback_ = 0;
    }
    void Cancel(float& playback) noexcept
    {
        Finish(playback);
        seconds_ = until_ = 0;
    }
private:
    float seconds_{}, until_{}, playback_{};
};
}
