// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "warehouse_order.hpp"
#include <windows.h>
#include <atomic>
#include <cwchar>
#include <utility>

namespace csol::client::warehouse {

struct PlayerKey {
    std::uint64_t tag{};
    bool steam{};
    bool operator==(const PlayerKey&) const=default;
    explicit operator bool() const {return tag!=0;}
};
inline PlayerKey KeyFor(std::uint64_t account,std::string_view name) {
    // This is a local preference key, never a credential or purchase token.
    std::uint64_t hash=14695981039346656037ull;
    auto add=[&](unsigned char c) {hash=(hash^c)*1099511628211ull;};
    if (account) {
        for (int i=0;i<8;++i) add(static_cast<unsigned char>(account>>(i*8)));
    } else {
        if (name.empty()) return {};
        for (unsigned char c:name) add(c);
    }
    return {hash?hash:1,account!=0};
}
inline PlayerKey LocalPlayer(const char* nickname) {
    // Use the running game's flat Steamworks API, not an extra client,
    // global login state or a room's short-lived player slot.
    if (auto module=GetModuleHandleW(L"steam_api.dll")) {
        const auto handle=reinterpret_cast<int (__cdecl*)()>(GetProcAddress(module,"SteamAPI_GetHSteamUser"));
        const auto user=reinterpret_cast<void* (__cdecl*)()>(GetProcAddress(module,"SteamAPI_SteamUser_v021"));
        const auto online=reinterpret_cast<bool (__cdecl*)(void*)>(GetProcAddress(module,"SteamAPI_ISteamUser_BLoggedOn"));
        const auto id=reinterpret_cast<std::uint64_t (__cdecl*)(void*)>(GetProcAddress(module,"SteamAPI_ISteamUser_GetSteamID"));
        if (handle && user && online && id && handle()>0)
            if (auto context=user(); context && online(context)) {
                const auto account=id(context);
                if ((account>>56)==1 && ((account>>52)&15)==1 && std::uint32_t(account))
                    return KeyFor(account,{});
            }
    }
    return KeyFor(0,nickname?std::string_view(nickname,strnlen(nickname,64)):std::string_view{});
}

namespace files {
struct Handle {
    HANDLE h;
    explicit Handle(HANDLE value):h(value) {}
    Handle(const Handle&)=delete;
    Handle& operator=(const Handle&)=delete;
    explicit operator bool() const {return h!=INVALID_HANDLE_VALUE;}
    ~Handle(){if (*this) CloseHandle(h);}
};
inline std::wstring Folder() {
    wchar_t path[32768];
    const auto length=GetModuleFileNameW(nullptr,path,DWORD(std::size(path)));
    if (!length || length>=std::size(path)) return {};
    auto* split=std::wcsrchr(path,L'\\');
    if (!split) return {};
    *split=0;
    return std::wstring(path)+L"\\.bingsang-warehouse";
}
inline std::wstring Filename(const std::wstring& folder,PlayerKey player) {
    wchar_t key[40];
    swprintf_s(key,L"\\%ls-%016llx.txt",player.steam?L"steam":L"local",player.tag);
    return folder+key;
}
inline bool Plain(HANDLE h,bool folder) {
    BY_HANDLE_FILE_INFORMATION meta{};
    return GetFileInformationByHandle(h,&meta) && !(meta.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT) &&
        (bool(meta.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)==folder) && (folder || meta.nNumberOfLinks==1);
}
enum class Read { Found, Missing, Failure };
inline Read Load(const std::wstring& path,std::string& bytes) {
    const Handle file(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,
        OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    if (!file) return GetLastError()==ERROR_FILE_NOT_FOUND?Read::Missing:Read::Failure;
    LARGE_INTEGER length{};
    if (!Plain(file.h,false) || !GetFileSizeEx(file.h,&length) || length.QuadPart<0 ||
        length.QuadPart>static_cast<LONGLONG>(MaxBytes)) return Read::Failure;
    bytes.resize(static_cast<std::size_t>(length.QuadPart));
    DWORD n{};
    return ReadFile(file.h,bytes.data(),DWORD(bytes.size()),&n,nullptr) &&
        n==bytes.size()?Read::Found:Read::Failure;
}
inline bool Write(const std::wstring& path,std::string_view bytes,bool replace) {
    if (bytes.size()>MaxBytes) return false;
    const auto temporary=path+L"."+std::to_wstring(GetCurrentProcessId())+L"."+std::to_wstring(GetTickCount64());
    bool ok=false;
    {
        const Handle file(CreateFileW(temporary.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
        if (!file) return false;
        DWORD n{};
        ok=WriteFile(file.h,bytes.data(),DWORD(bytes.size()),&n,nullptr) &&
            n==bytes.size() && FlushFileBuffers(file.h);
    }
    if (ok && MoveFileExW(temporary.c_str(),path.c_str(),replace?MOVEFILE_REPLACE_EXISTING:0)) return true;
    DeleteFileW(temporary.c_str());
    return false;
}
} // namespace files

enum class Status { Unbound, Loading, Saving, Ready, Damaged, Newer, Conflict, ReadFailed, WriteFailed };

// Every job owns a complete snapshot. Only the main thread touches the
// active order. A late completion cannot populate another player's profile.
class Store final {
    struct Job {
        PlayerKey owner;
        Profile data;
        bool save{};
        Status result{};
        // Kept on the worker, bounded by MaxBytes. Compare the actual
        // last-loaded document, including unknown fields and version.
        files::Read previous{files::Read::Failure};
        std::string source;
        std::atomic<bool> done{false};
        Status Process() {
            const auto folder=files::Folder();
            if (folder.empty() || (!CreateDirectoryW(folder.c_str(),nullptr) && GetLastError()!=ERROR_ALREADY_EXISTS))
                return save?Status::WriteFailed:Status::ReadFailed;
            const files::Handle guard(CreateFileW(folder.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,
                nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
            if (!guard || !files::Plain(guard.h,true)) return save?Status::WriteFailed:Status::ReadFailed;
            const auto file=files::Filename(folder,owner);
            if (!save) {
                source.clear();
                previous=files::Load(file,source);
                if (previous==files::Read::Failure) return Status::ReadFailed;
                if (previous==files::Read::Found) {
                    switch (Decode(source,data)) {
                    case DecodeResult::Valid:return Status::Ready;
                    case DecodeResult::Damaged:return Status::Damaged;
                    case DecodeResult::Newer:return Status::Newer;
                    case DecodeResult::Update:break;
                    }
                }
            }
            // Every instance locks this player only for the compare/replace
            // transaction, including first-use and old-catalog migration.
            // CREATE_NEW cannot follow a pre-existing link. Closing even
            // after an exception releases the lock without a leftover file.
            auto replacement=Encode(data);
            const files::Handle lock(CreateFileW((file+L".lock").c_str(),DELETE,0,nullptr,CREATE_NEW,
                FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
            if (!lock) return Status::WriteFailed;
            std::string latest;
            const auto existing=files::Load(file,latest);
            if (existing==files::Read::Failure) return Status::WriteFailed;
            if (existing!=previous || latest!=source) {
                if (existing!=files::Read::Found) return Status::Conflict;
                if (latest!=replacement) {
                    Profile other;
                    switch (Decode(latest,other)) {
                    case DecodeResult::Newer:return Status::Newer;
                    case DecodeResult::Damaged:return Status::Damaged;
                    default:return Status::Conflict;
                    }
                }
            } else if (replacement!=latest &&
                       !files::Write(file,replacement,existing==files::Read::Found)) return Status::WriteFailed;
            source=std::move(replacement);
            previous=files::Read::Found;
            return Status::Ready;
        }
    } job_;
    PTP_WORK work_{};
    PlayerKey wanted_{};
    Profile current_;
    Status status_{Status::Unbound};
    bool pending_{};
    unsigned revision_{},submittedRevision_{};
    static void CALLBACK Run(PTP_CALLBACK_INSTANCE,void* context,PTP_WORK) noexcept {
        auto& job=*static_cast<Job*>(context);
        try {job.result=job.Process();}
        catch (...) {job.result=job.save?Status::WriteFailed:Status::ReadFailed;}
        job.done.store(true,std::memory_order_release);
    }
    void Start(bool save=false) {
        if (!wanted_ || pending_) return;
        if (!work_) work_=CreateThreadpoolWork(Run,&job_,nullptr);
        if (!work_) {status_=save?Status::WriteFailed:Status::ReadFailed;return;}
        submittedRevision_=revision_;
        job_.owner=wanted_;
        job_.save=save;
        job_.done.store(false,std::memory_order_relaxed);
        status_=save?Status::Saving:Status::Loading;
        pending_=true;
        SubmitThreadpoolWork(work_);
    }
public:
    const Profile& Current() const {return current_;}
    Status State() const {return status_;}
    unsigned Revision() const {return revision_;}
    bool Steam() const {return wanted_.steam;}
    bool Busy() const {return status_==Status::Loading || status_==Status::Saving;}
    bool Editable() const {
        return status_==Status::Ready || status_==Status::WriteFailed;
    }
    void Select(PlayerKey player,bool retry=false) {
        if (wanted_==player && (!retry || Busy() || Editable())) return;
        wanted_=player;
        current_=Profile{};
        ++revision_;
        status_=player?Status::Loading:Status::Unbound;
        if (pending_ || !player) return;
        job_.data=current_;
        Start();
    }
    void Poll() {
        if (!pending_ || !job_.done.load(std::memory_order_acquire)) return;
        pending_=false;
        if (job_.owner!=wanted_ || submittedRevision_!=revision_) {
            job_.data=current_;
            Start();
            return;
        }
        status_=job_.result;
        if (!job_.save || status_==Status::Ready) {
            current_=job_.data;
            ++revision_;
        }
    }
    bool Save(const Order& draft,unsigned revision) {
        if (!Editable() || revision!=revision_ || pending_ || !current_.Accepts(draft)) return false;
        job_.data=current_;
        job_.data.order=draft;
        Start(true);
        return pending_;
    }
    void Shutdown() {
        if (work_) {
            WaitForThreadpoolWorkCallbacks(work_,FALSE);
            CloseThreadpoolWork(work_);
            work_=nullptr;
        }
        pending_=false;
        wanted_={};
        status_=Status::Unbound;
        current_=Profile{};
        ++revision_;
    }
};
inline Store& Profiles() {
    static Store profiles;
    return profiles;
}
} // namespace csol::client::warehouse
