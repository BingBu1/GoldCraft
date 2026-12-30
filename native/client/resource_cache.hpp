// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "goldcraft/resource_sync.hpp"
#include <memory>
#include <array>
#include <compare>
#include <span>
#include <string>
#include <vector>

namespace goldcraft::resource_cache {
// Independent OS file position and read lease. No engine calls are permitted
// on worker threads. The range may be one entry inside a PAK.
class SourceFile {
public:
    using Stamp = std::array<std::uint64_t, 13>;
    static std::unique_ptr<SourceFile> Reopen(void* handle, std::uint64_t offset, std::uint32_t size);
    ~SourceFile();
    SourceFile(const SourceFile&) = delete;
    SourceFile& operator=(const SourceFile&) = delete;
    const Stamp& Identity() const { return stamp_; }
    bool HasStableIdentity() const { return stamp_.back() != 0; }
    // A persisted digest additionally requires the same active NTFS journal
    // and the actual open file's last update sequence. Zero disables reuse.
    struct Revision {
        std::uint64_t journal{}, usn{};
        bool operator==(const Revision&) const = default;
    };
    Revision Change() const noexcept;
    bool Unchanged() const;
    bool ReadAt(std::uint32_t offset, std::span<std::uint8_t> output);
private:
    SourceFile(void* handle, std::uint64_t offset, std::uint32_t size);
    friend class PendingSource;
    friend std::unique_ptr<SourceFile> OpenCandidate(const std::string& path, std::uint32_t size);
    static bool Inspect(void* handle, std::uint64_t offset, std::uint32_t size, Stamp& stamp);
    void* handle_{};
    std::uint64_t offset_{};
    std::uint32_t size_{};
    Stamp stamp_{};
};
// Main thread only: a second reference to the engine's own open file. It has
// neither an independent position nor a lease. Lease() converts it on any
// thread, after the engine has closed its handle, so the reopen and identity
// queries (about 0.1 ms a file) leave the paused admission thread.
class PendingSource {
public:
    static std::unique_ptr<PendingSource> Duplicate(void* handle, std::uint64_t offset, std::uint32_t size);
    ~PendingSource();
    PendingSource(const PendingSource&) = delete;
    PendingSource& operator=(const PendingSource&) = delete;
    std::unique_ptr<SourceFile> Lease() const;
    // Check the actual newly resolved handle against an uninterrupted read lease.
    bool Matches(const SourceFile& lease) const;
private:
    PendingSource(void* handle, std::uint64_t offset, std::uint32_t size);
    void* handle_{};
    std::uint64_t offset_{};
    std::uint32_t size_{};
};
struct VerifiedFile {
    SourceFile::Stamp stamp{};
    SourceFile::Revision revision{};
    resource_sync::Digest digest{};
    bool operator==(const VerifiedFile&) const = default;
};
using VerifiedFiles = std::vector<VerifiedFile>;
inline constexpr std::size_t MaxVerified = 16384;

// These paths belong to the updater. Original GAME files and PAKs are never
// opened for writing; a new body is committed as an independent file.
class Cache {
public:
    enum class Layout { gameDownload, shortName, flatSha, nestedSha };
    explicit Cache(std::string root, std::string previousRoot = {}, std::string downloadRoot = {});
    const std::string& Root() const;
    const std::string& PreviousRoot() const { return previousRoot_; }
    const std::string& DownloadRoot() const { return downloadRoot_; }
    std::string Path(const std::string& name, const resource_sync::Entry& expected) const;
    std::vector<std::string> OtherSlots(const std::string& primary) const;
    std::unique_ptr<SourceFile> Open(const std::string& name, const resource_sync::Entry& expected,
                                     Layout layout, std::string& path) const;
    static bool DirectPath(const std::string& path) noexcept;
    // Called with a worker's verified, write-denying lease on a downloaded or legacy file.
    std::string EnginePath(const std::string& name, const resource_sync::Entry& expected,
                           std::string verifiedPath, SourceFile& source) const;
    bool Store(const std::string& name, const resource_sync::Entry& expected,
               std::span<const std::uint8_t> bytes, std::string* storedPath = nullptr);
    // A compact hint for the last committed manifest. Contents are never
    // accepted as proof of a VFS winner. Only the background catalog thread
    // reads or replaces the file.
    std::vector<std::uint8_t> ReadCatalog() const;
    void WriteCatalog(std::span<const std::uint8_t> bytes) const;
    // Optional, user-protected records, independent of the GCI2 layout hint.
    // Only the background catalog owner reads or writes these.
    VerifiedFiles ReadVerified() const;
    bool WriteVerified(std::span<const VerifiedFile> files) const;
    const std::string& Error() const;
private:
    std::string root_, previousRoot_, downloadRoot_, error_;
};

// Opens an existing cache candidate under ordinary directories.
std::unique_ptr<SourceFile> OpenCandidate(const std::string& path, std::uint32_t size);

class Hash {
public:
    Hash();
    ~Hash();
    Hash(const Hash&) = delete;
    Hash& operator=(const Hash&) = delete;
    void Update(std::span<const std::uint8_t> bytes);
    resource_sync::Digest Finish();
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
