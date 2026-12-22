// SPDX-License-Identifier: GPL-3.0-or-later
// boss_hit::Position vs the original MP 113E7B00..113E7B67 executed by oracle.py.
#include "../../native/csol/scenario/bosses/boss_hit.hpp"
#include <bit>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    std::ifstream input(argv[1]);
    std::string line;
    int checks{}, failures{};
    while (std::getline(input, line))
    {
        std::istringstream row(line);
        std::uint32_t v[6]{}, out[3]{};
        row >> std::hex;
        for (auto& x : v) row >> x;
        for (auto& x : out) row >> x;
        const auto p = csol::scenario::boss_hit::Position(
            {std::bit_cast<float>(v[0]), std::bit_cast<float>(v[1]), std::bit_cast<float>(v[2])},
            std::bit_cast<float>(v[4]));
        for (int i = 0; i < 3; ++i)
        {
            ++checks;
            if (std::bit_cast<std::uint32_t>(p[i]) != out[i]) { ++failures; if (failures < 10) std::printf("FAIL %d %s\n", i, line.c_str()); }
        }
    }
    std::printf("boss-hit checks=%d failures=%d\n", checks, failures);
    return failures || checks != 2400 ? 1 : 0;
}
