// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "native_frame_trace.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <locale>
#include <thread>
#include <utility>
#include <vector>

namespace goldcraft::diagnostics {

// HUD_AddEntity submissions are neither unique monster counts nor GPU draws.
// The newest entity_state message exposes snapshot cadence on the HUD timeline.
struct StudioMessages {
    unsigned accepted{};
    int newest{};
    float time{};

    void observe(int message, float seconds) noexcept {
        ++accepted;
        if (message > newest) {
            newest = message;
            time = seconds;
        }
    }
};

// Compare consecutive HUD submissions only. A changed position here does
// not guarantee a draw. Studio can still adjust the final transform.
struct SubmittedMotion {
    unsigned compared{}, moved{}, snapshots{}, networkMoved{}, movedBetween{};
};

class StepMotion {
public:
    using Point = std::array<float, 3>;
    static constexpr unsigned slotCount = 2048;

    void begin() { slots_.assign(slotCount, {}); }

    void observe(SubmittedMotion& totals, unsigned frame, unsigned index, int model,
                 int message, const Point& network, const Point& submitted) noexcept {
        if (!frame || !index || index >= slots_.size() || model <= 0 || message <= 0) return;
        auto& previous = slots_[index];
        if (previous.frame == frame) return;
        if (previous.frame + 1 == frame && previous.model == model && previous.message <= message) {
            const bool next = previous.message != message;
            const bool moved = previous.submitted != submitted;
            ++totals.compared;
            totals.moved += moved;
            totals.snapshots += next;
            totals.networkMoved += next && previous.network != network;
            totals.movedBetween += !next && moved;
        }
        previous = {frame, model, message, network, submitted};
    }

private:
    struct Slot {
        unsigned frame;
        int model, message;
        Point network, submitted;
    };
    std::vector<Slot> slots_;
};

struct ReceiveSettings {
    float rate{}, updates{}, interpolation{};
};

struct NativeFrame {
    double elapsed, cpu;
    float clientTime;
    std::array<float, 3> origin, angles;
    bool focused, playback;
    StudioMessages studio{};
    SubmittedMotion motion{};
    FrameMarkers markers{};
    unsigned long long threadCycles{};
};

// One immutable capture at a time. The game thread fills a preallocated buffer,
// then publishes it once. Only the worker touches the filesystem. Start and
// shutdown are the only join points. No worker exists in normal gameplay.
class NativeFrameProfile final {
public:
    static constexpr std::size_t capacity = 8192;
    ~NativeFrameProfile() { stop(); }

    bool begin(const char* destination, ReceiveSettings settings = {}) noexcept {
        if (!destination || !*destination || state_.load(std::memory_order_acquire) != State::done)
            return false;
        if (writer_.joinable()) writer_.join();
        try {
            auto path = std::filesystem::path(destination).parent_path() / "native-frame-profile.json";
            frames_.clear();
            frames_.reserve(capacity);
            messages_ = {};
            steps_.begin();
            motion_ = {};
            settings_ = settings;
            state_.store(State::capturing, std::memory_order_relaxed);
            writer_ = std::thread([this, path = std::move(path)] {
                state_.wait(State::capturing, std::memory_order_acquire);
                if (state_.load(std::memory_order_acquire) == State::publish) {
                    try {
                        write(path);
                    } catch (...) {
                        failed_.store(true, std::memory_order_relaxed);
                    }
                }
                state_.store(State::done, std::memory_order_release);
            });
            return true;
        } catch (...) {
            state_.store(State::done, std::memory_order_release);
            return false;
        }
    }

    // Only called by the game thread while capturing.
    void observe(int message, float seconds) noexcept { messages_.observe(message, seconds); }
    void observe_step(unsigned index, int model, int message, const StepMotion::Point& network,
                      const StepMotion::Point& submitted) noexcept {
        steps_.observe(motion_, static_cast<unsigned>(frames_.size()) + 1, index, model, message, network, submitted);
    }
    bool record(NativeFrame frame, bool end) noexcept {
        if (state_.load(std::memory_order_relaxed) != State::capturing) return false;
        frame.studio = std::exchange(messages_, {});
        frame.motion = std::exchange(motion_, {});
        frames_.push_back(frame);
        if (!end && frames_.size() < capacity) return true;
        signal(State::publish);
        return false;
    }

    void cancel() noexcept {
        if (state_.load(std::memory_order_relaxed) == State::capturing) signal(State::cancel);
    }
    void stop() noexcept {
        cancel();
        if (writer_.joinable()) writer_.join();
    }
    bool take_failure() noexcept { return failed_.exchange(false, std::memory_order_relaxed); }

private:
    enum class State { done, capturing, publish, cancel };
    void signal(State next) noexcept {
        state_.store(next, std::memory_order_release);
        state_.notify_one();
    }
    void write(const std::filesystem::path& path) const {
        std::ofstream out;
        out.exceptions(std::ios::failbit | std::ios::badbit);
        out.open(path);
        out.imbue(std::locale::classic());
        out << std::setprecision(9)
            << R"({"schema":1,"scope":"Main-thread CPU and wall time between HUD callbacks, inclusive of native engine and plugins","rate":)" << settings_.rate
            << R"(,"cl_updaterate":)" << settings_.updates << R"(,"ex_interp":)" << settings_.interpolation
            << R"(,"frames":[)";
        bool first = true;
        for (const auto& f : frames_) {
            if (!first) out << ',';
            first = false;
            const auto& t = f.markers;
            out << R"({"time":)" << f.elapsed << R"(,"cpu":)" << f.cpu << R"(,"clientTime":)" << f.clientTime
                << R"(,"hostBegin":)" << t.hostBegin << R"(,"hostFirstReturn":)" << t.firstReturn
                << R"(,"hostLastReturn":)" << t.lastReturn << R"(,"hostCalls":)" << t.calls
                << R"(,"hostReturns":)" << t.returns << R"(,"waitUs":)" << t.waitUs
                << R"(,"waitedUs":)" << t.waitedUs << R"(,"wake":)" << t.wake
                << R"(,"hudFrame":)" << t.hud
                << R"(,"createMove":)" << t.move << R"(,"view":)" << t.view << R"(,"normal":)" << t.normal
                << R"(,"redraw":)" << t.redraw << R"(,"threadCycles":)" << f.threadCycles
                << R"(,"focused":)" << (f.focused ? 1 : 0) << R"(,"playback":)" << (f.playback ? 1 : 0)
                << R"(,"stepPairs":)" << f.motion.compared << R"(,"stepMoves":)" << f.motion.moved
                << R"(,"stepUpdates":)" << f.motion.snapshots << R"(,"stepServerMoves":)" << f.motion.networkMoved
                << R"(,"stepBetweenMoves":)" << f.motion.movedBetween
                << R"(,"origin":[)" << f.origin[0] << ',' << f.origin[1] << ',' << f.origin[2]
                << R"(],"angles":[)" << f.angles[0] << ',' << f.angles[1] << ',' << f.angles[2]
                << R"(],"studioAdds":)" << f.studio.accepted << R"(,"studioMessage":)" << f.studio.newest
                << R"(,"studioTime":)" << f.studio.time << '}';
        }
        out << "]}";
        out.close();
    }

    std::atomic<State> state_{State::done};
    std::atomic<bool> failed_{};
    std::thread writer_;
    std::vector<NativeFrame> frames_;
    StudioMessages messages_{};
    StepMotion steps_;
    SubmittedMotion motion_{};
    ReceiveSettings settings_{};
};

} // namespace goldcraft::diagnostics
