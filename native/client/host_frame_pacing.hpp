// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <windows.h>
#include <algorithm>
#include <cstdint>

namespace goldcraft::frame_pacing {

// The engine remains responsible for filtering frames. Only lend time back
// after an active move, view and redraw, followed by repeated idle returns.
class Schedule {
public:
    static constexpr unsigned idleReturns = 16;
    static constexpr unsigned maxWaitUs = 3000;

    void join(std::uint64_t generation) noexcept {
        *this = {};
        generation_ = generation;
    }
    void reset() noexcept { join(generation_); }
    bool joined() const noexcept { return generation_ != 0; }

    void move(double now, bool active) noexcept {
        remaining_ = 0;
        viewed_ = false;
        start_ = active ? now : 0;
    }
    void view(bool running) noexcept { viewed_ = running && start_ > 0; }

    void redraw(std::uint64_t generation, bool enabled, float cap, float vsync) noexcept {
        if (!generation_ || generation != generation_) return join(0);
        if (!enabled || !viewed_ || vsync != 0 || !(cap >= 60 && cap <= 240))
            return reset();
        viewed_ = false;
        const double period = 1'000'000.0 / cap;
        const double interval = (start_ - previous_) * 1'000'000;
        // Never impose a rate if the observed cadence is faster than the cap.
        // Require fresh evidence after a gap, mode switch or rate change.
        if (cap != cap_ || !(interval >= period * 0.94 && interval < period * 3)) {
            cap_ = cap;
            stable_ = 0;
            reserveUs_ = minReserveUs;
        } else if (stable_ < 4) {
            ++stable_;
        }
        previous_ = start_;
        if (cooldown_) { --cooldown_; return; }
        if (stable_ == 4) {
            periodUs_ = period;
            remaining_ = 1 + idleReturns; // first return belongs to the drawn frame
        }
    }

    bool due() noexcept { return remaining_ && --remaining_ == 0; }
    unsigned budget(double now, std::uint64_t generation) const noexcept {
        if (!generation_ || generation != generation_) return 0;
        const double elapsed = (now - start_) * 1'000'000;
        const double credit = periodUs_ - elapsed - reserveUs_;
        if (!(elapsed >= 0 && credit >= 300)) return 0;
        return static_cast<unsigned>((std::min)(credit, double(maxWaitUs)));
    }
    void feedback(unsigned requestedUs, double actualUs) noexcept {
        // Keep the final fraction of the interval under the engine's control.
        // Increase the margin immediately on late wakes, release it gradually.
        const double extra = actualUs - requestedUs;
        if (extra > reserveUs_) cooldown_ = 8;
        reserveUs_ = (std::clamp)((std::max)(reserveUs_ - 8, extra + 300), minReserveUs, 2200.0);
    }
private:
    static constexpr double minReserveUs = 650;
    std::uint64_t generation_{};
    double start_{}, previous_{}, periodUs_{}, reserveUs_{minReserveUs};
    float cap_{};
    unsigned stable_{}, remaining_{}, cooldown_{};
    bool viewed_{};
};

enum class Wake : unsigned { none, timer, message, failed, timeout };

class Timer {
public:
    Timer() = default;
    Timer(const Timer&) = delete;
    Timer& operator=(const Timer&) = delete;
    bool open() noexcept {
        // CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, absent from older SDKs.
        // Unsupported systems retain the engine's normal polling behavior.
        if (!handle_) {
            constexpr DWORD highResolution = 0x2;
            handle_ = CreateWaitableTimerExW(nullptr, nullptr, highResolution, TIMER_MODIFY_STATE | SYNCHRONIZE);
            error_ = handle_ ? ERROR_SUCCESS : GetLastError();
        }
        return handle_ != nullptr;
    }
    void close() noexcept {
        if (handle_) CloseHandle(handle_);
        handle_ = nullptr;
    }
    bool ready() const noexcept { return handle_ != nullptr; }
    DWORD error() const noexcept { return error_; }
    Wake wait(unsigned us) noexcept {
        if (!handle_ || !us || us > Schedule::maxWaitUs) return Wake::none;
        LARGE_INTEGER due{};
        due.QuadPart = -10LL * us;
        if (SetWaitableTimer(handle_, &due, 0, nullptr, nullptr, FALSE)) {
            // Leave all messages queued for the normal engine pump.
            const auto result = MsgWaitForMultipleObjectsEx(1, &handle_, (us + 999) / 1000,
                QS_INPUT | QS_POSTMESSAGE | QS_SENDMESSAGE, MWMO_INPUTAVAILABLE);
            // A coarse timeout and the high-resolution signal can race.
            // Both are normal wakeups. Never wait again for this frame.
            if (result == WAIT_TIMEOUT) {
                CancelWaitableTimer(handle_);
                return Wake::timeout;
            }
            if (result == WAIT_OBJECT_0) return Wake::timer;
            if (result == WAIT_OBJECT_0 + 1) {
                CancelWaitableTimer(handle_);
                return Wake::message;
            }
        }
        error_ = GetLastError();
        close();
        return Wake::failed;
    }
private:
    HANDLE handle_{};
    DWORD error_{};
};

// Game thread only. Explicit cleanup precedes engine and plugin unload.
inline unsigned waits{}, timeoutWakes{}, messageWakes{};
inline Schedule schedule;
inline Timer timer;
inline void shutdown() noexcept {
    schedule.join(0);
    timer.close();
}

} // namespace goldcraft::frame_pacing
