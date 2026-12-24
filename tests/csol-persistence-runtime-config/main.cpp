// SPDX-License-Identifier: GPL-3.0-or-later
// Real Win32 files and actual production configuration loader. All files are
// synthetic under the runner's fresh workspace output; no database is used.
#include "../../native/csol/server/persistence/runtime_config.hpp"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winioctl.h>
#include <cstddef>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <vector>

namespace fs = std::filesystem;
namespace p = csol::persistence;
unsigned checks{};
void Check(bool value, const char* reason)
{ ++checks; if (!value) throw std::runtime_error(reason); }
const std::string Good = R"({"enabled":true,"service":"goldcraft_runtime_test","hostAddress":"127.0.0.1","ledger":"12345678-1234-4234-8234-123456789abc","outboxDirectory":"outbox","connectTimeoutMilliseconds":700,"queryTimeoutMilliseconds":900,"itemBindings":[{"itemId":258,"asset":"csol_item_258"},{"itemId":300,"asset":"csol_item_300"}]})";

bool Same(const p::Configuration& a, const p::Configuration& b)
{
    return a.enabled == b.enabled && a.database.service == b.database.service &&
        a.database.hostAddress == b.database.hostAddress && a.database.ledger == b.database.ledger &&
        a.database.connectTimeout == b.database.connectTimeout && a.database.queryTimeout == b.database.queryTimeout &&
        a.outbox == b.outbox && a.itemBindings == b.itemBindings;
}
void Write(const fs::path& path, std::string_view data)
{
    Check(!fs::exists(path), "fixture never overwrites an existing file");
    std::ofstream stream(path, std::ios::binary);
    stream.write(data.data(), static_cast<std::streamsize>(data.size())); stream.close();
    Check(bool(stream) && fs::file_size(path) == data.size(), "fixture file written completely");
}
std::string Read(const fs::path& path)
{ std::ifstream stream(path, std::ios::binary); return {std::istreambuf_iterator<char>(stream), {}}; }

struct Fixture
{
    fs::path root;
    unsigned number{};
    std::vector<fs::path> exports;
    p::Configuration sentinel;
    explicit Fixture(fs::path directory) : root(std::move(directory))
    {
        Check(root.is_absolute() && root.parent_path() == fs::current_path() && root.filename() == "fixtures" &&
            !fs::exists(root), "only a fresh fixtures directory directly under runner output is allowed");
        Check(fs::create_directory(root), "fixture root created");
        exports = {root / "http"}; fs::create_directory(exports[0]);
        std::string error;
        Check(p::ReadConfiguration(Good, root / "sentinel", sentinel, error), "actual parser establishes sentinel configuration");
    }
    p::RuntimeFiles Files(std::string_view content = Good, bool config = true)
    {
        const auto directory = root / ("private-" + std::to_string(++number));
        Check(fs::create_directory(directory), "unique private case directory created");
        if (config) Write(directory / "config.json", content);
        // Deliberately not valid libpq files. The loader verifies ownership
        // and size, but does not parse, log or connect using their content.
        Write(directory / "pg_service.conf", "fixture service bytes\n");
        Write(directory / "pgpass.conf", "fixture passfile bytes\n");
        return {directory, directory / "pg_service.conf", directory / "pgpass.conf"};
    }
    void Reject(const p::RuntimeFiles& files, std::span<const fs::path> roots)
    {
        auto result = sentinel; std::string error = "prior";
        Check(!p::LoadRuntimeConfiguration(files, roots, result, error), "unsafe/incomplete runtime files rejected");
        Check(!error.empty() && error != "prior", "failure explains the configuration boundary");
        Check(Same(result, sentinel), "failure leaves every caller configuration field unchanged");
    }
    void Reject(const p::RuntimeFiles& files) { Reject(files, exports); }
    void Accept(const p::RuntimeFiles& files, std::span<const fs::path> roots)
    {
        auto result = sentinel; std::string error = "prior";
        const auto config = Read(files.privateRoot / "config.json");
        const auto service = Read(files.serviceFile), password = Read(files.passwordFile);
        Check(p::LoadRuntimeConfiguration(files, roots, result, error), "valid independent runtime files accepted");
        Check(result.enabled && error.empty() && result.database.service == "goldcraft_runtime_test" &&
            result.outbox == files.privateRoot.lexically_normal() / "outbox" && result.itemBindings.at(258) == "csol_item_258",
            "actual parsed values and rooted outbox preserved");
        Check(!fs::exists(result.outbox), "loading does not create journal or connection artifacts");
        Check(config == Read(files.privateRoot / "config.json") && service == Read(files.serviceFile) &&
            password == Read(files.passwordFile), "loading does not modify config/service/passfile content");
    }
    void Accept(const p::RuntimeFiles& files) { Accept(files, exports); }
};

void Disabled(Fixture& fixture)
{
    p::RuntimeFiles empty;
    empty.serviceFile = fixture.root / "never-created-service";
    empty.passwordFile = fixture.root / "never-created-password";
    auto result = fixture.sentinel; std::string error = "prior";
    Check(p::LoadRuntimeConfiguration(empty, {}, result, error) && !result.enabled && error.empty(),
        "empty private root disables before resource or file validation");
    Check(Same(result, p::Configuration{}), "explicit disable clears prior runtime options completely");
    Check(!fs::exists(empty.serviceFile) && !fs::exists(empty.passwordFile), "disabled loader created no paths");
    const auto files = fixture.Files(R"({"enabled":false})");
    p::RuntimeFiles noCredentials{files.privateRoot, {}, {}};
    Check(p::LoadRuntimeConfiguration(noCredentials, fixture.exports, result, error) && !result.enabled,
        "disabled JSON does not require explicit service/password files");
}

void Contents(Fixture& fixture)
{
    fixture.Accept(fixture.Files());
    fixture.Accept(fixture.Files(std::string("\xEF\xBB\xBF") + Good));
    for (const auto& bytes : std::vector<std::string>{"", "{", "[]", "null", "{\"enabled\":true}",
        std::string("\xEF\xBB\xBF"), std::string(65537, ' '), Good + std::string(1, '\0'),
        "{\"enabled\":false,\"enabled\":true}"}) fixture.Reject(fixture.Files(bytes));
    fixture.Reject(fixture.Files({}, false));
    auto folder = fixture.Files({}, false);
    fs::create_directory(folder.privateRoot / "config.json"); fixture.Reject(folder);
    auto rootFile = fixture.Files(); rootFile.privateRoot /= "config.json"; fixture.Reject(rootFile);
}

void Paths(Fixture& fixture)
{
    auto files = fixture.Files();
    auto changed = files; changed.privateRoot = "relative-private"; fixture.Reject(changed);
    changed = files; changed.privateRoot = fixture.root / "missing-private"; fixture.Reject(changed);
    fixture.Reject(files, {});
    const std::vector<fs::path> relative{"relative-http"}; fixture.Reject(files, relative);
    for (const auto& path : {files.privateRoot, files.privateRoot.parent_path(), files.privateRoot / "download"})
    { const std::vector<fs::path> exported{path}; fixture.Reject(files, exported); }
    const std::vector<fs::path> sibling{fs::path(files.privateRoot.native() + L"-public")};
    fs::create_directory(sibling[0]);
    fixture.Accept(files, sibling);
    const std::vector<fs::path> future{fixture.exports[0] / "not-installed" / "downloads"};
    fixture.Accept(files, future);
    Check(!fs::exists(future[0].parent_path()), "optional missing HTTP directory was resolved without creating it");
    changed = files; changed.privateRoot = files.privateRoot / ".";
    changed.serviceFile = changed.privateRoot / "pg_service.conf";
    changed.passwordFile = changed.privateRoot / "pgpass.conf";
    fixture.Reject(changed); // Startup contract requires an unambiguous absolute path.
    for (int field = 0; field < 2; ++field)
    {
        for (int kind = 0; kind < 4; ++kind)
        {
            changed = files;
            auto& target = field ? changed.passwordFile : changed.serviceFile;
            if (kind == 0) target.clear();
            if (kind == 1) target = target.filename();
            if (kind == 2) target = fixture.root / target.filename();
            if (kind == 3) target = files.privateRoot / "other.conf";
            fixture.Reject(changed);
        }
    }
    // These Win32 aliases must not disguise the same HTTP directory as a
    // separate private directory. A lexical prefix comparison is insufficient.
    for (const wchar_t* suffix : {L".", L" "})
    {
        files = fixture.Files(); const std::vector<fs::path> exported{files.privateRoot};
        changed = files; changed.privateRoot = fs::path(files.privateRoot.native() + suffix);
        changed.serviceFile = changed.privateRoot / "pg_service.conf";
        changed.passwordFile = changed.privateRoot / "pgpass.conf";
        fixture.Reject(changed, exported);
    }
    files = fixture.Files();
    const DWORD needed = GetShortPathNameW(files.privateRoot.c_str(), nullptr, 0);
    bool shortAlias{};
    if (needed)
    {
        std::vector<wchar_t> buffer(needed);
        const DWORD length = GetShortPathNameW(files.privateRoot.c_str(), buffer.data(), needed);
        Check(length && length < needed, "actual Win32 short-name lookup fits returned buffer");
        const fs::path shortPath(std::wstring(buffer.data(), length));
        shortAlias = CompareStringOrdinal(shortPath.c_str(), -1, files.privateRoot.c_str(), -1, TRUE) != CSTR_EQUAL;
        if (shortAlias)
        {
            changed = {shortPath, shortPath / "pg_service.conf", shortPath / "pgpass.conf"};
            const std::vector<fs::path> longExport{files.privateRoot}, shortExport{shortPath};
            fixture.Reject(changed, longExport);
            fixture.Reject(files, shortExport);
        }
    }
    std::cout << "short-name-alias available=" << (shortAlias ? 1 : 0) << '\n';
}

void FilesystemBoundaries(Fixture& fixture)
{
    for (const wchar_t* name : {L"config.json", L"pg_service.conf", L"pgpass.conf"})
    {
        auto files = fixture.Files(); const auto source = files.privateRoot / name;
        const auto link = files.privateRoot / L"second-link";
        Check(CreateHardLinkW(link.c_str(), source.c_str(), nullptr) != FALSE, "real same-volume hard link created only inside owned fixture");
        fixture.Reject(files);
        Check(DeleteFileW(link.c_str()) != FALSE, "only test-created extra hard link removed");
        fixture.Accept(files);
        const HANDLE locked = CreateFileW(source.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        Check(locked != INVALID_HANDLE_VALUE, "real file locked without sharing");
        try { fixture.Reject(files); } catch (...) { CloseHandle(locked); throw; }
        CloseHandle(locked);
    }
    for (const wchar_t* name : {L"pg_service.conf", L"pgpass.conf"})
    {
        auto files = fixture.Files(); const auto target = files.privateRoot / name;
        Check(DeleteFileW(target.c_str()) != FALSE, "remove only owned fixture credential");
        fixture.Reject(files);
        Write(target, {}); fixture.Reject(files);
        Check(DeleteFileW(target.c_str()) != FALSE, "remove only owned empty fixture credential");
        fs::create_directory(target); fixture.Reject(files);
    }
}

void Reparse(Fixture& fixture)
{
    auto files = fixture.Files(); const auto link = fixture.root / "private-junction";
    Check(fs::create_directory(link), "fresh junction holder created");
    const std::wstring substitute = L"\\??\\" + files.privateRoot.native();
    const std::wstring display = files.privateRoot.native();
    struct MountPoint
    {
        DWORD tag; WORD length, reserved, substituteOffset, substituteLength, printOffset, printLength;
        wchar_t names[4096];
    } buffer{};
    static_assert(offsetof(MountPoint, names) == 16);
    buffer.tag = IO_REPARSE_TAG_MOUNT_POINT;
    buffer.substituteLength = static_cast<WORD>(substitute.size() * sizeof(wchar_t));
    buffer.printOffset = buffer.substituteLength + sizeof(wchar_t);
    buffer.printLength = static_cast<WORD>(display.size() * sizeof(wchar_t));
    buffer.length = static_cast<WORD>(8 + buffer.printOffset + buffer.printLength + sizeof(wchar_t));
    Check(substitute.size() + display.size() + 2 < std::size(buffer.names), "junction names fit actual Win32 buffer");
    std::copy(substitute.begin(), substitute.end(), buffer.names);
    std::copy(display.begin(), display.end(), buffer.names + substitute.size() + 1);
    const HANDLE handle = CreateFileW(link.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    Check(handle != INVALID_HANDLE_VALUE, "junction holder opened without following reparse points");
    DWORD returned{};
    const BOOL installed = DeviceIoControl(handle, FSCTL_SET_REPARSE_POINT, &buffer, 8 + buffer.length,
        nullptr, 0, &returned, nullptr); CloseHandle(handle);
    Check(installed != FALSE, "real directory junction created inside owned fixture");
    p::RuntimeFiles redirected{link, link / "pg_service.conf", link / "pgpass.conf"};
    try
    {
        fixture.Reject(redirected);
        const std::vector<fs::path> exported{link};
        fixture.Reject(files, exported);
    }
    catch (...) { RemoveDirectoryW(link.c_str()); throw; }
    Check(RemoveDirectoryW(link.c_str()) != FALSE && fs::exists(files.privateRoot / "config.json"),
        "junction link removed without touching its target");
}

int wmain(int argc, wchar_t** argv)
{
    try
    {
        Check(argc == 2, "explicit isolated fixture directory required");
        Fixture fixture(fs::path(argv[1]).lexically_normal());
        Disabled(fixture); Contents(fixture); Paths(fixture); FilesystemBoundaries(fixture); Reparse(fixture);
        std::cout << "runtime-config checks=" << checks << " failures=0\n";
        return 0;
    }
    catch (const std::exception& error)
    { std::cerr << "FAIL " << checks << ": " << error.what() << '\n'; return 1; }
}
