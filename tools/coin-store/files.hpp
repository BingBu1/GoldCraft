// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <sddl.h>
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace coins {
namespace fs = std::filesystem;

inline void Require(bool success, const char* message)
{
    if (!success) throw std::runtime_error(message);
}

struct Handle
{
    HANDLE value{INVALID_HANDLE_VALUE};
    ~Handle() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    explicit Handle(HANDLE h = INVALID_HANDLE_VALUE) : value(h) {}
};

struct Local
{
    void* value{};
    ~Local() { if (value) LocalFree(value); }
};

struct Secret
{
    std::string text;
    ~Secret() { SecureZeroMemory(text.data(), text.size()); }
    Secret() = default;
    Secret(const Secret&) = delete;
    Secret& operator=(const Secret&) = delete;
};

inline bool Exists(const fs::path& p)
{
    const auto attr = GetFileAttributesW(p.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES)
    {
        Require(!(attr & FILE_ATTRIBUTE_REPARSE_POINT), "Linked paths are not allowed.");
        return true;
    }
    const auto error = GetLastError();
    Require(error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND,
        "Cannot access the server folder. Run as the server account.");
    return false;
}

inline void ValidateRoot(const fs::path& root)
{
    Require(root.is_absolute() && root.has_root_name() && root.root_name().native().size() == 2 &&
        root == root.lexically_normal() && root.native().size() < 190 && root != root.root_path(),
        "An absolute local server folder is required.");
    for (auto p = root; ; p = p.parent_path())
    {
        const auto name = p.filename().native();
        Require(name.empty() || (name.back() != L'.' && name.back() != L' ' && name.find(L':') == name.npos),
            "Use the original name of the server folder.");
        Require(Exists(p) && fs::is_directory(p), "Server folder missing.");
        if (p == p.parent_path()) break;
    }
    for (const auto* suffix : {L"Start.cmd", L"server-settings.json", L"cs", L"cs/hlds.exe",
             L"cs/cstrike", L"cs/cstrike/dlls", L"cs/cstrike/dlls/mp.dll", L"cs/swds.dll"})
        Require(Exists(root / suffix), "Missing dedicated server files.");
}

inline void PrivateDirectory(const fs::path& folder)
{
    Handle token;
    Require(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token.value), "Cannot read the server account.");
    DWORD bytes{};
    GetTokenInformation(token.value, TokenUser, nullptr, 0, &bytes);
    std::vector<BYTE> user(bytes);
    Require(bytes && GetTokenInformation(token.value, TokenUser, user.data(), bytes, &bytes),
        "Cannot resolve the server account.");
    Local sid, acl;
    Require(ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid,
        reinterpret_cast<LPWSTR*>(&sid.value)), "Cannot identify the server account.");
    const std::wstring sddl = std::wstring(L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;") +
        static_cast<LPCWSTR>(sid.value) + L")";
    Require(ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1,
        &acl.value, nullptr), "Cannot protect the private folder.");
    SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), acl.value, FALSE};
    Require(CreateDirectoryW(folder.c_str(), &attributes), "Cannot create the private folder.");
}

inline void SaveNew(const fs::path& path, std::string_view content)
{
    Handle f(CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr));
    DWORD count{};
    Require(f.value != INVALID_HANDLE_VALUE && WriteFile(f.value, content.data(),
        static_cast<DWORD>(content.size()), &count, nullptr) && count == content.size() &&
        FlushFileBuffers(f.value), "Cannot save a private file. Existing files were not replaced.");
}

inline std::string Load(const fs::path& path)
{
    Handle f(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
        OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    Require(f.value != INVALID_HANDLE_VALUE && GetFileInformationByHandle(f.value, &info) &&
        !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
        info.nNumberOfLinks == 1 && info.nFileSizeHigh == 0 && info.nFileSizeLow && info.nFileSizeLow <= 4096,
        "Missing, shared or invalid setup record. Keep the original private folder.");
    std::string data(info.nFileSizeLow, '\0');
    DWORD count{};
    Require(ReadFile(f.value, data.data(), info.nFileSizeLow, &count, nullptr) &&
        count == info.nFileSizeLow, "Cannot read the setup record.");
    return data;
}

inline std::string RandomHex()
{
    std::array<UCHAR, 32> random{};
    Require(BCryptGenRandom(nullptr, random.data(), static_cast<ULONG>(random.size()),
        BCRYPT_USE_SYSTEM_PREFERRED_RNG) >= 0, "System random source unavailable.");
    constexpr char digits[] = "0123456789abcdef";
    std::string result;
    result.reserve(random.size() * 2);
    for (const auto b : random) { result += digits[b >> 4]; result += digits[b & 15]; }
    SecureZeroMemory(random.data(), random.size());
    return result;
}

inline void ReadPassword(Secret& password)
{
    const auto input = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode{};
    Require(GetConsoleMode(input, &mode) && SetConsoleMode(input, (mode | ENABLE_LINE_INPUT) & ~ENABLE_ECHO_INPUT),
        "Open Install-Coins.cmd in the local server console to enter the administrator password.");
    struct Restore
    {
        HANDLE input;
        DWORD mode;
        wchar_t value[1024]{};
        ~Restore() { SetConsoleMode(input, mode); SecureZeroMemory(value, sizeof(value)); }
    } prompt{input, mode};
    std::fputs("Local PostgreSQL administrator password (hidden): ", stdout);
    std::fflush(stdout);
    DWORD used{};
    const bool ok = ReadConsoleW(input, prompt.value, 1023, &used, nullptr) != FALSE;
    std::puts("");
    Require(ok && used && prompt.value[used-1] == L'\n', "No complete password was entered.");
    while (used && (prompt.value[used-1] == L'\n' || prompt.value[used-1] == L'\r')) --used;
    const auto size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, prompt.value, used, nullptr, 0, nullptr, nullptr);
    Require(size > 0, "The database password cannot be empty.");
    password.text.resize(size);
    Require(WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, prompt.value, used,
        password.text.data(), size, nullptr, nullptr) == size, "Cannot read the password.");
}
}
