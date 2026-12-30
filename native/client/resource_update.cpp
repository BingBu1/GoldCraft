// SPDX-License-Identifier: GPL-3.0-or-later
#include "resource_update.hpp"
#include "resource_cache.hpp"
#include "resource_download.hpp"
#include "resource_overlay.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <iterator>
#include <map>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <stdexcept>

namespace goldcraft::resource_update {
namespace {
using Clock = std::chrono::steady_clock;
using resource_timing::Measure;
constexpr std::size_t ChunkSize = 256 * 1024;
// The pump runs once per host frame while admission is paused. Live samples
// of the earlier 12 ms slice measured one pump every 32-37 ms, so about 60%
// of the admission was spent outside it: 345 pumps and 4.8 s of work took
// 12.3 s. This is a measured host-frame interval, not a claim about how the
// engine paces frames. Use most of that interval; the dialog still redraws.
constexpr auto PumpBudget = std::chrono::milliseconds(30);
constexpr std::size_t InFlight = 32;
// A complete manifest match selects a single pass over the current VFS view.
// Disk state is advisory. A failed lookup or digest sends this same pass into
// repair, followed by a complete verification of the replacement mount.
using CatalogBytes = std::vector<std::uint8_t>;
using CatalogView = std::shared_ptr<const CatalogBytes>;
using ResourceIndex = std::map<std::string, std::size_t>;
enum class Probe : std::uint8_t { preliminary, finalOnly, inherited, cached, prepared };
bool Tentative(Probe probe) { return probe == Probe::inherited || probe == Probe::prepared; }
constexpr std::array<std::uint8_t, 4> CatalogHeader{'G','C','I',2};
// Previous overlay flag, name length, name, size and full digest. Never persist a path.
constexpr std::size_t RecordOverhead = 2 + 4 + resource_sync::Digest{}.size();
bool ValidCatalog(std::span<const std::uint8_t> bytes) {
    if (bytes.size() < CatalogHeader.size() ||
        !std::ranges::equal(bytes.first(CatalogHeader.size()), CatalogHeader)) return false;
    bytes = bytes.subspan(CatalogHeader.size());
    std::string_view previous;
    unsigned count{};
    while (!bytes.empty()) {
        if (++count > 16384 || bytes.size() < RecordOverhead || bytes[0] > 1 ||
            !bytes[1] || bytes.size() < RecordOverhead + bytes[1]) return false;
        const std::string_view name(reinterpret_cast<const char*>(bytes.data()+2), bytes[1]);
        if (name <= previous) return false;
        previous = name;
        bytes = bytes.subspan(RecordOverhead + name.size());
    }
    return true;
}
std::shared_ptr<CatalogBytes> EncodeCatalog(const ResourceIndex& index, const std::vector<Resource>& resources,
                                             std::vector<std::uint32_t>& flags) {
    auto bytes = std::make_shared<CatalogBytes>();
    bytes->reserve(4 + 72 * resources.size());
    bytes->insert(bytes->end(), CatalogHeader.begin(), CatalogHeader.end());
    flags.resize(resources.size());
    for (const auto& [name, i] : index) {
        const auto& entry = resources[i].expected;
        flags[i] = static_cast<std::uint32_t>(bytes->size());
        bytes->push_back(0);
        bytes->push_back(static_cast<std::uint8_t>(name.size()));
        bytes->insert(bytes->end(), name.begin(), name.end());
        for (unsigned shift = 0; shift < 32; shift += 8)
            bytes->push_back(static_cast<std::uint8_t>(entry.size >> shift));
        bytes->insert(bytes->end(), entry.sha256.begin(), entry.sha256.end());
    }
    return bytes;
}
using ProofBatch = std::shared_ptr<resource_cache::VerifiedFiles>;
// Written by the existing catalog worker, consumed once on the client frame.
// Paths describe candidates, never proof. The worker releases each lease
// before making a path available so a stalled server cannot tie up files.
struct Preparation {
    explicit Preparation(std::uint64_t value) : connection(value) {}
    const std::uint64_t connection;
    std::atomic<bool> cancelled{}, done{};
    std::mutex mutex;
    CatalogView view;
    resource_overlay::Paths paths;
};
using PreparationPtr = std::shared_ptr<Preparation>;
class ManifestCatalog {
public:
    explicit ManifestCatalog(const resource_cache::Cache& cache) : cache_(cache), thread_([this] { Run(); }) {}
    ~ManifestCatalog() {
        { std::lock_guard lock(mutex_); stopping_ = true; }
        wake_.notify_one();
        thread_.join();
    }
    void Request(const PreparationPtr& request) {
        { std::lock_guard lock(mutex_); requested_ = request; }
        wake_.notify_one();
    }
    // Merge once. A missing previous overlay means a reconnect can benefit
    // from checking the old overrides before the complete final VFS pass.
    bool Plan(const CatalogView& view, const ResourceIndex& index, const resource_overlay::Paths& bindings,
              std::vector<Probe>& deferred, const PreparationPtr& request, resource_overlay::Paths& candidates) {
        CatalogView previous;
        bool committed;
        { std::lock_guard lock(mutex_); previous = current_; committed = committed_; }
        if (!previous) return false;
        if (*previous == *view) return true;
        if (request) {
            std::lock_guard lock(request->mutex);
            if (request->view == previous) candidates.swap(request->paths);
        }
        constexpr auto header = CatalogHeader.size();
        auto old = std::span(*previous).subspan(header), wanted = std::span(*view).subspan(header);
        deferred.resize(index.size());
        bool missingBinding{};
        std::size_t matches{};
        for (const auto& [name, i] : index) {
            const auto required = wanted.first(RecordOverhead + name.size());
            wanted = wanted.subspan(required.size());
            while (!old.empty()) {
                const auto size = RecordOverhead + old[1];
                const std::string_view prior(reinterpret_cast<const char*>(old.data()+2), old[1]);
                if (prior > name) break;
                const auto candidate = old.first(size);
                old = old.subspan(size);
                if (prior < name) continue;
                if (std::ranges::equal(candidate.subspan(1), required.subspan(1))) {
                    ++matches;
                    if (!bindings.contains(name)) {
                        if (candidate.front()) {
                            missingBinding = true;
                            deferred[i] = candidates.contains(name) ? Probe::prepared : Probe::cached;
                        } else deferred[i] = Probe::finalOnly;
                    } else if (committed && candidate.front()) deferred[i] = Probe::inherited;
                }
                break;
            }
        }
        if (!committed && !missingBinding) deferred.clear();
        return !missingBinding && matches == index.size();
    }
    bool Verified(const resource_cache::SourceFile::Stamp& stamp,
                  const resource_cache::SourceFile::Revision& revision,
                  const resource_sync::Digest& digest) {
        std::lock_guard lock(mutex_);
        if (!verified_) return false;
        const auto row = std::ranges::lower_bound(*verified_, stamp, {}, &resource_cache::VerifiedFile::stamp);
        return row != verified_->end() && row->stamp == stamp && row->revision == revision && row->digest == digest;
    }
    void Commit(const CatalogView& view, ProofBatch files) {
        std::lock_guard lock(mutex_);
        committed_ = true;
        if (!current_ || *current_ != *view) current_ = pending_ = view;
        // Even with an unchanged manifest, a repaired file gets a new identity.
        pendingFiles_ = std::move(files);
        wake_.notify_one();
    }
private:
    void Locate(const PreparationPtr& request, const CatalogView& snapshot) {
        if (!snapshot || !verified_ || verified_->empty() || request->cancelled) return;
        {
            std::lock_guard lock(request->mutex);
            request->view = snapshot;
        }
        // GCI2 is only a layout hint. Never read a path from it, promote
        // long legacy paths, hash bodies, or publish anything here.
        using Layout = resource_cache::Cache::Layout;
        auto tail = std::span(*snapshot).subspan(CatalogHeader.size());
        while (!tail.empty() && !request->cancelled) {
            const auto record = tail.first(RecordOverhead + tail[1]);
            tail = tail.subspan(record.size());
            if (!record.front()) continue;
            std::string name(reinterpret_cast<const char*>(record.data()+2), record[1]);
            if (!resource_overlay::SafeName(name)) continue;
            resource_sync::Entry expected{};
            expected.required = true;
            const auto identity = record.subspan(2 + name.size());
            for (unsigned i = 0; i != 4; ++i) expected.size |= std::uint32_t(identity[i]) << (8*i);
            if (!expected.size || expected.size > resource_sync::max_file_size) continue;
            std::ranges::copy(identity.subspan(4), expected.sha256.begin());
            for (const auto layout : {Layout::shortName, Layout::nestedSha, Layout::flatSha}) {
                if (request->cancelled) return;
                if (layout != Layout::shortName && cache_.PreviousRoot() == cache_.Root()) break;
                std::string path;
                auto file = cache_.Open(name, expected, layout, path);
                if (!file) continue;
                // A changed/colliding object needs the complete normal probe.
                const auto revision = file->Change();
                if (!revision.usn || !resource_cache::Cache::DirectPath(path) ||
                    !Verified(file->Identity(), revision, expected.sha256) || !file->Unchanged()) break;
                file.reset();
                std::lock_guard lock(request->mutex);
                if (!request->cancelled) request->paths.emplace(std::move(name), std::move(path));
                break;
            }
        }
    }
    void Run() {
        CatalogView initial;
        try {
            auto bytes = cache_.ReadCatalog();
            if (ValidCatalog(bytes)) initial = std::make_shared<CatalogBytes>(std::move(bytes));
        }
        catch (const std::exception&) { /* A missing hint selects ordinary verification. */ }
        ProofBatch previous;
        try { previous = std::make_shared<resource_cache::VerifiedFiles>(cache_.ReadVerified()); }
        catch (const std::exception&) { /* No memo. Read and hash the leased body instead. */ }
        std::unique_lock lock(mutex_);
        if (!current_) current_ = std::move(initial);
        verified_ = previous;
        for (;;) {
            wake_.wait(lock, [&] { return stopping_ || pending_ || pendingFiles_ || requested_; });
            if (!pending_ && !pendingFiles_) {
                if (stopping_) return;
                auto request = std::move(requested_);
                const auto snapshot = current_;
                lock.unlock();
                try { Locate(request, snapshot); }
                catch (...) { /* Ordinary verification handles every missing hint. */ }
                request->done.store(true, std::memory_order_release);
                request.reset();
                lock.lock();
                continue;
            }
            auto view = std::move(pending_);
            auto files = std::move(pendingFiles_);
            lock.unlock();
            try { if (view) cache_.WriteCatalog(*view); }
            catch (const std::exception&) { /* The layout hint is optional. */ }
            try {
                if (files) {
                    std::erase_if(*files, [](const auto& file) { return !file.revision.usn; });
                    std::ranges::sort(*files, {}, &resource_cache::VerifiedFile::stamp);
                    files->erase(std::unique(files->begin(), files->end()), files->end());
                    // Keep committed winners from other maps as long as the
                    // combined history fits. A newer revision always wins an
                    // equal stamp. At capacity retain just the current view.
                    if (previous && !files->empty() && *files != *previous &&
                        files->size() < resource_cache::MaxVerified) {
                        resource_cache::VerifiedFiles combined;
                        combined.reserve(files->size() + previous->size());
                        std::ranges::set_union(*files, *previous, std::back_inserter(combined), {},
                            &resource_cache::VerifiedFile::stamp, &resource_cache::VerifiedFile::stamp);
                        if (combined.size() <= resource_cache::MaxVerified) *files = std::move(combined);
                    }
                    // Repeated admissions of the same view need no disk write.
                    if ((!previous || *files != *previous) && cache_.WriteVerified(*files))
                        previous = std::move(files);
                }
            } catch (const std::exception&) { /* Never fail admission over a performance hint. */ }
            lock.lock();
            verified_ = previous;
        }
    }
    const resource_cache::Cache& cache_;
    std::mutex mutex_;
    std::condition_variable wake_;
    CatalogView current_, pending_;
    ProofBatch verified_, pendingFiles_;
    PreparationPtr requested_;
    bool stopping_{}, committed_{};
    std::thread thread_;
};
class HashPool {
public:
    struct Job {
        // The worker obtains the source itself (plain Win32, no engine):
        // from the engine's duplicated VFS winner, or a content cache object.
        std::unique_ptr<resource_cache::PendingSource> pending;
        std::unique_ptr<resource_cache::SourceFile> source;
        std::shared_ptr<resource_overlay::MountPlan> mount;
        std::size_t lane{};
        const resource_cache::Cache* cache{};
        std::string name, cachePath;
        resource_sync::Entry expected{};
        resource_sync::Digest digest{};
        std::uint32_t size{};
        std::uint64_t bytes{};
        resource_cache::SourceFile::Revision revision{};
        bool success{}, reused{}, leased{}, hinted{}, persisted{};
        Profile profile;
        std::atomic<bool> cancelled{}, done{};
    };
    explicit HashPool(ManifestCatalog& catalog) : catalog_(catalog) {
        const auto workers = std::clamp(std::thread::hardware_concurrency() / 2, 4u, 8u);
        for (unsigned i = 0; i < workers; ++i) threads_.emplace_back([this](std::stop_token stop) { Run(stop); });
    }
    ~HashPool() {
        for (auto& thread : threads_) thread.request_stop();
        ready_.notify_all();
        // Join before destroying the queue, cache or mutex.
        threads_.clear();
    }
    std::shared_ptr<Job> Submit(std::unique_ptr<resource_cache::PendingSource> pending,
                                const resource_sync::Entry& expected,
                                std::unique_ptr<resource_cache::SourceFile>& verifiedLease) {
        auto job = std::make_shared<Job>();
        job->pending = std::move(pending);
        job->expected = expected;
        job->size = expected.size;
        std::lock_guard lock(mutex_);
        if (identities_.size() >= 64) return {};
        job->source = std::move(verifiedLease);
        identities_.push_back(job); ready_.notify_one(); return job;
    }
    // Bounded by the manifest: at most one per resource of the live session.
    // A cache object can cost milliseconds; an identity about 0.1 ms. Workers
    // take identities first so a burst of wrong files cannot stall the VFS pass.
    std::shared_ptr<Job> SubmitCache(const resource_cache::Cache& cache, const std::string& name,
                                     const resource_sync::Entry& expected,
                                     std::unique_ptr<resource_cache::PendingSource> underlying,
                                     bool hinted = false) {
        auto job = std::make_shared<Job>();
        job->pending = std::move(underlying);
        job->hinted = hinted;
        job->cache = &cache; job->name = name; job->expected = expected; job->size = expected.size;
        std::lock_guard lock(mutex_);
        objects_.push_back(job); ready_.notify_one(); return job;
    }
    using MountJobs = std::array<std::shared_ptr<Job>, resource_overlay::MountLanes>;
    bool SubmitMount(const std::shared_ptr<resource_overlay::MountPlan>& plan, MountJobs& jobs) {
        std::lock_guard lock(mutex_);
        if (identities_.size() + jobs.size() > 64) return false;
        for (std::size_t lane = 0; lane < jobs.size(); ++lane) {
            auto& job = jobs[lane];
            job = std::make_shared<Job>();
            job->mount = plan;
            job->lane = lane;
            identities_.push_back(job);
        }
        ready_.notify_all();
        return true;
    }
    std::uint64_t Completions() { std::lock_guard lock(mutex_); return completions_; }
    // Sleeps the paused admission thread inside its slice instead of
    // returning to the next host frame while workers sit idle.
    bool Wait(std::uint64_t seen, Clock::time_point deadline) {
        std::unique_lock lock(mutex_);
        return finished_.wait_until(lock, deadline, [&] { return completions_ != seen; });
    }
private:
    void Verify(Job& job, std::span<std::uint8_t> buffer, std::stop_token stop) {
        if (job.cancelled || stop.stop_requested()) return;
        if (job.mount) {
            job.success = resource_overlay::CheckMountPaths(*job.mount, job.lane, job.cancelled);
            return;
        }
        if (job.cache) {
            using Layout = resource_cache::Cache::Layout;
            const auto matches = [&] {
                job.success = false;
                if (!job.source) return false;
                VerifySource(job, buffer, stop, true);
                if (job.success && job.digest == job.expected.sha256) return true;
                job.source.reset();
                job.success = false;
                return false;
            };
            // GCI2 records only that an override was used. Reconstruct
            // candidates from this manifest, never from a persisted path.
            // Older installations can have most bytes under objects/SHA/name.
            if (job.hinted) {
                for (auto layout : {Layout::shortName, Layout::nestedSha, Layout::flatSha}) {
                    if (layout != Layout::shortName && job.cache->PreviousRoot() == job.cache->Root()) break;
                    if (job.cancelled || stop.stop_requested()) return;
                    job.source = Measure(job.profile.cacheOpen, [&] {
                        return job.cache->Open(job.name, job.expected, layout, job.cachePath);
                    });
                    if (matches()) {
                        if (layout != Layout::shortName)
                            job.cachePath = job.cache->EnginePath(job.name, job.expected, std::move(job.cachePath), *job.source);
                        break;
                    }
                }
                return;
            }
            // A different server may want the original GAME/PAK that a prior
            // binding currently hides. A match needs no replacement binding.
            if (job.pending) {
                job.source = Measure(job.profile.leaseOpen, [&] { return job.pending->Lease(); });
                job.pending.reset();
                if (matches()) return;
            }
            for (const auto layout : {Layout::gameDownload, Layout::shortName, Layout::flatSha, Layout::nestedSha}) {
                if (layout == Layout::gameDownload && job.cache->DownloadRoot().empty()) continue;
                if (job.cancelled || stop.stop_requested()) return;
                job.source = Measure(job.profile.cacheOpen, [&] {
                    return job.cache->Open(job.name, job.expected, layout, job.cachePath);
                });
                if (matches()) {
                    if (layout != Layout::shortName)
                        job.cachePath = job.cache->EnginePath(job.name, job.expected, std::move(job.cachePath), *job.source);
                    return;
                }
            }
            const auto primary = job.cache->Path(job.name, job.expected);
            for (const auto& path : job.cache->OtherSlots(primary)) {
                if (job.cancelled || stop.stop_requested()) return;
                job.source = Measure(job.profile.cacheOpen, [&] {
                    return resource_cache::OpenCandidate(path, job.expected.size);
                });
                if (matches()) { job.cachePath = path; return; }
            }
            return;
        }
        // A rejected lease match can include missing or ambiguous file IDs.
        const bool useDigestCache = !job.source;
        if (job.source && Measure(job.profile.leaseCheck, [&] { return job.pending->Matches(*job.source); })) {
            if (job.cancelled || stop.stop_requested()) return;
            job.digest = job.expected.sha256;
            job.reused = job.leased = job.success = true;
            return;
        }
        job.source = Measure(job.profile.leaseOpen, [&] { return job.pending->Lease(); });
        VerifySource(job, buffer, stop, useDigestCache);
    }
    void VerifySource(Job& job, std::span<std::uint8_t> buffer, std::stop_token stop, bool useDigestCache) {
        if (!job.source || job.cancelled || stop.stop_requested()) return;
        job.reused = job.persisted = false;
        job.revision = {};
        const auto stamp = job.source->Identity();
        useDigestCache = useDigestCache && job.source->HasStableIdentity();
        if (useDigestCache) {
            std::lock_guard lock(mutex_);
            if (const auto found = digests_.find(stamp); found != digests_.end()) {
                job.digest = found->second.digest;
                job.revision = found->second.revision;
                job.reused = true;
            }
        }
        if (!job.reused && job.source->HasStableIdentity()) {
            job.revision = Measure(job.profile.version, [&] { return job.source->Change(); });
            if (useDigestCache && job.revision.usn && catalog_.Verified(stamp, job.revision, job.expected.sha256)) {
                job.digest = job.expected.sha256;
                job.reused = job.persisted = true;
            }
        }
        std::uint32_t offset = 0;
        if (!job.reused) {
            resource_cache::Hash hash;
            while (offset < job.size) {
                if (job.cancelled || stop.stop_requested()) break;
                const auto count = std::min<std::size_t>(buffer.size(), job.size - offset);
                auto span = buffer.first(count);
                if (!Measure(job.profile.readAt, [&] { return job.source->ReadAt(offset, span); })) break;
                Measure(job.profile.hashUpdate, [&] { hash.Update(span); });
                offset += std::uint32_t(count);
                job.bytes += count;
            }
            if (offset == job.size)
                job.digest = Measure(job.profile.hashFinish, [&] { return hash.Finish(); });
        }
        job.success = !job.cancelled && !stop.stop_requested() &&
            (job.reused || offset == job.size) && Measure(job.profile.unchanged, [&] { return job.source->Unchanged(); });
        if (job.success && useDigestCache && (!job.reused || job.persisted)) {
            std::lock_guard lock(mutex_);
            if (digests_.size() >= 32768) digests_.clear();
            digests_[stamp] = {job.digest, job.revision};
        }
    }
    void Run(std::stop_token stop) {
        std::array<std::uint8_t, ChunkSize> buffer{};
        for (;;) {
            std::shared_ptr<Job> job;
            {
                std::unique_lock lock(mutex_);
                ready_.wait(lock, stop, [this] { return !identities_.empty() || !objects_.empty(); });
                if (stop.stop_requested()) return;
                auto& queue = identities_.empty() ? objects_ : identities_;
                job = std::move(queue.front()); queue.pop_front();
            }
            try { Verify(*job, buffer, stop); }
            catch (...) { job->success = false; }
            // A proven source keeps its read lease for the final pass.
            job->pending.reset();
            if (!job->success) job->source.reset();
            job->done.store(true, std::memory_order_release);
            { std::lock_guard lock(mutex_); ++completions_; }
            finished_.notify_all();
        }
    }
    std::mutex mutex_;
    std::condition_variable_any ready_;
    std::condition_variable finished_;
    std::uint64_t completions_{};
    std::deque<std::shared_ptr<Job>> identities_, objects_;
    struct DigestRecord {
        resource_sync::Digest digest;
        resource_cache::SourceFile::Revision revision;
    };
    ManifestCatalog& catalog_;
    std::map<resource_cache::SourceFile::Stamp, DigestRecord> digests_;
    std::vector<std::jthread> threads_;
};
std::string Lower(std::string value) {
    for (auto& c : value) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return value;
}
std::string UrlPath(const std::string& name) {
    constexpr char hex[] = "0123456789ABCDEF";
    std::string value;
    for (unsigned char c : name) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == '/' || c == '_' || c == '-' || c == '.') value += char(c);
        else { value += '%'; value += hex[c >> 4]; value += hex[c & 15]; }
    }
    return value;
}
}
struct Session::Impl {
    resource_cache::Cache cache;
    ManifestCatalog catalog{cache};
    PreparationPtr preparation;
    std::shared_ptr<CatalogBytes> manifest;
    std::vector<std::uint32_t> bindingFlags;
    bool checkingCurrentView{};
    std::vector<Probe> deferred;
    bool repairDeferred{}, retryBindings{};
    resource_download::Worker worker;
    std::vector<Resource> resources;
    resource_overlay::Paths mounted;
    resource_overlay::Snapshot previous;
    std::vector<std::string> changed;
    bool transaction{};
    std::vector<std::size_t> pending;
    struct Active { std::size_t index; std::shared_ptr<resource_download::Job> job; };
    std::vector<Active> active;
    Status status;
    Clock::time_point started{};
    std::string url;
    std::size_t cursor{}, nextPending{};
    ProofBatch verified;
    HashPool hashes{catalog};
    HashPool::MountJobs mountJobs{};
    std::shared_ptr<resource_overlay::MountPlan> mountPlan;
    Clock::time_point mountStarted{};
    struct Checking { std::size_t index; bool cache; std::shared_ptr<HashPool::Job> job; };
    std::vector<Checking> checking;
    std::vector<std::size_t> lookupRetries;
    // By resource index: the read lease (writers, renames and deletion denied)
    // under which the first pass proved that VFS winner's SHA.
    std::vector<std::unique_ptr<resource_cache::SourceFile>> leases;
    std::size_t carried{};
    bool remounted{};
    Impl(std::string root, std::string previousRoot, std::string downloadRoot)
        : cache(std::move(root), std::move(previousRoot), std::move(downloadRoot)) {}
    void ResetReader() {
        for (auto& job : mountJobs) {
            if (job) job->cancelled.store(true, std::memory_order_release);
            job.reset();
        }
        mountPlan.reset();
        for (auto& item : checking) item.job->cancelled.store(true, std::memory_order_release);
        checking.clear(); lookupRetries.clear(); leases.clear();
    }
    bool Rollback() {
        if (!transaction) return true;
        // Readers and jobs are closed by the caller before changing the mount.
        // An admission that never replaced the mount has nothing to restore.
        if (remounted && !resource_overlay::Restore(previous)) return false;
        transaction = remounted = false; previous = {}; return true;
    }
    bool Reset() {
        if (preparation) { preparation->cancelled = true; preparation.reset(); }
        worker.Cancel(); active.clear(); pending.clear(); mounted.clear(); ResetReader();
        if (!Rollback()) {
            status.phase = Phase::failed;
            status.error = std::string("Cannot restore previous resource overlay: ") + resource_overlay::Error();
            return false;
        }
        resources.clear(); status = {}; cursor = nextPending = carried = 0; url.clear();
        changed.clear(); manifest.reset(); verified.reset(); bindingFlags.clear(); checkingCurrentView = false;
        deferred.clear(); repairDeferred = retryBindings = false; return true;
    }
    void Fail(std::string reason) {
        ResetReader(); worker.Cancel(); active.clear();
        if (!Rollback()) reason += std::string("; cannot restore previous resource overlay: ") + resource_overlay::Error();
        status.phase = Phase::failed; status.error = std::move(reason);
    }
    std::unique_ptr<resource_cache::PendingSource> OpenSource(const Resource& resource, resource_overlay::Search search) {
        auto reader = Measure(status.profile.openReader, [&] { return resource_overlay::OpenReader(resource.name.c_str(), search); });
        auto source = Measure(status.profile.backgroundSource, [&] {
            return reader && reader->Size() == resource.expected.size ? reader->DeferredSource() : nullptr;
        });
        Measure(status.profile.closeReader, [&] { reader.reset(); });
        return source;
    }
    void Mismatch(std::size_t index, bool cached) {
        const auto& resource = resources[index];
        if (checkingCurrentView) {
            checkingCurrentView = false;
            status.phase = Phase::checking;
        }
        if (status.phase == Phase::verifying) {
            if (deferred.empty() || deferred[index] == Probe::preliminary)
                throw std::runtime_error("Final VFS body differs from manifest: " + resource.name);
            if (!cached && Tentative(deferred[index])) {
                mounted.erase(resource.name);
                if (deferred[index] == Probe::inherited) --carried;
            }
            // This is the first actual lookup of this name. Repair all such
            // misses together, then resolve the entire replacement view once.
            repairDeferred = true;
        }
        if (cached) { pending.push_back(index); status.queued = pending.size(); ++status.checked; return; }
        changed.push_back(resource.name);
        std::unique_ptr<resource_cache::PendingSource> underlying;
        if ((status.phase == Phase::verifying && deferred[index] == Probe::prepared) ||
            (!previous.paths.empty() && previous.paths.contains(Lower(resource.name))))
            underlying = OpenSource(resource, resource_overlay::Search::underlying);
        checking.push_back({index, true, Measure(status.profile.submitHash,
            [&] { return hashes.SubmitCache(cache, resource.name, resource.expected, std::move(underlying)); })});
    }
    void Checks(Clock::time_point deadline) {
        for (;;) {
            const auto seen = hashes.Completions();
            for (std::size_t i = 0; i < checking.size() && Clock::now() < deadline;) {
                if (!checking[i].job->done.load(std::memory_order_acquire)) { ++i; continue; }
                auto item = std::move(checking[i]); checking.erase(checking.begin() + i);
                const auto& resource = resources[item.index];
                status.hashedBytes += item.job->bytes;
                status.profile.leaseOpen.Merge(item.job->profile.leaseOpen);
                status.profile.leaseCheck.Merge(item.job->profile.leaseCheck);
                status.profile.cacheOpen.Merge(item.job->profile.cacheOpen);
                status.profile.version.Merge(item.job->profile.version);
                status.profile.readAt.Merge(item.job->profile.readAt);
                status.profile.hashUpdate.Merge(item.job->profile.hashUpdate);
                status.profile.hashFinish.Merge(item.job->profile.hashFinish);
                status.profile.unchanged.Merge(item.job->profile.unchanged);
                if (item.job->reused) ++status.reused;
                if (!item.job->success || item.job->digest != resource.expected.sha256) {
                    if (item.job->hinted) lookupRetries.push_back(item.index);
                    else Mismatch(item.index, item.cache);
                    continue;
                }
                if (item.job->persisted) ++status.persisted;
                if (!item.cache && status.phase == Phase::verifying && !deferred.empty() &&
                    deferred[item.index] == Probe::prepared) {
                    // Only the final, newly leased VFS winner can earn this hit.
                    changed.push_back(resource.name);
                    ++status.cached;
                }
                // A successful lease comparison keeps the very same proof.
                // Any other final winner replaces the provisional candidate.
                if (!item.job->leased) {
                    auto& file = (*verified)[item.index];
                    file = {item.job->source->Identity(), item.job->revision, item.job->digest};
                }
                if (item.cache && !item.job->cachePath.empty()) {
                    mounted[resource.name] = std::move(item.job->cachePath);
                    if (item.job->hinted) {
                        changed.push_back(resource.name);
                        leases[item.index] = std::move(item.job->source);
                    }
                    ++status.cached;
                } else {
                    if (!item.cache && (checkingCurrentView || status.phase == Phase::checking)) {
                        // Keep a binding that was supplied by the previous verified overlay.
                        const auto found = previous.paths.find(Lower(resource.name));
                        if (found != previous.paths.end()) { mounted[resource.name] = found->second; ++carried; }
                    }
                    if (item.job->leased) ++status.leased;
                    leases[item.index] = std::move(item.job->source);
                }
                ++status.checked;
            }
            while ((!lookupRetries.empty() || cursor < resources.size()) &&
                   checking.size() < InFlight && Clock::now() < deadline) {
                const bool retry = !lookupRetries.empty();
                const auto index = retry ? lookupRetries.back() : cursor;
                const auto& resource = resources[index];
                if (!retry && status.phase == Phase::checking && !deferred.empty()) {
                    const auto probe = deferred[index];
                    if (!retryBindings && probe == Probe::cached) {
                        status.current = resource.name;
                        checking.push_back({index, true, Measure(status.profile.submitHash, [&] {
                            return hashes.SubmitCache(cache, resource.name, resource.expected, {}, true);
                        })});
                        ++cursor;
                        continue;
                    }
                    if (retryBindings ? !Tentative(probe) : probe != Probe::preliminary) {
                        ++cursor;
                        continue;
                    }
                }
                const auto advance = [&] { if (retry) lookupRetries.pop_back(); else ++cursor; };
                status.current = resource.name;
                auto source = OpenSource(resource, resource_overlay::Search::mounted);
                if (!source) { advance(); Mismatch(index, false); continue; }
                auto job = Measure(status.profile.submitHash, [&] {
                    return hashes.Submit(std::move(source), resource.expected, leases[index]);
                });
                if (!job) break; // A cancelled generation may still be draining.
                checking.push_back({index, false, std::move(job)}); advance();
            }
            if (Clock::now() >= deadline || (cursor == resources.size() && checking.empty() && lookupRetries.empty())) return;
            // Drain finished identities in this pump; do not impose a
            // files-per-frame cap on metadata-only verification.
            if (std::any_of(checking.begin(), checking.end(),
                [](const Checking& item) { return item.job->done.load(std::memory_order_acquire); })) continue;
            // A refused submit with nothing of ours in flight retries next frame.
            if (checking.empty() || !hashes.Wait(seen, deadline)) return;
        }
    }
    void Downloads() {
        for (std::size_t i = 0; i < active.size();) {
            auto& item = active[i];
            if (!item.job->done.load(std::memory_order_acquire)) { ++i; continue; }
            const auto& resource = resources[item.index];
            if (!item.job->success)
                throw std::runtime_error(resource.name + ": " + item.job->error);
            if (!item.job->cacheStored)
                throw std::runtime_error(resource.name + ": verified cache publication was not completed");
            status.profile.cacheStore.Add(item.job->cacheStoreMs);
            mounted[resource.name] = std::move(item.job->storedPath);
            ++status.downloaded; active.erase(active.begin() + i);
        }
        std::size_t reserved{};
        for (const auto& item : active) reserved += item.job->expected.size;
        while (active.size() < resource_download::Concurrency && nextPending < pending.size()) {
            const auto index = pending[nextPending];
            const auto& resource = resources[index];
            if (reserved + resource.expected.size > resource_download::MemoryBudget) break;
            auto job = std::make_shared<resource_download::Job>();
            job->url = url + UrlPath(resource.name); job->expected = resource.expected;
            job->cacheRoot = cache.Root(); job->cacheName = resource.name;
            if (!worker.Submit(job)) break; // Cancelled work may still be draining.
            active.push_back({index, std::move(job)}); ++nextPending;
            reserved += resource.expected.size;
        }
        if (!active.empty()) status.current = resources[active.front().index].name;
    }
    void FinishMount(Clock::time_point deadline) {
        if (mountPlan) {
            if (!mountJobs.front() && !hashes.SubmitMount(mountPlan, mountJobs)) return;
            bool valid = true;
            for (const auto& job : mountJobs) {
                if (!job->done.load(std::memory_order_acquire)) return;
                valid &= job->success;
            }
            if (!valid) {
                // A provisional file may have vanished before the mount.
                // Retry these names once through normal GAME/cache/HTTP.
                if (std::ranges::none_of(deferred, Tentative))
                    throw std::runtime_error("Resource overlay requires a regular file");
                mountJobs = {};
                mountPlan.reset();
                for (std::size_t i = 0; i < deferred.size(); ++i) {
                    if (!Tentative(deferred[i])) continue;
                    mounted.erase(resources[i].name);
                    if (deferred[i] == Probe::inherited) --carried;
                }
                retryBindings = true;
                cursor = 0;
                return;
            }
            if (Clock::now() >= deadline) return;
            remounted = true;
            if (!resource_overlay::StageForVerification(*mountPlan))
                throw std::runtime_error(resource_overlay::Error());
            mountJobs = {};
            mountPlan.reset();
            // Includes time between pumps. pumpMaxMs measures the main thread.
            status.profile.mount.Add(std::chrono::duration<double, std::milli>(Clock::now() - mountStarted).count());
        }
        // Leases pin bytes but cannot guarantee that a VFS name still selects
        // the same file and range. Resolve every final winner on this thread.
        status.phase = Phase::verifying;
        cursor = 0;
        status.checked = 0;
    }
    void Pump() {
        if (status.phase == Phase::idle || status.phase == Phase::failed || status.phase == Phase::ready) return;
        const auto begin = Clock::now();
        // Admission is paused here. VFS resolution must stay on this thread;
        // file bodies, cache objects and SHA remain on the pool.
        const auto deadline = begin + PumpBudget;
        struct Timing {
            Status& status; Clock::time_point begin, started;
            ~Timing() {
                const auto now = Clock::now();
                ++status.pumps;
                status.elapsedMs = std::chrono::duration<double, std::milli>(now - started).count();
                status.pumpMaxMs = std::max(status.pumpMaxMs,
                    std::chrono::duration<double, std::milli>(now - begin).count());
                status.pumpWorkMs += std::chrono::duration<double, std::milli>(now - begin).count();
            }
        } timing{status, begin, started};
        try {
            if (mountPlan) { FinishMount(deadline); return; }
            Downloads();
            if (status.phase == Phase::checking || status.phase == Phase::verifying) {
                Checks(deadline);
                if (cursor != resources.size() || !checking.empty() || !lookupRetries.empty()) return;
                // Both hits and misses completed an actual first pass. If
                // the final resolver observes different bytes, fail closed.
                std::replace(deferred.begin(), deferred.end(), Probe::cached, Probe::preliminary);
                if (retryBindings)
                    std::replace_if(deferred.begin(), deferred.end(), Tentative, Probe::preliminary);
                retryBindings = false;
                if (status.phase == Phase::verifying && !repairDeferred) {
                    // Closing several thousand Win32 handles in one callback
                    // can use another entire frame. No further checks or
                    // consumers run until the last batch has been released.
                    while (!leases.empty()) {
                        leases.resize(leases.size() > 64 ? leases.size() - 64 : 0);
                        if (!leases.empty() && Clock::now() >= deadline) return;
                    }
                    status.phase = Phase::ready; status.current.clear(); return;
                }
                if (repairDeferred) {
                    deferred.clear();
                    repairDeferred = false;
                }
                status.phase = Phase::downloading;
                // A transfer can last minutes. Do not deny other writers for
                // that long; the final pass then resolves every name again.
                if (!pending.empty()) for (auto& lease : leases) lease.reset();
            }
            Downloads();
            if (nextPending != pending.size() || !active.empty()) return;
            // Every binding was inherited from the mount that is still active,
            // and none was dropped: the first pass already read the final view.
            const bool retained = !remounted && carried == mounted.size() && mounted.size() == previous.paths.size();
            if (!retained && mounted.empty()) {
                remounted = true;
                Measure(status.profile.mount, [] { resource_overlay::Clear(); });
            } else if (!retained) {
                mountStarted = Clock::now();
                mountPlan = resource_overlay::PlanMount(cache.Root(), cache.PreviousRoot(), cache.DownloadRoot(), mounted);
                if (!mountPlan) throw std::runtime_error(resource_overlay::Error());
                status.phase = Phase::checking;
            }
            FinishMount(deadline);
        } catch (const std::exception& failure) { Fail(failure.what()); }
    }
};
Session::Session(std::string root, std::string previousRoot, std::string downloadRoot)
    : impl_(std::make_unique<Impl>(std::move(root), std::move(previousRoot), std::move(downloadRoot))) {}
Session::~Session() { impl_->Reset(); }
bool Session::Reset() { return impl_->Reset(); }
bool Session::Commit() {
    if (impl_->status.phase != Phase::ready || !impl_->transaction) return false;
    // These offsets map sorted catalog records back to original manifest order.
    // Only the committed view can become a hint for another process.
    for (std::size_t i = 0; i < impl_->resources.size(); ++i)
        (*impl_->manifest)[impl_->bindingFlags[i]] = impl_->mounted.contains(impl_->resources[i].name);
    impl_->catalog.Commit(impl_->manifest, std::move(impl_->verified));
    impl_->transaction = impl_->remounted = false; impl_->previous = {}; return true;
}
const Status& Session::GetStatus() const { return impl_->status; }
DownloadProgress Session::GetDownloadProgress() const noexcept {
    if (impl_->active.empty()) return {};
    const auto& item = impl_->active.front();
    return {item.index, item.job->transferred.load(std::memory_order_relaxed), item.job->expected.size};
}
const std::vector<Resource>& Session::Resources() const { return impl_->resources; }
const std::vector<std::string>& Session::Changed() const { return impl_->changed; }
void Session::Prepare(std::uint64_t connection) noexcept {
    if (!connection || impl_->transaction) return;
    CancelPreparation();
    try {
        auto request = std::make_shared<Preparation>(connection);
        impl_->catalog.Request(request);
        impl_->preparation = std::move(request);
    } catch (...) { /* Optional hint. The completed manifest is sufficient. */ }
}
bool Session::PreparationComplete() const noexcept {
    const auto& request = impl_->preparation;
    return request && !request->cancelled && request->done.load(std::memory_order_acquire);
}
void Session::CancelPreparation() noexcept {
    // Also called inside CL_ClearState. Only set the flag in that context.
    if (impl_->preparation) impl_->preparation->cancelled.store(true, std::memory_order_release);
}
bool Session::Begin(std::uint64_t generation, std::string url, std::vector<Resource> incoming,
                    std::uint64_t connection) {
    auto request = std::move(impl_->preparation);
    if (request && (request->cancelled.exchange(true) || request->connection != connection)) request.reset();
    if (!impl_->Reset()) return false;
    try {
        impl_->previous = resource_overlay::Capture(); impl_->transaction = true;
        if (!generation || incoming.size() > 16384) throw std::runtime_error("Invalid resource sync manifest");
        if (url.size() < 8 || url.size() >= 128 || (!url.starts_with("http://") && !url.starts_with("https://")) ||
            url.find_first_of("?#\\\r\n\t") != std::string::npos)
            throw std::runtime_error("Server did not provide a valid HTTP resource URL");
        if (url.back() != '/') url += '/';
        ResourceIndex unique;
        for (auto& resource : incoming) {
            if (!resource.expected.required) continue;
            if (!resource_overlay::SafeName(resource.name) || !resource.expected.size ||
                resource.expected.size > resource_sync::max_file_size)
                throw std::runtime_error("Invalid resource path or size: " + resource.name);
            const auto [where, inserted] = unique.emplace(Lower(resource.name), impl_->resources.size());
            if (!inserted && impl_->resources[where->second].expected != resource.expected)
                throw std::runtime_error("Conflicting resource identities: " + resource.name);
            if (inserted) impl_->resources.push_back(std::move(resource));
        }
        for (const auto& [name, path] : impl_->previous.paths)
            if (!unique.contains(name)) impl_->changed.push_back(name);
        impl_->leases.resize(impl_->resources.size());
        impl_->verified = std::make_shared<resource_cache::VerifiedFiles>(impl_->resources.size());
        impl_->url = std::move(url); impl_->status.total = impl_->resources.size();
        impl_->started = Clock::now();
        impl_->manifest = EncodeCatalog(unique, impl_->resources, impl_->bindingFlags);
        resource_overlay::Paths candidates;
        const bool covered = impl_->catalog.Plan(impl_->manifest, unique, impl_->previous.paths,
                                                 impl_->deferred, request, candidates);
        impl_->checkingCurrentView = impl_->changed.empty() && covered;
        if (impl_->checkingCurrentView) impl_->deferred.clear();
        // Carry only the path, never a verification result. Stage checks the
        // candidate paths and the final pass still resolves every VFS winner.
        for (std::size_t i = 0; i < impl_->deferred.size(); ++i) {
            const auto probe = impl_->deferred[i];
            if (!Tentative(probe)) continue;
            const auto& name = impl_->resources[i].name;
            if (probe == Probe::prepared) {
                impl_->mounted.emplace(name, std::move(candidates.at(Lower(name))));
                ++impl_->status.prepared;
            } else {
                impl_->mounted.emplace(name, impl_->previous.paths.at(Lower(name)));
                ++impl_->carried;
            }
        }
        impl_->status.phase = impl_->checkingCurrentView ? Phase::verifying : Phase::checking;
        return true;
    } catch (const std::exception& failure) { impl_->Fail(failure.what()); return false; }
}
void Session::Pump() { impl_->Pump(); }
}
