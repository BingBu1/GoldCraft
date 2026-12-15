// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/client/test_command_reader.hpp"

#include <filesystem>
#include <iostream>
#include <stdexcept>

using namespace std::chrono_literals;
using Reader = goldcraft::diagnostics::TestCommandReader;

namespace {
int checks{};
void require(bool value, const char* error) {
    if (!value) throw std::runtime_error(error);
    ++checks;
}
void write(const std::filesystem::path& file, const std::string& data) {
    std::ofstream output(file, std::ios::binary);
    output << data;
    output.close();
    require(output.good(), "command fixture write");
}
Reader::Command wait(Reader& reader) {
    auto deadline = std::chrono::steady_clock::now() + 5s;
    Reader::Command result;
    while (!reader.take(result)) {
        require(std::chrono::steady_clock::now() < deadline, "command delivery timeout");
        std::this_thread::sleep_for(2ms);
    }
    return result;
}
}

int main() {
    const std::filesystem::path file("test_command_reader_input.txt");
    if (std::filesystem::exists(file)) return 2;
    try {
        Reader reader;
        Reader::Command result;
        require(!reader.start(nullptr, 0) && !reader.start("", 0) &&
            !reader.running() && !reader.take(result), "disabled by default");
        const auto path = file.string();
        require(reader.start(path.c_str(), 10) && !reader.start(path.c_str(), 10), "single worker");
        for (const auto& invalid : {"", "invalid", "11", "9 old", "10 duplicate"}) {
            write(file, invalid);
            std::this_thread::sleep_for(110ms);
            require(!reader.take(result), "reject missing, stale and incomplete commands");
        }
        write(file, "11 oversize " + std::string(Reader::max_bytes, 'a'));
        std::this_thread::sleep_for(110ms);
        require(!reader.take(result), "reject oversized record without consuming id");
        write(file, "11 view 82.5 -12.25\r\n");
        result = wait(reader);
        require(result.id == 11 && result.action == "view" && result.arguments == " 82.5 -12.25\n",
            "preserve text-mode arguments");
        std::this_thread::sleep_for(120ms);
        require(!reader.take(result), "do not replay the previous id");
        write(file, "12 first");
        std::this_thread::sleep_for(200ms);
        write(file, "13 second");
        std::this_thread::sleep_for(120ms);
        require(wait(reader).id == 12 && wait(reader).id == 13, "pending command survives stalled game thread");
        write(file, "14 discard");
        std::this_thread::sleep_for(120ms);
        reader.stop();
        reader.stop();
        require(!reader.running() && !reader.take(result), "shutdown clears pending command");
        for (unsigned i = 0; i < 8; ++i) {
            write(file, std::to_string(20 + i) + " profile");
            require(reader.start(path.c_str(), 19 + i), "restart");
            require(wait(reader).id == 20 + i, "next lifetime receives its own command");
            reader.stop();
        }
        std::filesystem::remove(file);
        std::cout << "command reader passed, " << checks << " checks\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
