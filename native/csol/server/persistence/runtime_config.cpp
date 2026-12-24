// SPDX-License-Identifier: GPL-3.0-or-later
#include "runtime_config.hpp"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cwctype>
#include <charconv>
#include <vector>

namespace csol::persistence {
namespace {
class File final {
public:
    explicit File(const std::filesystem::path& path) : handle_(CreateFileW(path.c_str(),
        GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr)) {}
    ~File() { if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_); }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    HANDLE Get() const { return handle_; }
private:
    HANDLE handle_;
};

bool PortableAbsolute(const std::filesystem::path& path)
{
    if (!path.is_absolute()) return false;
    const auto native = path.native();
    if (native.starts_with(L"\\\\?\\") || native.starts_with(L"\\\\.\\")) return false;
    for (const auto& part : path.relative_path())
    {
        const auto text = part.native();
        if (text.empty()) continue;
        // Win32 removes trailing spaces/dots before opening ordinary paths.
        // Reject these aliases before doing any HTTP/private-root comparison.
        if (text == L"." || text == L".." || text.back() == L'.' || text.back() == L' ' ||
            text.find(L':') != text.npos) return false;
    }
    return true;
}

bool Plain(const std::filesystem::path& path)
{
    if (!PortableAbsolute(path)) return false;
    for (auto part = path; !part.empty();)
    {
        const auto attributes = GetFileAttributesW(part.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
        const auto parent = part.parent_path();
        if (part == parent) break;
        part = parent;
    }
    return true;
}

std::wstring Key(const std::filesystem::path& path)
{
    auto text = path.lexically_normal().native();
    for (auto& character : text)
        character = character == L'/' ? L'\\' : static_cast<wchar_t>(std::towlower(character));
    while (text.size() > 3 && text.back() == L'\\') text.pop_back();
    return text;
}

bool Contains(const std::wstring& parent, const std::wstring& child)
{
    return child == parent || (child.starts_with(parent) &&
        (parent.back() == L'\\' || (child.size() > parent.size() && child[parent.size()] == L'\\')));
}

bool DirectoryKey(const std::filesystem::path& path, bool allowMissing, std::wstring& result)
{
    if (!PortableAbsolute(path)) return false;
    auto existing = path;
    std::vector<std::filesystem::path> missing;
    while (GetFileAttributesW(existing.c_str()) == INVALID_FILE_ATTRIBUTES)
    {
        const auto error = GetLastError();
        if (!allowMissing || (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) ||
            existing.parent_path() == existing) return false;
        missing.push_back(existing.filename());
        existing = existing.parent_path();
    }
    if (!Plain(existing)) return false;
    const auto directory = CreateFileW(existing.c_str(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (directory == INVALID_HANDLE_VALUE) return false;
    struct Close { HANDLE value; ~Close() { CloseHandle(value); } } close{directory};
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(directory, &info) || !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    const auto size = GetFinalPathNameByHandleW(directory, nullptr, 0, FILE_NAME_NORMALIZED);
    if (!size || size > 32768) return false;
    std::wstring name(size, L'\0');
    const auto written = GetFinalPathNameByHandleW(directory, name.data(), size, FILE_NAME_NORMALIZED);
    if (!written || written >= size) return false;
    name.resize(written);
    // Compare resolved long names, so DOS 8.3 aliases cannot disguise an
    // exported directory. Missing optional download directories are resolved
    // relative to their existing, non-redirected parent.
    if (name.starts_with(L"\\\\?\\UNC\\")) name = L"\\\\" + name.substr(8);
    else if (name.starts_with(L"\\\\?\\")) name.erase(0, 4);
    std::filesystem::path resolved(name);
    for (auto part = missing.rbegin(); part != missing.rend(); ++part) resolved /= *part;
    result = Key(resolved);
    return Plain(existing);
}

bool PrivateFile(const std::filesystem::path& file, const std::wstring& directory, const wchar_t* name)
{
    std::wstring parent;
    return PortableAbsolute(file) && Key(file.filename()) == Key(std::filesystem::path(name)) &&
        DirectoryKey(file.parent_path(), false, parent) && parent == directory;
}

bool CheckedFile(const std::filesystem::path& path, std::string* text)
{
    if (!Plain(path)) return false;
    File file(path);
    BY_HANDLE_FILE_INFORMATION info{};
    LARGE_INTEGER length{};
    if (file.Get() == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(file.Get(), &info) ||
        info.nNumberOfLinks != 1 || info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT) ||
        !GetFileSizeEx(file.Get(), &length) || length.QuadPart <= 0 || length.QuadPart > 64 * 1024) return false;
    if (text)
    {
        text->resize(static_cast<std::size_t>(length.QuadPart));
        DWORD read{};
        if (!ReadFile(file.Get(), text->data(), static_cast<DWORD>(text->size()), &read, nullptr) ||
            read != text->size()) return false;
    }
    return Plain(path);
}
}

std::string LocalCoinService(std::string_view port)
{
    return "[bingsang_coins]\nhost=127.0.0.1\nhostaddr=127.0.0.1\ndbname=bingsang_coins\n"
        "user=bingsang_coins_game\nsslmode=disable\ngssencmode=disable\n"
        "require_auth=scram-sha-256\nport=" + std::string(port) + "\n";
}

bool LoadLocalCoins(const std::filesystem::path& directory,
    std::span<const std::filesystem::path> resources, Configuration& result, std::string& error)
{
    RuntimeFiles files{directory, directory / L"pg_service.conf", directory / L"pgpass.conf"};
    Configuration next;
    if (!LoadRuntimeConfiguration(files, resources, next, error)) return false;
    const auto fail = [&] { error = "Invalid local coin configuration or service file"; return false; };
    std::string service;
    if (!next.enabled || next.database.service != CoinDatabase || next.database.hostAddress != "127.0.0.1" ||
        !next.itemBindings.empty() || next.outbox != directory / L"outbox" ||
        !CheckedFile(files.serviceFile, &service)) return fail();
    const auto pos = service.rfind("\nport=");
    if (pos == service.npos || !service.ends_with('\n') || pos + 7 >= service.size()) return fail();
    const auto port = service.substr(pos + 6, service.size() - pos - 7);
    unsigned value{};
    const auto parsed = std::from_chars(port.data(), port.data() + port.size(), value);
    if (parsed.ec != std::errc{} || value < 1 || value > 65535 || std::to_string(value) != port ||
        service != LocalCoinService(port)) return fail();
    // libpq on Windows opens a passfile via the CRT's narrow path. Reject
    // unrepresentable names instead of selecting a lossy alias or a profile.
    next.database.localPort = port;
    next.database.localPassfile = files.passwordFile.string();
    if (std::filesystem::path(next.database.localPassfile) != files.passwordFile ||
        next.database.localPassfile.size() >= MAX_PATH) return fail();
    result = std::move(next);
    return true;
}

bool LoadRuntimeConfiguration(const RuntimeFiles& files,
    std::span<const std::filesystem::path> resourceRoots,
    Configuration& result, std::string& error)
{
    const auto fail = [&](const char* message) { error = message; return false; };
    if (files.privateRoot.empty()) { result = {}; error.clear(); return true; }
    if (!PortableAbsolute(files.privateRoot) || resourceRoots.empty())
        return fail("Inventory requires an absolute private directory and known HTTP resource roots");
    const auto root = files.privateRoot.lexically_normal();
    std::wstring rootKey;
    if (!DirectoryKey(root, false, rootKey))
        return fail("Inventory private directory is unavailable or redirected");
    for (const auto& exported : resourceRoots)
    {
        std::wstring exportedKey;
        if (!DirectoryKey(exported, true, exportedKey))
            return fail("Inventory HTTP resource root is unavailable or redirected");
        if (Contains(exportedKey, rootKey) || Contains(rootKey, exportedKey))
            return fail("Inventory private files must be separate from HTTP resources");
    }
    std::string json;
    if (!CheckedFile(root / L"config.json", &json))
        return fail("Inventory config.json must be a nonempty independent private file");
    if (json.starts_with("\xEF\xBB\xBF")) json.erase(0, 3);
    Configuration next;
    if (!ReadConfiguration(json, root, next, error)) return false;
    if (next.enabled)
    {
        // No profile fallback: a service from another server/user must never
        // choose an unrelated database for this durable transaction ledger.
        if (!PrivateFile(files.serviceFile, rootKey, L"pg_service.conf") ||
            !PrivateFile(files.passwordFile, rootKey, L"pgpass.conf"))
            return fail("Set PGSERVICEFILE and PGPASSFILE to this inventory directory");
        if (!CheckedFile(files.serviceFile, nullptr) || !CheckedFile(files.passwordFile, nullptr))
            return fail("Inventory service/password files are unavailable or shared");
    }
    result = std::move(next);
    error.clear();
    return true;
}
}
