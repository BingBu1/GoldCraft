// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <cstdint>

namespace bing::rooms {
// This anonymous mapping is inherited only by the dedicated child process.
// No port, named object, arbitrary console commands or credentials are used.
struct WorkerStatus {
    static constexpr std::uint32_t signature=0x31575342;
    std::uint32_t magic{signature},parent{};
    std::atomic<std::uint32_t> stop{},live{},pulse{},humans{};
    static constexpr std::uint32_t Scene(unsigned ticket,unsigned grade,unsigned max,bool classic=false) {
        return (ticket<<16) | (classic?0x8000u:0u) | (max<<8) | grade;
    }
    static constexpr bool Classic(std::uint32_t scene) {
        return (scene&0x8000u)!=0;
    }
};
static_assert(std::atomic<std::uint32_t>::is_always_lock_free && sizeof(WorkerStatus)==24);
}
