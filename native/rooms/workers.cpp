// SPDX-License-Identifier: GPL-3.0-or-later
#include "host.hpp"
#include <map>
#include <iphlpapi.h>
#include <cstdio>

namespace bing::rooms {
namespace {
struct Handle {
    HANDLE value{};
    Handle()=default;
    Handle(const Handle&)=delete;
    ~Handle(){if(value && value!=INVALID_HANDLE_VALUE) CloseHandle(value);}
};
struct EnvironmentOrder {
    bool operator()(const std::wstring& a,const std::wstring& b) const {return _wcsicmp(a.c_str(),b.c_str())<0;}
};
std::vector<wchar_t> Environment(const Settings& s,unsigned slot) {
    std::map<std::wstring,std::wstring,EnvironmentOrder> vars;
    auto* raw=GetEnvironmentStringsW();
    Check(raw!=nullptr,"environment");
    for(auto* at=raw;*at;at+=wcslen(at)+1) {
        std::wstring line=at;
        auto pos=line.find(L'=',1);
        if (pos==line.npos || !pos) continue;
        auto key=line.substr(0,pos);
        if (!_wcsnicmp(key.c_str(),L"GOLDCRAFT_",10) && _wcsicmp(key.c_str(),L"GOLDCRAFT_CSO_PERSISTENCE_ROOT")) continue;
        vars.emplace(key,line.substr(pos+1));
    }
    FreeEnvironmentStringsW(raw);
    vars[L"GOLDCRAFT_HTTP_ENABLED"]=L"1";
    vars[L"GOLDCRAFT_HTTP_BIND"]=L"127.0.0.1";
    vars[L"GOLDCRAFT_HTTP_PORT"]=std::to_wstring(s.httpBase+slot);
    vars[L"GOLDCRAFT_HTTP_PUBLIC_URL"]={s.publicUrl.begin(),s.publicUrl.end()};
    vars[L"GOLDCRAFT_LAUNCHER_ROOT"]=(s.Slot(slot)/"cs"/"launcher-public").wstring();
    std::vector<wchar_t> block;
    for (auto& [key,value]:vars) {
        block.insert(block.end(),key.begin(),key.end());
        block.push_back(L'=');
        block.insert(block.end(),value.begin(),value.end());
        block.push_back(0);
    }
    block.push_back(0);
    return block;
}

struct Shared {
    Handle mapping,parent;
    WorkerStatus* status{};
    Shared() {
        SECURITY_ATTRIBUTES attr{sizeof(attr),nullptr,TRUE};
        mapping.value=CreateFileMappingW(INVALID_HANDLE_VALUE,&attr,PAGE_READWRITE,0,sizeof(WorkerStatus),nullptr);
        Check(mapping.value && DuplicateHandle(GetCurrentProcess(),GetCurrentProcess(),GetCurrentProcess(),
            &parent.value,SYNCHRONIZE,TRUE,0),"worker supervision handles");
        void* memory=MapViewOfFile(mapping.value,FILE_MAP_READ|FILE_MAP_WRITE,0,0,sizeof(WorkerStatus));
        Check(memory!=nullptr,"worker state");
        status=new(memory) WorkerStatus;
        status->parent=std::uint32_t(std::uintptr_t(parent.value));
    }
    ~Shared() {if (status) UnmapViewOfFile(status);}
};
struct Desktop {
    std::wstring name;
    HDESK handle{};
    Desktop(unsigned i) {
        name=L"BingSangRoom_"+std::to_wstring(GetCurrentProcessId())+L"_"+std::to_wstring(i);
        handle=CreateDesktopW(name.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
        Check(handle!=nullptr,"isolated server desktop");
    }
    ~Desktop() {CloseDesktop(handle);}
};
DWORD Spawn(Handle& process,Shared& shared,Desktop& desktop,const Settings& s,const Listing& room) {
    unsigned i=room.number-1;
    const auto game=s.Slot(i)/"cs";
    const auto exe=game/"hlds.exe";
    const auto map=Maps[room.map];
    std::wstring args=L"\""+exe.wstring()+L"\" -game cstrike -console -nomaster -ip 127.0.0.1 +ip 127.0.0.1";
    if (s.localTest) args+=L" -condebug";
    args+=L" -port "+std::to_wstring(s.gameBase+i)+L" -sport "+std::to_wstring(s.steamBase+i)+
        L" -maxplayers "+std::to_wstring((std::max)(2u,unsigned(room.limit)))+
        L" -csol_game_mode 2 -csol_scenario_map_id "+std::to_wstring(map.ticket)+
        L" -bs_room_grade "+std::to_wstring(room.grade)+
        (room.classic?L" -bs_room_classic":L"")+L" -bs_room_control "+
        std::to_wstring(std::uintptr_t(shared.mapping.value))+
        (s.localTest?L" +sv_lan 1":L" +sv_lan 0")+L" +map "+fs::path(map.bsp).wstring();
    if (Plain(game/"cstrike/goldcraft-runtime.cfg")) args+=L" +exec goldcraft-runtime.cfg";
    // The common FastDL origin has no room-specific spray route. Preserve
    // the existing reliable in-game spray path and never mix upload tokens.
    args+=L" +csol_spray_http 0";
    if (s.localTest) args+=L" +sv_lan 1 +sypb_quota 0";
    else args+=L" +sv_lan 0";
    auto environment=Environment(s,i);
    STARTUPINFOEXW si{};
    si.StartupInfo.cb=sizeof(si);
    si.StartupInfo.dwFlags=STARTF_USESHOWWINDOW;
    si.StartupInfo.wShowWindow=SW_HIDE;
    si.StartupInfo.lpDesktop=desktop.name.data();
    SIZE_T size{};
    InitializeProcThreadAttributeList(nullptr,1,0,&size);
    std::vector<Byte> storage(size);
    si.lpAttributeList=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    Check(InitializeProcThreadAttributeList(si.lpAttributeList,1,0,&size)!=FALSE,"worker attributes");
    HANDLE list[]{shared.mapping.value,shared.parent.value};
    PROCESS_INFORMATION pi{};
    const bool ok=UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
        list,sizeof(list),nullptr,nullptr) && CreateProcessW(exe.c_str(),args.data(),nullptr,nullptr,TRUE,
        EXTENDED_STARTUPINFO_PRESENT|CREATE_NEW_CONSOLE|CREATE_UNICODE_ENVIRONMENT,
        environment.data(),game.c_str(),&si.StartupInfo,&pi);
    DeleteProcThreadAttributeList(si.lpAttributeList);
    Check(ok,"ReHLDS startup failed");
    CloseHandle(pi.hThread);
    process.value=pi.hProcess;
    return pi.dwProcessId;
}
bool OwnedPort(DWORD pid,unsigned port) {
    DWORD n=0;
    if (GetExtendedUdpTable(nullptr,&n,FALSE,AF_INET,UDP_TABLE_OWNER_PID,0)!=ERROR_INSUFFICIENT_BUFFER || !n || n>16*1024*1024)
        return false;
    std::vector<Byte> buffer(n);
    auto* table=reinterpret_cast<MIB_UDPTABLE_OWNER_PID*>(buffer.data());
    if (GetExtendedUdpTable(table,&n,FALSE,AF_INET,UDP_TABLE_OWNER_PID,0)!=NO_ERROR) return false;
    for (DWORD i=0;i<table->dwNumEntries;++i) {
        const auto& row=table->table[i];
        if (row.dwOwningPid==pid && row.dwLocalAddr==htonl(INADDR_LOOPBACK) &&
            ntohs(std::uint16_t(row.dwLocalPort))==port) return true;
    }
    return false;
}

struct CommandInput {
    // Fallback for an incompatible or rejected DLL that has no frame loop.
    // Only a handle inherited from Spawn's supervisor may select a child.
    static void Quit(const Handle& child,DWORD pid) {
        if (GetProcessId(child.value)!=pid || WaitForSingleObject(child.value,0)!=WAIT_TIMEOUT) return;
        wchar_t self[MAX_PATH]{};
        auto n=GetModuleFileNameW(nullptr,self,MAX_PATH);
        if (!n || n>=MAX_PATH) return;
        FILETIME created{},exited{},kernel{},user{};
        if (!GetProcessTimes(child.value,&created,&exited,&kernel,&user)) return;
        std::wstring command=L"\""+std::wstring(self)+L"\" --worker-quit "+std::to_wstring(pid)+L" "+
            std::to_wstring(created.dwHighDateTime)+L" "+std::to_wstring(created.dwLowDateTime);
        STARTUPINFOW si{sizeof(si)};
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(self,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi)) return;
        CloseHandle(pi.hThread);
        WaitForSingleObject(pi.hProcess,3000);
        CloseHandle(pi.hProcess);
    }
};
void Manage(Worker& w,const Settings& s,Listing room) {
    // Prepare on this slot's worker, never on the shared UDP loop.
    s.ResetSlot(room.number-1);
    if (w.stop) {w.state=State::Ended;return;}
    Shared shared;
    Desktop desktop(room.number);
    Handle child;
    auto pid=Spawn(child,shared,desktop,s,room);
    const auto ticket=unsigned(Maps[room.map].ticket),port=s.gameBase+room.number-1;
    std::printf("Slot %u pid %lu starting on 127.0.0.1:%u, ticket %u grade %u classic %u.\n",room.number,pid,port,ticket,room.grade,room.classic);
    Tick start=Now(),last=start,quit=0;
    unsigned pulse=0;
    bool published=false,failure=false;
    while (WaitForSingleObject(child.value,100)==WAIT_TIMEOUT) {
        auto now=Now();
        auto live=shared.status->live.load();
        auto seen=shared.status->pulse.load();
        if (seen!=pulse) {pulse=seen;last=now;}
        if (live==0xffffffffu || now-last>120000 ||
            (live && WorkerStatus::Classic(live)!=bool(room.classic))) failure=true;
        if (!published && live && live!=0xffffffffu && pulse>=2 && !w.stop && !failure) {
            bool matches=(live>>16)==ticket && (live&255)==room.grade;
            bool binding=OwnedPort(pid,port);
            if (!matches || !binding) {
                std::fprintf(stderr,"Slot %u rejected ticket=%u grade=%u owned-loopback=%d\n",
                    room.number,live>>16,live&255,int(binding));
                failure=true;
            } else {
                w.scene=live;
                w.state=State::Running;
                published=true;
                std::printf("Slot %u ready, actual ticket %u grade %u.\n",room.number,live>>16,live&255);
            }
        }
        if (published && live && !failure && !quit) {
            if (w.scene.exchange(live)!=live)
                std::printf("Slot %u changed to ticket %u grade %u.\n",room.number,live>>16,live&255);
            w.players=shared.status->humans.load();
        }
        if (!quit && (w.stop || failure)) {
            quit=now;
            w.state=State::Retiring;
            shared.status->stop=1;
        }
        if (quit && now-quit>=10000) {
            std::fprintf(stderr,"Slot %u waiting for normal shutdown, requesting console quit.\n",room.number);
            CommandInput::Quit(child,pid);
            quit=now;
        }
    }
    DWORD exitCode{};
    const bool normal=GetExitCodeProcess(child.value,&exitCode) && exitCode==0 && !failure && w.stop;
    std::printf("Slot %u pid %lu exit=%lu stop=%d failure=%d.\n",room.number,pid,exitCode,int(w.stop.load()),int(failure));
    w.state=normal?State::Ended:State::Failed;
}
}

void Worker::Launch(const Settings& s,const Listing& listing) {
    Check(state==State::Idle && !thread.joinable(),"worker still active");
    stop=false;
    state=State::Launching;
    try {
        thread=std::thread([this,&s,listing]{
            try {Manage(*this,s,listing);}
            catch (const std::exception& e) {
                std::fprintf(stderr,"Slot %u: %s\n",listing.number,e.what());
                state=State::Failed;
            }
        });
    } catch (...) {state=State::Failed;}
}
void Worker::Reset() {
    if (thread.joinable()) thread.join();
    scene=0;players=0;stop=false;state=State::Idle;
}
Worker::~Worker() {stop=true;Reset();}
}
