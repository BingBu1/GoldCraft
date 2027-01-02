// SPDX-License-Identifier: GPL-3.0-or-later
// Offline conversion. The embedded catalog is generated from a tested model pair.
// No cache index is edited. The engine verifies each candidate at admission.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <array>
#include "character_compact.hpp"
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "user32.lib")

namespace {
namespace fs = std::filesystem;
using namespace csol::character_compact;
struct Record {
    unsigned number, oldSize, newSize;
    std::string_view oldHash, newHash;
};
constexpr Record catalog[] = {
#include "character_catalog.inc"
};
using Path = fs::path;

class File {
public:
    HANDLE h;
    File(const Path& name, DWORD access, DWORD creation = OPEN_EXISTING, DWORD flags = 0)
        : h(CreateFileW(name.c_str(), access, FILE_SHARE_READ, nullptr, creation,
                        flags | FILE_FLAG_OPEN_REPARSE_POINT, nullptr)) {}
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    ~File() { if (valid()) CloseHandle(h); }
    bool valid() const { return h != INVALID_HANDLE_VALUE; }
    BY_HANDLE_FILE_INFORMATION info() const {
        BY_HANDLE_FILE_INFORMATION data{};
        Require(valid() && GetFileInformationByHandle(h, &data) &&
                !(data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT), "Unsafe or inaccessible path");
        return data;
    }
};

// Pin directories so a mount point cannot redirect a write mid-conversion.
struct Directory {
    std::vector<std::unique_ptr<File>> pins;
    bool open(const Path& path) {
        Path current = path.root_path();
        for (const auto& part : path.relative_path()) {
            Require(part != L".." && part != L".", "Invalid directory component");
            current /= part;
            auto f = std::make_unique<File>(current, FILE_READ_ATTRIBUTES, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS);
            if (!f->valid() && (GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND))
                return false;
            Require((f->info().dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0, "Expected a directory");
            pins.push_back(std::move(f));
        }
        return true;
    }
};

std::string Hash(Bytes data) {
    std::array<UCHAR, 32> result{};
    Require(BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0,
             reinterpret_cast<PUCHAR>(const_cast<std::byte*>(data.data())), ULONG(data.size()),
             result.data(), ULONG(result.size())) == 0, "SHA-256 failed");
    constexpr char hex[] = "0123456789abcdef";
    std::string out;
    out.reserve(64);
    for (auto b : result) {
        out.push_back(hex[b >> 4]);
        out.push_back(hex[b & 15]);
    }
    return out;
}

bool Matches(File& file, DWORD expected, std::string_view hash, Buffer& data) {
    if (!file.valid()) return false;
    const auto info = file.info();
    if ((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || info.nFileSizeHigh || info.nFileSizeLow != expected)
        return false;
    data.resize(expected);
    DWORD n = 0;
    Require(SetFilePointerEx(file.h, {}, nullptr, FILE_BEGIN) &&
            ReadFile(file.h, data.data(), expected, &n, nullptr) && n == expected, "Read failed");
    return Hash(data) == hash;
}

void Retire(File& file) {
    FILE_DISPOSITION_INFO remove{TRUE};
    Require(file.info().nNumberOfLinks == 1 && SetFileInformationByHandle(file.h, FileDispositionInfo,
             &remove, sizeof(remove)), "Could not remove old cache file");
}

void Publish(const Path& target, const Buffer& data, const Record& r) {
    Path temp = target;
    temp += L".tmp-" + std::to_wstring(GetCurrentProcessId());
    File file(temp, GENERIC_READ | GENERIC_WRITE | DELETE, CREATE_NEW);
    Require(file.valid(), "Cannot create temporary output");
    try {
        DWORD n = 0;
        Buffer check;
        Require(WriteFile(file.h, data.data(), r.newSize, &n, nullptr) && n == r.newSize &&
                FlushFileBuffers(file.h) && Matches(file, r.newSize, r.newHash, check), "Output verification failed");
        // No replacement, even on a race with another converter or the game.
        const auto& name = target.native();
        const auto length = DWORD(name.size() * sizeof(wchar_t));
        std::vector<std::uint64_t> storage((sizeof(FILE_RENAME_INFO) + length + 7) / 8);
        auto* info = reinterpret_cast<FILE_RENAME_INFO*>(storage.data());
        info->FileNameLength = length;
        std::memcpy(info->FileName, name.data(), length);
        Require(SetFileInformationByHandle(file.h, FileRenameInfo, info, DWORD(storage.size()*8)) != 0,
                "Unable to publish verified model");
    } catch (...) {
        Retire(file);
        throw;
    }
}

enum class Mode { plan, copy, upgrade };
struct Stats {
    unsigned ready{}, converted{}, missing{}, conflicts{}, pruned{};
    std::uint64_t written{}, removed{};
};
Path Short(std::string_view hash) { return std::string(hash.substr(0, 8)) + ".mdl"; }

void Process(const Path& root, const Record& r, Mode mode, Stats& stats) {
    const auto cache = root / "gcr";
    const auto dest = cache / Short(r.newHash);
    const auto id = "csol" + std::to_string(r.number);
    const auto relative = Path("models/player") / id / (id + ".mdl");
    const auto legacy = root / "goldcraft-resource-cache/objects";
    const std::array sources = {cache / Short(r.oldHash), root/"cstrike_downloads"/relative,
                                legacy/(std::string(r.oldHash)+".mdl"), legacy/r.oldHash/relative};
    Buffer data;
    const bool upgrade = mode == Mode::upgrade;
    File current(dest, GENERIC_READ);
    const bool present = current.valid();
    if (present) {
        Require(Matches(current, r.newSize, r.newHash, data), "Occupied target has different contents");
        if (!upgrade) { ++stats.ready; return; }
    } else {
        const auto error = GetLastError();
        Require(error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND, "Cannot inspect output slot");
    }
    bool found = false;
    for (size_t i = 0; i < sources.size(); ++i) {
        const auto& path = sources[i];
        Directory dirs;
        if (!dirs.open(path.parent_path())) continue;
        const bool replace = upgrade && i < 2;
        File file(path, GENERIC_READ | (replace ? DELETE : 0));
        if (!file.valid()) {
            const auto err = GetLastError();
            Require(err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND, "Old model is in use");
            continue;
        }
        if (!Matches(file, r.oldSize, r.oldHash, data)) { found = true; continue; }
        if (!present) {
            if (mode != Mode::plan) {
                const auto result = Compact(data, csol::SequenceReadPolicy::AllowUnsupportedTracks);
                Require(result.size() == r.newSize && Hash(result) == r.newHash, "Model differs from catalog");
                Publish(dest, result, r);
            }
            ++stats.converted;
            stats.written += r.newSize;
        } else ++stats.ready;
        if (replace && file.info().nNumberOfLinks == 1) {
            // Only retire this locked file after the new name has been independently read back.
            File check(dest, GENERIC_READ);
            Require(Matches(check, r.newSize, r.newHash, data), "New object was not committed");
            Retire(file);
            ++stats.pruned;
            stats.removed += r.oldSize;
        }
        return;
    }
    if (present) ++stats.ready;
    else if (found) ++stats.conflicts;
    else ++stats.missing;
}
const wchar_t* title = L"大灾变人物模型精简";
} // namespace

int wmain(int argc, wchar_t** argv) {
    const bool interactive = argc == 1;
    try {
        if (!interactive && argc != 3)
            throw std::runtime_error("Usage: CharacterCache [--plan|--copy|--upgrade] HALF_LIFE_ROOT");
        auto mode = Mode::plan;
        if (!interactive) {
            const std::wstring_view arg(argv[1]);
            if (arg == L"--upgrade") mode = Mode::upgrade;
            else if (arg == L"--copy") mode = Mode::copy;
            else Require(arg == L"--plan", "Invalid mode");
        }
        const auto root = fs::absolute(interactive ? Path(argv[0]).parent_path() : Path(argv[2])).lexically_normal();
        Require(root.root_name().native().size() == 2 && root != root.root_path(), "Use a local game directory");
        Directory guard, gcr;
        Require(guard.open(root) && fs::is_regular_file(root/"hl.exe") && fs::is_directory(root/"cstrike"),
                "Place the program in the game folder next to hl.exe");
        if (interactive) {
            const auto answer = MessageBoxW(nullptr, L"请先退出游戏，并确认服务器已启用精简版人物。旧版服务器会重新下载原模型。\n\n"
                L"选“是”转换并清理校验通过的旧人物缓存。\n选“否”转换并保留旧文件，额外占用约 800 MB。\n选“取消”退出。",
                title, MB_YESNOCANCEL | MB_ICONQUESTION | MB_DEFBUTTON3);
            if (answer != IDYES && answer != IDNO) return 0;
            mode = answer == IDYES ? Mode::upgrade : Mode::copy;
        }
        if (mode != Mode::plan) fs::create_directory(root/"gcr");
        Require(gcr.open(root/"gcr") || mode == Mode::plan, "Cannot open the local cache");
        Stats stats;
        unsigned n = 0;
        for (const auto& row : catalog) {
            try { Process(root, row, mode, stats); }
            catch (const std::exception& e) {
                ++stats.conflicts;
                std::cerr << "csol" << row.number << ": " << e.what() << '\n';
            }
            if (++n % 10 == 0) std::cout << n << "/" << std::size(catalog) << '\n' << std::flush;
        }
        std::cout << "ready=" << stats.ready << " converted=" << stats.converted << " missing=" << stats.missing
                  << " conflicts=" << stats.conflicts << " pruned=" << stats.pruned << " bytes=" << stats.written
                  << " removed=" << stats.removed << '\n';
        if (interactive) {
            auto text = L"本次转换 " + std::to_wstring(stats.converted) + L" 个，已有 " + std::to_wstring(stats.ready) +
                L" 个，清理旧缓存 " + std::to_wstring(stats.pruned) + L" 个。\n缺少 " + std::to_wstring(stats.missing) +
                L" 个，跳过或失败 " + std::to_wstring(stats.conflicts) + L" 个。";
            if (stats.missing || stats.conflicts) text += L"\n进服时会校验并按需补齐缺件。";
            MessageBoxW(nullptr, text.c_str(), title, MB_OK | (stats.conflicts ? MB_ICONWARNING : MB_ICONINFORMATION));
        }
        return stats.conflicts ? 2 : (stats.missing ? 3 : 0);
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        if (interactive) MessageBoxW(nullptr, L"请把工具放到含 hl.exe 的游戏目录，退出游戏后重试。", title, MB_OK | MB_ICONERROR);
        return 1;
    }
}
