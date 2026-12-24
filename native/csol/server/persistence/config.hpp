// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "store.hpp"
#include <map>

namespace csol::persistence {
struct Configuration {
    bool enabled{};
    PgOptions database;
    std::filesystem::path outbox;
    std::map<int, std::string> itemBindings;
};

// Called at process initialization with an operator-owned directory outside
// the game's HTTP resource root. Does not create files, connect, or read secrets.
// A failed parse leaves the caller's configuration unchanged.
bool ReadConfiguration(std::string_view json, const std::filesystem::path& privateRoot,
    Configuration& configuration, std::string& error);
}
