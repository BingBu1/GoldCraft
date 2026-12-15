// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <utility>

namespace goldcraft::diagnostics {

// Only the optional, file-driven test client starts a worker. The game thread
// owns start, take and stop and is the only thread allowed to call the engine.
class TestCommandReader final {
public:
    struct Command {
        std::uint64_t id{};
        std::string action, arguments;
    };
    static constexpr std::size_t max_bytes = 64 * 1024;

    ~TestCommandReader() { stop(); }
    bool running() const noexcept { return worker_.joinable(); }
    bool start(const char* path, std::uint64_t last) noexcept {
        if (running() || !path || !*path) return false;
        try {
            worker_ = std::jthread([this, file = std::string(path), last](std::stop_token stop) mutable {
                std::array<char, max_bytes + 1> bytes;
                std::unique_lock lock(wait_mutex_);
                while (!stop.stop_requested()) {
                    if (!ready_.load(std::memory_order_acquire)) {
                        try {
                            std::ifstream input(file);
                            if (input) {
                                input.read(bytes.data(), bytes.size());
                                if (input.eof() && !input.bad() && input.gcount() > 0) {
                                    std::istringstream record(std::string(bytes.data(), input.gcount()));
                                    Command next;
                                    if (record >> next.id && next.id > last && record >> next.action) {
                                        std::getline(record, next.arguments, '\0');
                                        last = next.id;
                                        pending_ = std::move(next);
                                        ready_.store(true, std::memory_order_release);
                                    }
                                }
                            }
                        } catch (...) {
                            // Retry a transient file or allocation error on the next poll.
                        }
                    }
                    wait_.wait_for(lock, stop, std::chrono::milliseconds(50), [] { return false; });
                }
            });
            return true;
        } catch (...) {
            return false;
        }
    }
    bool take(Command& command) noexcept {
        if (!ready_.load(std::memory_order_acquire)) return false;
        command = std::move(pending_);
        ready_.store(false, std::memory_order_release);
        return true;
    }
    void stop() noexcept {
        if (!running()) return;
        worker_.request_stop();
        worker_.join();
        ready_.store(false, std::memory_order_relaxed);
        pending_ = {};
    }

private:
    // Single producer and consumer. A full slot cannot be overwritten while
    // the engine is loading a map or executing the preceding command.
    Command pending_;
    std::atomic<bool> ready_{false};
    std::mutex wait_mutex_;
    std::condition_variable_any wait_;
    std::jthread worker_;
};

}
