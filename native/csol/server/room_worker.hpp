// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Included by the game-rules translation unit, after the SDK headers.
#if defined(_WIN32) && defined(GOLDCRAFT_POSTGRES)
#include <windows.h>
#include <charconv>
#include <string_view>
#include "../../rooms/worker_status.hpp"

namespace csol::rooms {
class Worker {
    using Shared=bing::rooms::WorkerStatus;
    Shared* status_{};
    HANDLE parent_{};
    ULONGLONG next_{};
    bool checked_{},report_{},quitting_{};

    void Attach() {
        checked_=true;
        char* value{};
        if (!g_engfuncs.pfnEngCheckParm || !ENG_CHECK_PARM("-bs_room_control",&value) || !value) return;
        const std::string_view s(value);
        std::uintptr_t number{};
        const auto parsed=std::from_chars(s.data(),s.data()+s.size(),number);
        if (!number || parsed.ec!=std::errc{} || parsed.ptr!=s.data()+s.size()) return;
        auto* view=static_cast<Shared*>(MapViewOfFile(reinterpret_cast<HANDLE>(number),
            FILE_MAP_READ | FILE_MAP_WRITE,0,0,sizeof(Shared)));
        if (!view) return;
        if (view->magic!=Shared::signature || !view->parent) { UnmapViewOfFile(view);return; }
        status_=view;
        parent_=reinterpret_cast<HANDLE>(std::uintptr_t(view->parent));
        CloseHandle(reinterpret_cast<HANDLE>(number));
    }
public:
    void Poll() {
        if (!checked_) Attach();
        if (!status_ || quitting_) return;
        const auto now=GetTickCount64();
        if (now<next_) return;
        next_=now+250;
        if (status_->stop.load() || WaitForSingleObject(parent_,0)!=WAIT_TIMEOUT) {
            quitting_=true;
            status_->live.store(0);
            SERVER_COMMAND("quit\n");
            return;
        }
        if (CSOL_RulesRejected()) status_->live.store(0xffffffffu);
        report_=true;
    }
    template<class Admin> void Report(Admin& admin) {
        if (!report_ || quitting_ || !status_) return;
        report_=false;
        csol::ScenarioDifficultyInfo info{};
        if (!admin.ReadInfo(info,true) || info.mapId<=0 || info.mapId>65535) return;
        unsigned humans=0;
        for (int slot=1;slot<=gpGlobals->maxClients;++slot) {
            const auto* e=INDEXENT(slot);
            if (e && !e->free && e->pvPrivateData && e->v.netname && !(e->v.flags&FL_FAKECLIENT)) ++humans;
        }
        status_->humans.store(humans);
        status_->live.store(Shared::Scene(info.mapId,info.active,info.maximum,CSOL_ClassicScenario()));
        status_->pulse.fetch_add(1);
    }
    void Detach() {
        if (status_) {
            status_->live.store(0);
            UnmapViewOfFile(status_);
            CloseHandle(parent_);
            status_=nullptr;
        }
    }
};
inline Worker worker;
}
#else
namespace csol::rooms {
struct Worker { void Poll(){} void Detach(){} template<class T> void Report(T&){} };
inline Worker worker;
}
#endif
