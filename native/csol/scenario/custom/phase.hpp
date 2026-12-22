// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <optional>

namespace csol::scenario::custom
{
struct RoundKey
{
    std::uint64_t session{}, round{};
    bool Valid() const noexcept { return session && round; }
    bool operator==(const RoundKey&) const = default;
};
// Keep the existing wire values; Dawn is the only new phase.
enum class Phase : std::uint8_t { Noon, Dusk, Night, Ended, Dawn };
inline constexpr float NightSeconds = 270.0f;
inline constexpr float DawnSeconds = 30.0f;
constexpr unsigned PhaseOrder(Phase phase) noexcept
{
    if (phase == Phase::Dawn) return 3;
    if (phase == Phase::Ended) return 4;
    return unsigned(phase);
}
constexpr bool Daytime(Phase phase) noexcept { return phase == Phase::Noon || phase == Phase::Dawn; }
constexpr bool TimedPhase(Phase phase) noexcept { return PhaseOrder(phase) < PhaseOrder(Phase::Ended); }
struct PhaseConfig
{
    float noonSeconds{180.0f}, duskSeconds{120.0f};
    bool operator==(const PhaseConfig&) const = default;
};
struct TimeCycleControls
{
    bool enabled{};
    PhaseConfig duration;
    bool operator==(const TimeCycleControls&) const = default;
};
struct PhaseView { Phase phase; float remaining; std::uint64_t cycle{}; };

// User-defined round clock; it does not reproduce CSOL's original day length.
class PhaseClock
{
public:
    bool Begin(RoundKey key, float now, PhaseConfig config = {}) noexcept;
    bool Reconfigure(RoundKey key, float now, PhaseConfig config) noexcept;
    std::optional<PhaseView> Sample(RoundKey key, float now) const noexcept;
    bool End(RoundKey key) noexcept;
    void Reset() noexcept;
private:
    struct Interval
    {
        Phase phase{Phase::Noon};
        double start{}, end{};
        std::uint64_t cycle{};
    };
    std::optional<Interval> Locate(RoundKey key, float now) const noexcept;
    RoundKey key_{};
    Interval anchor_{};
    PhaseConfig config_{};
    bool ended_{};
};
}
