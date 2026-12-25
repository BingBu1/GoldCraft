// SPDX-License-Identifier: GPL-3.0-or-later
#include "gateway.hpp"
#include "identity.hpp"
#include <cstdio>
#include <cwchar>
#include <limits>

namespace {
using namespace bing::rooms;
struct File {
    HANDLE handle{};
    explicit File(HANDLE h):handle(h){}
    File(const File&)=delete;
    void Close(){if(handle && handle!=INVALID_HANDLE_VALUE) CloseHandle(handle);handle=nullptr;}
    ~File(){Close();}
    explicit operator bool()const{return handle && handle!=INVALID_HANDLE_VALUE;}
};
HANDLE done=nullptr,finishedEvent=nullptr;
std::wstring ReadyEvent(const std::wstring& instance,DWORD pid) {
    return instance+L"-ready-"+std::to_wstring(pid);
}
BOOL WINAPI Interrupt(DWORD code) {
    if (done && (code==CTRL_C_EVENT || code==CTRL_BREAK_EVENT || code==CTRL_CLOSE_EVENT ||
        code==CTRL_SHUTDOWN_EVENT || code==CTRL_LOGOFF_EVENT)) {
        SetEvent(done);
        if (code!=CTRL_C_EVENT && code!=CTRL_BREAK_EVENT && finishedEvent)
            WaitForSingleObject(finishedEvent,4500);
        return TRUE;
    }
    return FALSE;
}
DWORD Number(const wchar_t* s) {
    wchar_t* end{};
    auto n=std::wcstoull(s,&end,10);
    Check(s!=end && !*end && n<=MAXDWORD,"invalid number");
    return DWORD(n);
}
int ConsoleQuit(wchar_t** args) {
    const auto pid=Number(args[2]);
    File proc(OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid));
    FILETIME creation{},exit{},kernel{},user{};
    wchar_t file[32768]{};
    DWORD n=DWORD(std::size(file));
    Check(proc && GetProcessTimes(proc.handle,&creation,&exit,&kernel,&user) &&
        creation.dwHighDateTime==Number(args[3]) && creation.dwLowDateTime==Number(args[4]) &&
        QueryFullProcessImageNameW(proc.handle,0,file,&n),"changed worker process");
    fs::path p=file;
    auto slot=p.parent_path().parent_path();
    auto name=slot.filename().wstring();
    Check(p.filename()==L"hlds.exe" && p.parent_path().filename()==L"cs" &&
        slot.parent_path().filename()==L".bingsang-rooms" && name.size()==7 && name.starts_with(L"slot-") &&
        Number(name.c_str()+5)>=1 && Number(name.c_str()+5)<=MaxRooms && Plain(slot/"managed-v1"),
        "not a managed room");
    FreeConsole();
    Check(AttachConsole(pid) && WaitForSingleObject(proc.handle,0)==WAIT_TIMEOUT,"worker console closed");
    File input(CreateFileW(L"CONIN$",GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr));
    INPUT_RECORD keys[10]{};
    unsigned i{};
    for (wchar_t c:std::wstring_view(L"quit\r")) {
        auto& k=keys[i++];
        k.EventType=KEY_EVENT;
        k.Event.KeyEvent.bKeyDown=TRUE;
        k.Event.KeyEvent.wRepeatCount=1;
        k.Event.KeyEvent.uChar.UnicodeChar=c;
        k.Event.KeyEvent.wVirtualKeyCode=c==L'\r'?VK_RETURN:0;
        keys[i]=k;
        keys[i++].Event.KeyEvent.bKeyDown=FALSE;
    }
    DWORD written{};
    Check(input && WriteConsoleInputW(input.handle,keys,i,&written) && written==i,"failed to request normal shutdown");
    FreeConsole();
    return 0;
}
std::wstring Instance(const fs::path& root) {
    File dir(CreateFileW(root.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
        nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    Check(dir && GetFileInformationByHandle(dir.handle,&info) && (info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) &&
        !(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT),"invalid server folder");
    return L"Local\\BingSangRooms-"+std::to_wstring(info.dwVolumeSerialNumber)+L"-"+
        std::to_wstring(info.nFileIndexHigh)+L"-"+std::to_wstring(info.nFileIndexLow);
}
int Main(int argc,wchar_t** argv) {
    setvbuf(stdout,nullptr,_IONBF,0);
    if (argc==5 && std::wstring_view(argv[1])==L"--worker-quit") return ConsoleQuit(argv);
    Check(argc>=2 && argc<=4,"RoomHost --serve | --stop | --check [server folder]");
    const std::wstring_view command=argv[1];
    Check((argc==4 && command==L"--status") || command==L"--stop" ||
        (argc<4 && command!=L"--status"),"unexpected parameters");
    auto root=argc>=3?fs::absolute(argv[2]).lexically_normal():fs::current_path();
    auto instance=Instance(root);
    if (command==L"--stop" || command==L"--status") {
        File verified(argc==4?OpenEventW(SYNCHRONIZE,FALSE,ReadyEvent(instance,Number(argv[3])).c_str()):nullptr);
        if (command==L"--status") return verified && WaitForSingleObject(verified.handle,0)==WAIT_OBJECT_0?0:2;
        Check(argc!=4 || (verified && WaitForSingleObject(verified.handle,0)==WAIT_OBJECT_0),"room process changed");
        File event(OpenEventW(EVENT_MODIFY_STATE,FALSE,(instance+L"-stop").c_str()));
        File finished(OpenEventW(SYNCHRONIZE,FALSE,(instance+L"-closed").c_str()));
        Check(event && finished && SetEvent(event.handle),"no active lobby for this installation");
        Check(WaitForSingleObject(finished.handle,120000)==WAIT_OBJECT_0,"still waiting for the dedicated servers to exit");
        std::puts("Lobby and room processes stopped.");
        return 0;
    }
    Check(command==L"--serve" || command==L"--local-test" || command==L"--check","unknown operation");
    Winsock sockets;
    if (command==L"--check") {
        const auto checked=Settings::Load(root,false);
        std::printf("OK | capacity %u | UDP %u | HTTP %u\n",checked.capacity,checked.port,checked.tcp);
        return 0;
    }
    Check(Plain(root/L"server-settings.json") && Plain(root/L"cs"),"use the server root");
    File lock(CreateMutexW(nullptr,FALSE,instance.c_str()));
    Check(lock && GetLastError()!=ERROR_ALREADY_EXISTS,"lobby already running");
    File stop(CreateEventW(nullptr,TRUE,FALSE,(instance+L"-stop").c_str()));
    File closed(CreateEventW(nullptr,TRUE,FALSE,(instance+L"-closed").c_str()));
    Check(stop && closed,"shutdown controls unavailable");
    File ready(CreateEventW(nullptr,TRUE,FALSE,ReadyEvent(instance,GetCurrentProcessId()).c_str()));
    Check(ready && GetLastError()!=ERROR_ALREADY_EXISTS,"ready signal unavailable");
    MakeDirectory(root/L".state");
    auto gate=root/L".state"/L"startup.lock";
    File startup(CreateFileW(gate.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    BY_HANDLE_FILE_INFORMATION gateInfo{};
    Check(startup && GetFileInformationByHandle(startup.handle,&gateInfo) && gateInfo.nNumberOfLinks==1 &&
        !(gateInfo.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)),
        "startup or update in progress");
    auto s=Settings::Load(root,command==L"--local-test");
    std::printf("BingSang Rooms 1 | capacity %u | UDP %u | HTTP %u\n",s.capacity,s.port,s.tcp);
    finishedEvent=closed.handle;
    done=stop.handle;
    SetConsoleCtrlHandler(Interrupt,TRUE);
    {
        Socket wire;
        wire.Bind(Address(s.bind.c_str(),s.port),true);
        s.Prepare();
        auto ctx=ServerIdentity(s.storage/L"identity.bin");
        Slots slots;
        Downloads downloads(s,slots);
        Gateway gateway(s,slots,wire,ctx.get());
        Check(SetEvent(ready.handle)!=FALSE,"could not publish room readiness");
        startup.Close();
        std::puts("Lobby ready. Use Stop-Rooms.cmd or Ctrl+C for a normal shutdown.");
        while (WaitForSingleObject(stop.handle,0)==WAIT_TIMEOUT) gateway.TickOnce(downloads);
        ResetEvent(ready.handle);
        gateway.Close();
        std::puts("Closing all rooms...");
    }
    SetConsoleCtrlHandler(Interrupt,FALSE);
    done=nullptr;
    SetEvent(closed.handle);
    finishedEvent=nullptr;
    std::puts("Lobby stopped.");
    return 0;
}
}
int wmain(int argc,wchar_t** argv) try {return Main(argc,argv);}
catch (const std::exception& e) {
    std::fprintf(stderr,"RoomHost: %s\n",e.what());
    return 1;
}
