// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <chrono>
#include <utility>

namespace goldcraft::diagnostics {

// Times are milliseconds since the capture started. -1 means the callback
// did not occur between these two HUD redraws. Multiple host invocations
// per redraw are normal when the engine is filtering frames.
struct FrameMarkers {
    double hostBegin{-1}, firstReturn{-1}, lastReturn{-1};
    double hud{-1}, move{-1}, view{-1}, normal{-1}, redraw{-1};
    unsigned calls{}, returns{};
    unsigned waitUs{}, wake{};
    double waitedUs{};
};

class FrameTimeline {
public:
    void begin(double start) noexcept {
        start_ = start;
        markers_ = {};
        active_ = true;
    }
    void stop() noexcept { active_ = false; }
    bool active() const noexcept { return active_; }
    FrameMarkers take() noexcept { return std::exchange(markers_, {}); }

    void enter(double now) noexcept {
        if (!active_) return;
        ++markers_.calls;
        markers_.hostBegin = elapsed(now);
    }
    void leave(double now) noexcept {
        if (!active_) return;
        markers_.lastReturn = elapsed(now);
        if (++markers_.returns == 1) markers_.firstReturn = markers_.lastReturn;
    }
    void mark(double FrameMarkers::*marker, double now) noexcept {
        if (active_ && markers_.*marker < 0) markers_.*marker = elapsed(now);
    }
    void wait(unsigned us, double actual, unsigned reason) noexcept {
        if (!active_) return;
        markers_.waitUs = us;
        markers_.waitedUs = actual;
        markers_.wake = reason;
    }
    static double seconds() noexcept {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
private:
    double elapsed(double now) const noexcept { return (now - start_) * 1000; }
    double start_{};
    FrameMarkers markers_{};
    bool active_{};
};

// Accessed only on the game thread. No scope guard crosses Host_Error.
inline FrameTimeline frame_timeline;

} // namespace goldcraft::diagnostics
