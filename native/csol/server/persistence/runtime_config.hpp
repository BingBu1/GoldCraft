// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "config.hpp"
#include <span>
#include <string_view>

namespace csol::persistence {
struct RuntimeFiles {
    std::filesystem::path privateRoot;
    std::filesystem::path serviceFile;
    std::filesystem::path passwordFile;
};

// Startup only, before the worker exists. An empty privateRoot disables the
// feature. Enabled installations must use explicit PGSERVICEFILE/PGPASSFILE,
// never the launching user's default profile or a directory exported by HTTP.
// Reads only config.json; libpq reads the private service and password files.
// Does not create directories, alter environment variables, or connect.
// Local installer contract. Files are resolved relative to the dedicated
// server root, never a map, FastDL directory or player-supplied path.
inline constexpr wchar_t CoinDirectory[] = L".bingsang-coins";
inline constexpr char CoinDatabase[] = "bingsang_coins";
inline constexpr char CoinUser[] = "bingsang_coins_game";
std::string LocalCoinService(std::string_view port);
bool LoadLocalCoins(const std::filesystem::path& directory,
    std::span<const std::filesystem::path> resourceRoots,
    Configuration& result, std::string& error);

bool LoadRuntimeConfiguration(const RuntimeFiles& files,
    std::span<const std::filesystem::path> resourceRoots,
    Configuration& result, std::string& error);
}
