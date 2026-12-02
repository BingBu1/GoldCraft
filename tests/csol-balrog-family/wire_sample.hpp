// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <type_traits>

// GameDLL, engine and client are separate x86 targets with different SDK headers.
// Their own weapon_data_t definitions must agree on this on-disk fixture ABI.
namespace balrog_wire_test
{
constexpr std::uint32_t signature = 0x33525742u;
enum Phase : std::uint32_t { equip, fireReady, unchanged, switchSlot, death, respawn, reconnect, mapChange, corrected, wrongRecipient };
struct Sample
{
    std::uint32_t version{signature};
    Phase phase{};
    std::int32_t id{}, shots{}, clip{};
    float accuracy{}, health{};
    int shootFlags{}, viewmodel{}, playerFlags{}, deadflag{};
    float fov{}, reserve{}, nextAttack{};
    weapon_data_t weapon{}, commandClock{};
    double expectedCommandEnd{-1.};
    float lastFire{}, mastery{};
};
static_assert(sizeof(weapon_data_t) == 88 && sizeof(Sample) == 248);
static_assert(std::is_trivially_copyable_v<Sample>);

inline bool Read(std::istream& input, Sample& value)
{
    if (!input.read(reinterpret_cast<char*>(&value), sizeof(value))) {
        if (input.eof() && input.gcount() == 0) return false;
        throw std::runtime_error("truncated weapon snapshot");
    }
    if (value.version != signature) throw std::runtime_error("weapon snapshot version");
    return true;
}
inline void Write(std::ostream& output, const Sample& value)
{
    if (!output.write(reinterpret_cast<const char*>(&value), sizeof(value)))
        throw std::runtime_error("cannot save weapon snapshot");
}
}
