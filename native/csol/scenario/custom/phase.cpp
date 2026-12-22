// SPDX-License-Identifier: GPL-3.0-or-later
#include "phase.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace csol::scenario::custom
{
namespace
{
bool Valid(PhaseConfig config) noexcept
{
    return std::isfinite(config.noonSeconds) && std::isfinite(config.duskSeconds) &&
        config.noonSeconds > 0 && config.duskSeconds > 0;
}
double Duration(Phase phase, PhaseConfig config) noexcept
{
    switch (phase)
    {
    case Phase::Noon: return config.noonSeconds;
    case Phase::Dusk: return config.duskSeconds;
    case Phase::Night: return NightSeconds;
    case Phase::Dawn: return DawnSeconds;
    default: return 0;
    }
}
constexpr Phase Next[]{Phase::Dusk, Phase::Night, Phase::Dawn, Phase::Noon};
}

bool PhaseClock::Begin(RoundKey key, float now, PhaseConfig config) noexcept
{
    if (!key.Valid() || key == key_ || !std::isfinite(now) || !Valid(config)) return false;
    const double end = double(now) + config.noonSeconds;
    if (end <= now || !std::isfinite(float(end))) return false;
    key_ = key; anchor_ = {Phase::Noon, now, end, 0}; config_ = config; ended_ = false;
    return true;
}
std::optional<PhaseClock::Interval> PhaseClock::Locate(RoundKey key, float now) const noexcept
{
    if (!key_.Valid() || key != key_ || !std::isfinite(now) || now < anchor_.start) return {};
    if (ended_ || now < anchor_.end) return anchor_;
    double elapsed = double(now) - anchor_.end;
    const double length = double(config_.noonSeconds) + config_.duskSeconds + NightSeconds + DawnSeconds;
    const double skipped = elapsed >= length ? std::floor(elapsed / length) : 0;
    if (skipped >= 0x1p64) return {};
    const auto count = static_cast<std::uint64_t>(skipped);
    if (count > std::numeric_limits<std::uint64_t>::max() - anchor_.cycle) return {};
    auto cycle = anchor_.cycle + count;
    if (count) elapsed = std::fmod(elapsed, length);
    auto phase = anchor_.phase;
    // At most one cycle remains after skipping all complete cycles.
    for (unsigned step = 0; step != 4; ++step)
    {
        phase = Next[PhaseOrder(phase)];
        if (phase == Phase::Noon)
        {
            if (cycle == std::numeric_limits<std::uint64_t>::max()) return {};
            ++cycle;
        }
        const double duration = Duration(phase, config_);
        if (elapsed < duration)
        {
            const double start = double(now) - elapsed;
            return Interval{phase, start, start + duration, cycle};
        }
        elapsed -= duration;
    }
    return {};
}
std::optional<PhaseView> PhaseClock::Sample(RoundKey key, float now) const noexcept
{
    const auto interval = Locate(key, now);
    if (!interval) return {};
    if (ended_) return PhaseView{Phase::Ended, 0, interval->cycle};
    return PhaseView{interval->phase, float(interval->end - now), interval->cycle};
}
bool PhaseClock::End(RoundKey key) noexcept
{
    if (!key_.Valid() || key != key_) return false;
    ended_ = true; return true;
}
bool PhaseClock::Reconfigure(RoundKey key, float now, PhaseConfig config) noexcept
{
    auto interval = Locate(key, now);
    if (!interval || !Valid(config)) return false;
    if (ended_) return true;
    if (interval->phase == Phase::Noon || interval->phase == Phase::Dusk)
        interval->end = std::max(double(now), interval->start + Duration(interval->phase, config));
    if (!std::isfinite(float(interval->end))) return false;
    anchor_ = *interval;
    config_ = config;
    return true;
}
void PhaseClock::Reset() noexcept { key_ = {}; ended_ = false; }
}
