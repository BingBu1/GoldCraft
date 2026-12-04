// SPDX-License-Identifier: GPL-3.0-or-later
// Calls registered natives in the actual new AMXX DLL; no copied native bodies.
#include <Windows.h>
#include <amxxmodule.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <bit>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
namespace
{
int checks{}, failures{};
std::map<std::string, AMX_NATIVE> natives;
std::array<cell, 512> memory{};
std::array<int, 33> ingame{}, flags{};
std::string missingCallback;
void Check(bool ok, const char* label)
{ ++checks; if (!ok) { ++failures; std::cerr << "FAIL " << label << '\n'; } }
int AddNatives(const AMX_NATIVE_INFO* row)
{ for (; row && row->name; ++row) natives[row->name] = row->func; return 1; }
cell* Address(AMX*, cell offset) { return memory.data() + offset; }
int String(AMX*, cell offset, const char* source, int maximum)
{
    int i{};
    for (; i < maximum && source[i]; ++i) memory.at(offset + i) = static_cast<unsigned char>(source[i]);
    memory.at(offset + i) = 0;
    return i;
}
int Ingame(int slot) { return slot >= 1 && slot <= 32 ? ingame[slot] : 0; }
int Flags(int slot) { return slot >= 1 && slot <= 32 ? flags[slot] : 0; }
cell FloatToCell(REAL value) { return std::bit_cast<cell>(value); }
REAL CellToFloat(cell value) { return std::bit_cast<REAL>(value); }
int Unknown(...)
{
    throw std::runtime_error("unexpected AMXX callback: " + missingCallback);
}
void* Request(const char* name)
{
    if (!std::strcmp(name, "AddNatives")) return reinterpret_cast<void*>(AddNatives);
    if (!std::strcmp(name, "GetAmxAddr")) return reinterpret_cast<void*>(Address);
    if (!std::strcmp(name, "SetAmxString")) return reinterpret_cast<void*>(String);
    if (!std::strcmp(name, "IsPlayerInGame")) return reinterpret_cast<void*>(Ingame);
    if (!std::strcmp(name, "GetPlayerFlags")) return reinterpret_cast<void*>(Flags);
    if (!std::strcmp(name, "RealToCell")) return reinterpret_cast<void*>(FloatToCell);
    if (!std::strcmp(name, "CellToReal")) return reinterpret_cast<void*>(CellToFloat);
    missingCallback = name ? name : "<null>";
    return reinterpret_cast<void*>(Unknown);
}
template<class T> T Function(HMODULE module, const char* name)
{
    auto result = reinterpret_cast<T>(GetProcAddress(module, name));
    if (!result) throw std::runtime_error(std::string("missing export ") + name);
    return result;
}
}
int main(int argc, char** argv)
{
    static_assert(sizeof(void*) == 4 && sizeof(cell) == 4);
    if (argc != 3) return 2;
    try
    {
        const auto module = LoadLibraryA(argv[1]);
        if (!module) throw std::runtime_error("cannot load actual AMXX module");
        const auto attach = Function<int (*)(PFN_REQ_FNPTR)>(module, "AMXX_Attach");
        const auto detach = Function<int (*)()>(module, "AMXX_Detach");
        Check(attach(Request) == AMXX_OK, "actual AMXX module attaches");
        const auto version = natives.at("csol_admin_weapon_api_version");
        const auto catalog = natives.at("csol_admin_weapon_catalog");
        const auto read = natives.at("csol_admin_weapon_read");
        const auto give = natives.at("csol_admin_weapon_give");
        cell empty[]{0}, list[]{4 * sizeof(cell), 1, 11, 0, 1};
        cell item[]{7 * sizeof(cell), 1, 11, 7, 0, 2, 16, 127};
        cell grant[]{6 * sizeof(cell), 1, 11, 7, 2, 21, 191};
        Check(version(nullptr, empty) == 0, "absent MP provider does not appear ready");
        const auto provider = LoadLibraryA(argv[2]);
        if (!provider) throw std::runtime_error("cannot load controlled MP provider");
        const auto available = Function<void (*)(int)>(provider, "SetAvailable");
        const auto userid = Function<void (*)(int, int)>(provider, "SetUserid");
        const auto calls = Function<int (*)()>(provider, "Calls");
        available(1); userid(1, 11); userid(2, 21);
        Check(version(nullptr, empty) == 1, "version resolves exact new provider after availability");
        Check(!version(nullptr, nullptr) && !version(nullptr, list), "version rejects invalid argument shapes");
        ingame[1] = ingame[2] = 1;
        Check(!catalog(nullptr, list) && !read(nullptr, item) && !give(nullptr, grant) && !calls(),
            "ordinary player cannot enumerate, read or grant through direct native calls");
        flags[1] = 1 << 7;
        Check(catalog(nullptr, list) && memory[0] == 7 && memory[1] == 2, "live administrator reads map catalog generation and count");
        Check(read(nullptr, item) && memory[2] == 191 && memory[16] == 'B', "actual native copies id and title from provider");
        item[7] = 128;
        Check(!read(nullptr, item), "title output length is bounded before provider dispatch");
        item[7] = 127; item[3] = 6;
        Check(!read(nullptr, item), "stale map generation is preserved as rejection");
        item[3] = 7;
        userid(1, 12);
        Check(!catalog(nullptr, list) && !read(nullptr, item) && !give(nullptr, grant) && !calls(), "reused actor slot cannot reuse previous userid");
        userid(1, 11); ingame[1] = 0;
        Check(!give(nullptr, grant) && !calls(), "disconnected administrator cannot grant");
        ingame[1] = 1; ingame[2] = 0;
        Check(!give(nullptr, grant) && !calls(), "disconnected target is rejected before provider");
        ingame[2] = 1; grant[4] = 33;
        Check(!give(nullptr, grant) && !calls(), "target slot range is bounded");
        grant[4] = 2; grant[5] = 22;
        Check(!give(nullptr, grant) && calls() == 1, "provider rejection of stale target userid survives native bridge");
        grant[5] = 21;
        Check(give(nullptr, grant) && calls() == 2, "validated grant invokes exact target and weapon once");
        flags[1] = 0;
        Check(!give(nullptr, grant) && calls() == 2, "permission revoked after menu opening prevents later grant");
        flags[1] = 1 << 7;
        Check(!catalog(nullptr, nullptr) && !read(nullptr, empty) && !give(nullptr, empty), "mutating natives reject malformed argument size");
        Check(detach() == AMXX_OK, "actual module detaches");
        available(0);
        Check(attach(Request) == AMXX_OK && !version(nullptr, empty), "detach clears cached new interface");
        Check(detach() == AMXX_OK, "reattached module detaches normally");
        FreeLibrary(module); FreeLibrary(provider);
    }
    catch (const std::exception& e) { ++failures; std::cerr << e.what() << '\n'; }
    std::cout << "weapon-admin module " << checks << " checks " << failures << " failures\n";
    return failures ? 1 : 0;
}
