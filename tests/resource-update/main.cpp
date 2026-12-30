// SPDX-License-Identifier: GPL-3.0-or-later
// Production updater against the reviewed, original x86 filesystem DLL.
#include <metahook.h>
#include <IFileSystem.h>
#include "resource_update.hpp"
#include "resource_overlay.hpp"
#include "resource_cache.hpp"
#include "http_download_store.h"
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <iterator>
#include <iomanip>
#include <stdexcept>
#include <thread>

namespace update=goldcraft::resource_update;
namespace overlay=goldcraft::resource_overlay;
namespace cache=goldcraft::resource_cache;
namespace fsys=std::filesystem;
using goldcraft::resource_sync::Entry;
using namespace std::chrono_literals;
namespace {
int checks{};
void Check(bool value,const char* text){++checks;if(!value)throw std::runtime_error(text);}
struct Hook {void** slot;void* old;};
hook_t* HookVft(void* object,int,int slot,void* replacement,void** original){
    auto** at=*reinterpret_cast<void***>(object)+slot;DWORD before{};
    if(!VirtualProtect(at,sizeof(void*),PAGE_READWRITE,&before))return nullptr;
    auto* token=new Hook{at,*at};*original=*at;*at=replacement;
    DWORD ignored{};VirtualProtect(at,sizeof(void*),before,&ignored);return reinterpret_cast<hook_t*>(token);
}
BOOL UnHook(hook_t* token){
    auto* hook=reinterpret_cast<Hook*>(token);DWORD before{};
    if(!VirtualProtect(hook->slot,sizeof(void*),PAGE_READWRITE,&before))return FALSE;
    *hook->slot=hook->old;DWORD ignored{};VirtualProtect(hook->slot,sizeof(void*),before,&ignored);delete hook;return TRUE;
}
class FixtureFileSystem {
    HMODULE module{};
    IFileSystem* fs{};
    mh_interface_t interfaces{};
    metahook_api_t api{};
public:
    FixtureFileSystem()=default;
    FixtureFileSystem(const FixtureFileSystem&)=delete;
    FixtureFileSystem& operator=(const FixtureFileSystem&)=delete;
    IFileSystem* Mount(const fsys::path& binary){
        module=LoadLibraryA(binary.string().c_str());Check(module,"filesystem module");
        const auto factory=reinterpret_cast<CreateInterfaceFn>(GetProcAddress(module,"CreateInterface"));
        Check(factory,"filesystem factory");
        fs=static_cast<IFileSystem*>(factory("VFileSystem009",nullptr));Check(fs,"filesystem interface");
        fs->Mount();
        return fs;
    }
    void Install(){
        interfaces.FileSystem=fs;api.VFTHook=HookVft;api.UnHook=UnHook;
        Check(overlay::Install(&api,&interfaces),"production identity checked overlay install");
    }
    ~FixtureFileSystem(){
        if(fs){
            overlay::Shutdown();
            fs->RemoveAllSearchPaths();
            fs->Unmount();
        }
        if(module)FreeLibrary(module);
    }
};
std::vector<std::uint8_t> Disk(const fsys::path& path){
    std::ifstream f(path,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};
}
Entry Identity(std::uint32_t size,const std::string& text){
    Entry out{true,size};Check(text.size()==64,"SHA argument");
    for(unsigned i=0;i<32;++i)out.sha256[i]=std::uint8_t(std::stoul(text.substr(i*2,2),nullptr,16));return out;
}
bool EqualVfs(IFileSystem* fs,const std::string& name,const std::vector<std::uint8_t>& expected){
    const auto handle=fs->Open(name.c_str(),"rb");if(!handle)return false;
    std::vector<std::uint8_t> got(fs->Size(handle));const int n=fs->Read(got.data(),int(got.size()),handle);fs->Close(handle);
    return n==int(got.size())&&got==expected;
}
void Pump(update::Session& session){
    const auto until=std::chrono::steady_clock::now()+12s;
    do {session.Pump();auto phase=session.GetStatus().phase;
        if(phase==update::Phase::ready||phase==update::Phase::failed)return;
        std::this_thread::sleep_for(2ms);
    } while(std::chrono::steady_clock::now()<until);
    throw std::runtime_error("session timeout");
}
void Ready(update::Session& session){Pump(session);if(session.GetStatus().phase!=update::Phase::ready)
    throw std::runtime_error("not ready: "+session.GetStatus().error);++checks;}

// Exercise one v4 admission across real WinHTTP, the bounded server store,
// and the final VFileSystem009 consumer. A held response owns the whole budget.
void StorePressure(update::Session& session, cache::Cache& storage, IFileSystem* fs,
                   const std::string& name, const Entry& next, const Entry& third,
                   const std::vector<std::uint8_t>& bytes, const std::vector<std::uint8_t>& old,
                   const std::vector<std::uint8_t>& newer) {
    namespace http = goldcraft::http;
    http::Store store(next.size);
    http::Server server;
    Check(server.start("127.0.0.1", 0, [&](const auto& key) { return store.request(key); }), "start real FastDL");
    const auto url = "http://127.0.0.1:" + std::to_string(server.port()) + "/goldcraft/";
    const std::string heldName = "models/held.mdl";
    auto pin = [&](const Entry& entry) {
        store.publish({{heldName, next.size, next}, {name, entry.size, entry}});
        auto result = std::async(std::launch::async, [&] { return store.request(heldName); });
        const auto deadline = std::chrono::steady_clock::now() + 5s;
        auto load = store.take();
        while (!load && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(1ms);
            load = store.take();
        }
        Check(load && load->name == heldName, "pin the registered response");
        *load->bytes = bytes;
        store.finish(load, true, &next.sha256);
        auto held = result.get();
        Check(held.status == http::LookupStatus::available && held.body && *held.body == bytes, "hold real cache bytes");
        return held.body;
    };
    auto waitBusy = [&](std::uint64_t initial) {
        const auto deadline = std::chrono::steady_clock::now() + 10s;
        while (store.stats().capacity_waits < initial + 4 && std::chrono::steady_clock::now() < deadline) {
            session.Pump();
            if (session.GetStatus().phase == update::Phase::failed)
                throw std::runtime_error("v4 abandoned a pending registered resource: " + session.GetStatus().error);
            std::this_thread::sleep_for(2ms);
        }
        Check(store.stats().capacity_waits >= initial + 4, "four real capacity responses");
        Check(session.GetStatus().phase == update::Phase::downloading, "same v4 admission still downloading");
    };
    auto serve = [&](const auto& content, const Entry& serverEntry) {
        const auto deadline = std::chrono::steady_clock::now() + 12s;
        for (;;) {
            if (auto load = store.take()) {
                Check(load->name == name, "only requested resource loaded");
                *load->bytes = content;
                store.finish(load, true, &serverEntry.sha256);
            }
            session.Pump();
            const auto phase = session.GetStatus().phase;
            if (phase == update::Phase::ready || phase == update::Phase::failed) return;
            if (std::chrono::steady_clock::now() >= deadline) throw std::runtime_error("v4 admission timeout");
            std::this_thread::sleep_for(2ms);
        }
    };
    auto held = pin(next);
    Check(session.Begin(1, url, {{name, next}}), "begin pressure admission once");
    waitBusy(0);
    Check(!fsys::exists(storage.Path(name, next)) && EqualVfs(fs, name, old), "pending download remains unmounted");
    held.reset();
    serve(bytes, next);
    Check(session.GetStatus().phase == update::Phase::ready && session.GetStatus().downloaded == 1,
          "original admission recovered");
    Check(Disk(storage.Path(name, next)) == bytes && EqualVfs(fs, name, bytes), "verified disk and final VFS bytes");
    Check(session.Reset() && EqualVfs(fs, name, old), "restore previous VFS");

    held = pin(third);
    const auto initial = store.stats().capacity_waits;
    Check(session.Begin(2, url, {{name, third}}), "begin cancellable admission");
    waitBusy(initial);
    Check(session.Reset() && session.GetStatus().phase == update::Phase::idle, "cancel busy admission");
    held.reset();
    Check(!fsys::exists(storage.Path(name, third)) && EqualVfs(fs, name, old), "cancelled version stays unmounted");

    // Keep a valid server resource at a different SHA from the client manifest.
    store.publish({{name, next.size, next}});
    Check(session.Begin(3, url, {{name, third}}), "begin wrong-SHA admission");
    serve(bytes, next);
    Check(session.GetStatus().phase == update::Phase::failed && !fsys::exists(storage.Path(name, third)) &&
          EqualVfs(fs, name, old), "wrong SHA rejected without a mount");
    Check(session.Reset(), "reset integrity failure");
    store.publish({});
    Check(session.Begin(4, url, {{name, third}}), "begin missing-file admission");
    Pump(session);
    Check(session.GetStatus().phase == update::Phase::failed && !fsys::exists(storage.Path(name, third)) &&
          EqualVfs(fs, name, old), "unlisted resource still rejected");
    Check(session.Reset(), "reset missing resource");

    store.publish({{name, third.size, third}});
    Check(session.Begin(5, url, {{name, third}}), "fresh admission");
    serve(newer, third);
    Check(session.GetStatus().phase == update::Phase::ready && session.GetStatus().downloaded == 1 &&
          Disk(storage.Path(name, third)) == newer && EqualVfs(fs, name, newer), "only fresh verified bytes mounted");
    Check(store.stats().failures == 0 && store.stats().reserved == next.size, "bounded server cache throughout");
    std::cout << "{\"fastdlRequests\":" << server.stats().requests
              << ",\"capacityWaits\":" << store.stats().capacity_waits << "}\n";
}
BY_HANDLE_FILE_INFORMATION FileInfo(const fsys::path& path){
    auto h=CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr);
    Check(h!=INVALID_HANDLE_VALUE,"file info open");BY_HANDLE_FILE_INFORMATION info{};Check(GetFileInformationByHandle(h,&info),"file info read");CloseHandle(h);return info;
}
bool SameFile(const BY_HANDLE_FILE_INFORMATION& a,const BY_HANDLE_FILE_INFORMATION& b){
    return a.dwVolumeSerialNumber==b.dwVolumeSerialNumber&&a.nFileIndexHigh==b.nFileIndexHigh&&a.nFileIndexLow==b.nFileIndexLow;
}
// Exercise actual captured corruption, including same-size images and WAVs.
// Only the expected identities are supplied; all replacement bodies must come
// through the production HTTP worker, never from a repair-package payload.
int Batch(const fsys::path& binary,const fsys::path& base,const std::string& url){
    std::ifstream manifest(base/"manifest.txt");
    std::vector<update::Resource> resources;
    std::string name,sha;std::uint32_t size{};
    while(manifest>>std::quoted(name)>>size>>sha)resources.push_back({name,Identity(size,sha)});
    Check(manifest.eof()&&!resources.empty(),"complete batch manifest");
    FixtureFileSystem fixture;
    auto* fs=fixture.Mount(binary);
    fs->AddSearchPath((base/"game").string().c_str(),"GAME");
    fixture.Install();
    auto verify=[&](const update::Resource& resource,bool expected){
        std::vector<std::uint8_t> bytes;
        Check(overlay::Read(resource.name.c_str(),bytes),"batch actual consumer read");
        cache::Hash hash;hash.Update(bytes);
        Check((bytes.size()==resource.expected.size&&hash.Finish()==resource.expected.sha256)==expected,
              expected?"consumer must read repaired bytes":"corruption must reproduce before update");
    };
    for(const auto& resource:resources)verify(resource,false);
    {
        update::Session session((base/"cache").string());
        auto run=[&]{
            const auto until=std::chrono::steady_clock::now()+180s;
            std::size_t reported=~std::size_t{};
            for(;;){
                session.Pump();const auto& status=session.GetStatus();
                if(status.downloaded!=reported){reported=status.downloaded;std::cout<<"downloaded "<<reported<<"/"<<status.total<<std::endl;}
                if(status.phase==update::Phase::failed)throw std::runtime_error(status.error);
                if(status.phase==update::Phase::ready)break;
                if(std::chrono::steady_clock::now()>=until)throw std::runtime_error("batch automatic update timeout");
                std::this_thread::sleep_for(2ms);
            }
        };
        Check(session.Begin(1,url,resources),"batch begin");run();
        Check(session.GetStatus().downloaded==resources.size(),"all corrupt resources automatically downloaded");
        Check(session.Changed().size()==resources.size(),"all wrong consumers detected");
        for(const auto& resource:resources)verify(resource,true);
        // No game owners in this isolated host; cancelling must restore all
        // original bad samples, then the verified cache must repair without IO.
        Check(session.Reset(),"batch cancel");
        for(const auto& resource:resources)verify(resource,false);
        Check(session.Begin(2,url,resources),"batch cached retry");run();
        Check(session.GetStatus().downloaded==0&&session.GetStatus().cached==resources.size(),"cached retry needs no redownload");
        for(const auto& resource:resources)verify(resource,true);
        Check(session.Reset(),"batch final reset");
    }
    std::cout<<"PASS captured-corruption "<<resources.size()<<" files, "<<checks<<" checks\n";
    return 0;
}
int Scale(const fsys::path& binary,const fsys::path& base,const std::string& url){
    fsys::create_directories(base/"game/models");
    FixtureFileSystem fixture;
    auto* fs=fixture.Mount(binary);
    fs->AddSearchPath((base/"game").string().c_str(),"GAME");
    fixture.Install();
    std::vector<std::uint8_t> body(4096,0x5a), changed(4096,0xa5);
    auto identity=[](const auto& bytes){cache::Hash hash;hash.Update(bytes);return Entry{true,std::uint32_t(bytes.size()),hash.Finish()};};
    const auto expected=identity(body), replacement=identity(changed);
    auto write=[&](const std::string& name,const auto& bytes){
        std::ofstream file(base/"game"/name,std::ios::binary|std::ios::trunc);
        file.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());Check(bool(file),"scale source write");
    };
    std::vector<update::Resource> resources;
    for(const unsigned count:{1000u,3000u,6000u}){
        while(resources.size()<count){
            auto name="models/scale"+std::to_string(resources.size())+".mdl";
            write(name,body);resources.push_back({std::move(name),expected});
        }
        // Each size starts with an empty disk history as well as a new session.
        update::Session session((base/("cache-"+std::to_string(count))).string());
        auto run=[&](const char* label,std::uint64_t bytes){
            const auto until=std::chrono::steady_clock::now()+120s;
            do{
                session.Pump();const auto& status=session.GetStatus();
                if(status.phase==update::Phase::failed)throw std::runtime_error(status.error);
                if(status.phase==update::Phase::ready)break;
                Check(std::chrono::steady_clock::now()<until,"scale session deadline");
                std::this_thread::sleep_for(2ms);
            }while(true);
            const auto& s=session.GetStatus();
            Check(s.hashedBytes==bytes,"scale only changed source bodies are hashed");
            Check(s.downloaded==0&&s.checked==count,"scale complete without HTTP");
            const auto preliminary = std::string_view(label) == "warm" ? 0u :
                std::string_view(label) == "one-change" ? 1u : count;
            Check(s.profile.openReader.calls==count+preliminary,"scale resolves the whole final view");
            Check(s.leased==preliminary&&s.profile.leaseOpen.calls==count,"scale keeps verified leases");
            std::cout<<"{\"files\":"<<count<<",\"run\":\""<<label<<"\",\"elapsedMs\":"<<s.elapsedMs
                <<",\"pumpWorkMs\":"<<s.pumpWorkMs<<",\"hashedBytes\":"<<s.hashedBytes
                <<",\"openCalls\":"<<s.profile.openReader.calls<<",\"openMs\":"<<s.profile.openReader.totalMs
                <<",\"hashMs\":"<<s.profile.hashUpdate.totalMs<<",\"reused\":"<<s.reused<<"}"<<std::endl;
            Check(session.Commit(),"scale commit");
        };
        Check(session.Begin(1,url,resources),"scale cold begin");run("cold",std::uint64_t(count)*body.size());
        Check(session.Begin(2,url,resources),"scale warm begin");run("warm",0);
        write(resources.back().name,changed);resources.back().expected=replacement;
        Check(session.Begin(3,url,resources),"scale single change begin");run("one-change",changed.size());
        Check(session.Reset(),"scale reset");
        write(resources.back().name,body);resources.back().expected=expected;
    }
    return 0;
}
// Admission-shaped measurement: the live manifest size, the live count of wrong
// game-root files already repaired in the content cache, several GAME search
// paths ahead of the winner, and one Pump per 31 Hz host frame. It measures the
// updater only; it is not a client, engine or gameplay timing.
void Prepare(update::Session& session,std::uint64_t connection){
    session.Prepare(connection);
    const auto limit=std::chrono::steady_clock::now()+60s;
    while(!session.PreparationComplete() && std::chrono::steady_clock::now()<limit)
        std::this_thread::sleep_for(1ms);
    Check(session.PreparationComplete(),"catalog locator completed");
    Check(session.GetStatus().phase==update::Phase::idle && !overlay::HasPaths() &&
          !session.GetStatus().hashedBytes && !session.GetStatus().profile.openReader.calls,
          "location preparation has no effect on the engine or admission");
}
int Join(const fsys::path& binary,const fsys::path& base,const std::string& url,bool replay,int oneRestart=-1,
         bool prepare=false){
    unsigned count=3345,wrong=445;constexpr std::size_t bytes=16384;
    fsys::create_directories(base/"game/models");
    FixtureFileSystem fixture;
    auto* fs=fixture.Mount(binary);
    for(unsigned i=0;i<5;++i){
        const auto empty=base/("empty"+std::to_string(i));fsys::create_directories(empty);
        fs->AddSearchPath(empty.string().c_str(),"GAME");
    }
    fs->AddSearchPath((base/"game").string().c_str(),"GAME");
    fixture.Install();
    std::vector<update::Resource> resources;
    std::size_t probe{};
    std::vector<std::size_t> switched;
    if(replay){
        std::ifstream manifest(base/"manifest.txt");
        std::string name,sha;std::uint32_t size{};bool bound{};
        count=wrong=0;
        while(manifest>>std::quoted(name)>>size>>sha>>bound){
            if(bound){
                if(switched.size()<32)switched.push_back(count);
                ++wrong;
            }else probe=count;
            ++count;
            resources.push_back({name,Identity(size,sha)});
        }
        Check(manifest.eof()&&wrong&&wrong<count,"complete replay manifest");
    }else{
        cache::Cache storage((base/"cache").string());
        for(unsigned i=0;i<count;++i){
            std::vector<std::uint8_t> body(bytes,std::uint8_t(i*131u+7u));
            std::memcpy(body.data(),&i,sizeof(i));
            cache::Hash hash;hash.Update(body);
            const Entry expected{true,std::uint32_t(body.size()),hash.Finish()};
            auto name="models/join"+std::to_string(i)+".mdl";
            if(i<wrong){
                Check(storage.Store(name,expected,body),"join repaired cache object");
                for(auto& value:body)value=std::uint8_t(~value);
            }
            std::ofstream file(base/"game"/name,std::ios::binary|std::ios::trunc);
            file.write(reinterpret_cast<const char*>(body.data()),body.size());Check(bool(file),"join source write");
            resources.push_back({std::move(name),expected});
        }
    }
    update::Session session((base/"cache").string(),oneRestart>=0?(base/"old").string():"",replay?(base/"cstrike_downloads").string():"");
    if(replay){
        // Wait for asynchronous index discovery without ever reading a body.
        const auto until=std::chrono::steady_clock::now()+5s;
        do{
            Check(session.Begin(1,url,{resources[probe]}),"index probe");
            if(session.GetStatus().phase==update::Phase::verifying)break;
            std::this_thread::sleep_for(1ms);
        }while(std::chrono::steady_clock::now()<until);
        Check(session.GetStatus().phase==update::Phase::verifying&&session.Reset(),"loaded disk hint");
    }
    double preparationMs{};
    auto run=[&](const char* label){
        using Clock=std::chrono::steady_clock;
        const auto frame=std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(1.0/31.0));
        const auto until=Clock::now()+180s;
        for(;;){
            const auto begin=Clock::now();
            session.Pump();const auto phase=session.GetStatus().phase;
            if(phase==update::Phase::failed)throw std::runtime_error(session.GetStatus().error);
            if(phase==update::Phase::ready)break;
            Check(Clock::now()<until,"join session deadline");
            while(Clock::now()<begin+frame)std::this_thread::yield();
        }
        const auto& s=session.GetStatus();
        Check(s.downloaded==std::size_t(std::max(0,oneRestart))&&s.checked==count,"complete join and expected HTTP count");
        std::vector<std::uint8_t> got;
        for(auto i:{std::size_t{},probe,resources.size()-1}){
            Check(overlay::Read(resources[i].name.c_str(),got),"join consumer reads mounted file");
            cache::Hash hash;hash.Update(got);
            Check(got.size()==resources[i].expected.size&&hash.Finish()==resources[i].expected.sha256,"consumer reads the expected body");
        }
        std::cout<<"{\"run\":\""<<label<<"\",\"elapsedMs\":"<<s.elapsedMs<<",\"pumps\":"<<s.pumps
            <<",\"pumpWorkMs\":"<<s.pumpWorkMs<<",\"pumpMaxMs\":"<<s.pumpMaxMs
            <<",\"openCalls\":"<<s.profile.openReader.calls<<",\"openMs\":"<<s.profile.openReader.totalMs
            <<",\"sourceMs\":"<<s.profile.backgroundSource.totalMs
            <<",\"prepared\":"<<s.prepared<<",\"preparationMs\":"<<preparationMs
            <<",\"persisted\":"<<s.persisted<<",\"versionMs\":"<<s.profile.version.totalMs
            <<",\"downloaded\":"<<s.downloaded<<",\"readMs\":"<<s.profile.readAt.totalMs
            <<",\"hashMs\":"<<s.profile.hashUpdate.totalMs<<",\"readCalls\":"<<s.profile.readAt.calls
            <<",\"cacheOpenCalls\":"<<s.profile.cacheOpen.calls<<",\"cacheOpenMs\":"<<s.profile.cacheOpen.totalMs
            <<",\"mountMs\":"<<s.profile.mount.totalMs<<",\"hashedBytes\":"<<s.hashedBytes
            <<",\"cached\":"<<s.cached<<",\"reused\":"<<s.reused<<",\"leased\":"<<s.leased
            <<",\"leaseOpenCalls\":"<<s.profile.leaseOpen.calls<<",\"leaseOpenMs\":"<<s.profile.leaseOpen.totalMs
            <<",\"leaseCheckCalls\":"<<s.profile.leaseCheck.calls<<",\"leaseCheckMs\":"<<s.profile.leaseCheck.totalMs<<"}"<<std::endl;
        Check(session.Commit(),"join commit");
    };
    if(oneRestart>=0){
        if(prepare){
            const auto start=std::chrono::steady_clock::now();
            Prepare(session,23);
            preparationMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        }
        Check(session.Begin(2,url,resources,prepare?23:0),"restart with real disk hints");
        run("restart");
        Check(overlay::Capture().paths.size()==wrong,"restart restores all bindings");
        Check(session.Reset(),"restart reset");
        std::cout<<"PASS restart "<<checks<<" checks\n";
        return 0;
    }
    if(replay){
        for(unsigned i=0;i<3;++i){
            if(i==1)overlay::Clear();
            Check(session.Begin(i+2,url,resources),"replay begin");
            run(i==0?"restart":i==1?"reconnect":"map-change");
            Check(overlay::Capture().paths.size()==wrong,"all cached entries mounted");
            if(i)Check(!session.GetStatus().hashedBytes,"stable files need no new body read");
        }
        // A different map keeps the common set but requests another 32
        // logical names whose bodies already exist in the content store.
        // Restore the seed catalog so consecutive processes see the same input.
        for(unsigned i=0;i<2;++i){
            for(auto index:switched){
                auto& name=resources[index].name;
                name.replace(name.find(i?"switch_":"replay_"),7,i?"replay_":"switch_");
            }
            Check(session.Begin(5+i,url,resources),"changed map begin");
            run(i?"map-return":"map-delta");
            const auto view=overlay::Capture();
            Check(view.paths.size()==wrong,"new map keeps the complete override set");
            for(auto index:switched)Check(view.paths.contains(resources[index].name),"new map winner present");
            Check(!session.GetStatus().hashedBytes,"stable map objects need no new body read");
        }
        Check(session.Reset(),"replay reset");
        std::cout<<"PASS replay "<<checks<<" checks\n";
        return 0;
    }
    // A replaced binding still gets a new independent read lease.
    auto passes=[&](unsigned remapped,unsigned mounts){
        const auto& s=session.GetStatus();
        Check(s.profile.openReader.calls==(mounts ? 2 : 1)*count&&s.profile.mount.calls==mounts,"join final pass shape");
        Check(s.leased==(mounts ? count-remapped : 0)&&s.profile.leaseOpen.calls==count+remapped,"join only reopens changed bindings");
    };
    Check(session.Begin(1,url,resources),"join first begin");run("first-join");
    Check(session.GetStatus().cached==wrong,"join repaired every wrong root file from cache");passes(wrong,1);
    // The host restores the base view when a connection ends.
    overlay::Clear();
    Check(session.Begin(2,url,resources),"join reconnect begin");run("rejoin");
    Check(session.GetStatus().hashedBytes==0,"join reconnect reads no bodies");
    Check(session.GetStatus().profile.openReader.calls==count &&
          session.GetStatus().profile.mount.calls==1 && session.GetStatus().leased==wrong &&
          session.GetStatus().profile.cacheOpen.calls==wrong &&
          session.GetStatus().profile.leaseOpen.calls==count-wrong,
          "reconnect resolves each final VFS winner once under its verified lease");
    // A map change on the same server keeps the committed overlay mounted.
    Check(session.Begin(3,url,resources),"join map change begin");run("map-change");
    Check(session.GetStatus().hashedBytes==0,"join map change reads no bodies");passes(0,0);
    Check(session.Reset(),"join reset");
    std::cout<<"PASS join "<<checks<<" checks\n";
    return 0;
}
}
int main(int argc,char** argv){
    static_assert(sizeof(void*)==4);
    if(argc==6&&(std::string(argv[4])=="restart"||std::string(argv[4])=="prepared")){
        try{return Join(fsys::absolute(argv[1]),fsys::absolute(argv[2]),argv[3],true,std::stoi(argv[5]),
                        std::string(argv[4])=="prepared");}
        catch(const std::exception& error){std::cerr<<"FAIL restart: "<<error.what()<<'\n';return 1;}
    }
    if(argc==5&&(std::string(argv[4])=="join"||std::string(argv[4])=="replay")){
        try{return Join(fsys::absolute(argv[1]),fsys::absolute(argv[2]),argv[3],std::string(argv[4])=="replay");}
        catch(const std::exception& e){std::cerr<<"FAIL join: "<<e.what()<<'\n';return 1;}
    }
    if(argc==5&&std::string(argv[4])=="scale"){
        try{return Scale(fsys::absolute(argv[1]),fsys::absolute(argv[2]),argv[3]);}
        catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
    }
    if(argc==5&&std::string(argv[4])=="captured-corruption"){
        try{return Batch(fsys::absolute(argv[1]),fsys::absolute(argv[2]),argv[3]);}
        catch(const std::exception& error){std::cerr<<"FAIL captured-corruption: "<<error.what()<<'\n';return 1;}
    }
    if(argc!=9)return 2;
    const fsys::path binary=fsys::absolute(argv[1]),base=fsys::absolute(argv[2]);
    const std::string url=argv[3],mode=argv[4],name=argv[5];
    try {
        const auto next=Identity(std::uint32_t(std::stoul(argv[6])),argv[7]);
        const auto third=Identity(next.size,argv[8]);const auto bytes=Disk(base/"new.bin"),newer=Disk(base/"third.bin"),old=Disk(base/"old.bin");
        Check(bytes.size()==next.size,"body fixture size");
        FixtureFileSystem fixture;
        auto* fs=fixture.Mount(binary);
        fs->AddSearchPath((base/"game").string().c_str(),"GAME");
        fs->AddSearchPath((base/"game").string().c_str(),"GAMECONFIG");
        const auto downloads = base/"cstrike_downloads";
        if (fsys::is_directory(downloads)) fs->AddSearchPath(downloads.string().c_str(),"GAMEDOWNLOAD");
        if(fsys::exists(base/"fallback"))fs->AddSearchPath((base/"fallback").string().c_str(),"GAME");
        fixture.Install();
        {
        update::Session session((base/"cache").string(),(base/"old").string(),downloads.string());
        cache::Cache storage((base/"cache").string());
        if(mode=="store-pressure"){
            StorePressure(session,storage,fs,name,next,third,bytes,old,newer);
        }else if(mode=="downloads-shadow" || mode=="downloads-native" || mode=="downloads-damaged"){
            const bool damaged = mode=="downloads-damaged", shadow = mode=="downloads-shadow";
            const auto original = downloads/name;
            // Use extended paths for the fixture's independent inspection of an engine-inaccessible file.
            const fsys::path inspect(L"\\\\?\\" + fsys::path(original).make_preferred().wstring());
            const auto originalId = FileInfo(inspect);
            const auto localMatches = [&](const fsys::path& expected) {
                char local[MAX_PATH]{};
                return fs->GetLocalPath(name.c_str(),local,sizeof(local)) && fsys::equivalent(expected,local);
            };
            Check(EqualVfs(fs,name,shadow || damaged ? old : bytes),"initial engine winner");
            Check(session.Begin(1,url,{{name,next}}),"begin with native downloaded resource");Ready(session);
            Check((session.GetStatus().downloaded==size_t(damaged)) && EqualVfs(fs,name,bytes),"full SHA selects correct consumer");
            if (damaged) {
                Check(localMatches(storage.Path(name,next)) && Disk(original)==old,"same-size corrupt download repaired independently");
            } else {
                const bool overlong = original.string().size()>=MAX_PATH;
                Check(session.GetStatus().cached==size_t(shadow),"download group is probed only behind a stale winner");
                Check(localMatches(overlong ? fsys::path(storage.Path(name,next)) : original),"consumer resolves the actual file");
                Check(fsys::exists(storage.Path(name,next))==overlong,"only an engine-inaccessible path needs a short object");
                Check(session.Commit(),"commit verified file source");
                Check(session.Begin(2,url,{{name,next}}),"begin warm admission");Ready(session);
                const auto& warm = session.GetStatus();
                Check(warm.profile.openReader.calls==1 && warm.downloaded==0 && warm.hashedBytes==0,
                      "warm admission resolves once and reuses the verified identity");
                std::cout<<"{\"warmVfsOpens\":"<<warm.profile.openReader.calls<<",\"warmHashedBytes\":"<<warm.hashedBytes
                         <<",\"shortObject\":"<<(overlong ? "true" : "false")<<"}\n";
                if (shadow) {
                    Check(session.Begin(3,url,{}),"stage removal of override");Ready(session);
                    Check(EqualVfs(fs,name,old),"restore native priority for omitted resource");
                    Check(session.Reset() && EqualVfs(fs,name,bytes),"cancel removal and recover the previous override");
                    cache::Hash oldHash; oldHash.Update(old);
                    const Entry previousBody{true, std::uint32_t(old.size()), oldHash.Finish()};
                    Check(session.Begin(4,url,{{name,previousBody}}),"new manifest wants the original GAME or PAK");Ready(session);
                    Check(session.GetStatus().downloaded==0 && overlay::Capture().paths.empty() && EqualVfs(fs,name,old),
                          "original engine winner becomes visible again without a transfer");
                    Check(session.Commit(),"commit native search order");
                }
                overlay::Clear();
                if (!overlong) {
                    auto h=fs->Open(name.c_str(),"rb","GAMEDOWNLOAD");
                    Check(h && fs->Size(h)==bytes.size(),"ordinary GAMEDOWNLOAD is still mounted");
                    fs->Close(h);
                }
            }
            Check(SameFile(originalId,FileInfo(inspect)) && Disk(inspect)==(damaged ? old : bytes),
                  "downloaded file identity and contents preserved");
        }else if(mode=="legacy-cache"){
            Check(EqualVfs(fs,name,old),"legacy cache fixture starts with stale GAME bytes");
            Check(session.Begin(3,url,{{name,next}}),"legacy cache admission begins");
            Ready(session);
            Check(session.GetStatus().cached==1 && session.GetStatus().downloaded==0,"verified legacy object needs no HTTP");
            Check(EqualVfs(fs,name,bytes),"engine mounts the verified legacy object");
            char local[MAX_PATH]{};
            Check(fs->GetLocalPath(name.c_str(),local,MAX_PATH) && Disk(local)==bytes,"engine reads the verified object");
            const auto flat=base/"old/objects"/(std::string(argv[7])+fsys::path(name).extension().string());
            const auto nested=base/"old/objects"/argv[7]/name;
            const auto original=fsys::is_regular_file(flat)&&Disk(flat)==bytes ? flat : nested;
            if (original.string().size()<MAX_PATH)
                Check(fsys::equivalent(original,local),"readable old file used at its original location");
            else
                Check(fsys::equivalent(storage.Path(name,next),local),"overlong old file promoted into a short slot without HTTP");
        }else if(mode=="same"||mode=="update"||mode=="pak"||mode=="reuse"||mode=="same-generation"||mode=="old-hardlink"||mode=="final-change"){
            Check(EqualVfs(fs,name,mode=="same"?bytes:old),"baseline source winner");
            Check(session.Begin(3,url,{{name,next}}),"manifest accepted");
            if(mode=="final-change"){
                const auto until=std::chrono::steady_clock::now()+5s;
                while(session.GetStatus().phase!=update::Phase::verifying&&std::chrono::steady_clock::now()<until){session.Pump();std::this_thread::sleep_for(2ms);}
                Check(session.GetStatus().phase==update::Phase::verifying,"final verification reached");
                std::ofstream out(storage.Path(name,next),std::ios::binary|std::ios::trunc);out.write(reinterpret_cast<const char*>(old.data()),old.size());out.close();
                Pump(session);Check(session.GetStatus().phase==update::Phase::failed,"final VFS mutation rejected");
                Check(EqualVfs(fs,name,old),"failed final verification removes mount");
            }else{
                Ready(session);Check(EqualVfs(fs,name,bytes),"final consumer reads manifest body");
                Check(session.GetStatus().downloaded==(mode=="same"?0:1),"download accounting");
                if(mode=="same") {
                    Check(!fsys::exists(base/"cache"),"matching source makes no cache");
                    Check(session.GetStatus().hashedBytes==next.size,"final VFS reuses unchanged source digest");
                    Check(session.GetStatus().reused==1&&session.GetStatus().leased==1,"final VFS pass reuses the unchanged identity digest");
                    Check(session.Reset()&&session.Begin(4,url,{{name,next}}),"warm reconnect setup");Ready(session);
                    Check(session.GetStatus().hashedBytes==0&&session.GetStatus().reused==2&&session.GetStatus().leased==1,"warm reconnect avoids all repeated body reads");
                    auto reader=overlay::OpenReader(name.c_str());Check(bool(reader),"open actual source for lease");
                    auto deferred=reader->DeferredSource();Check(bool(deferred),"engine winner borrowed");
                    auto lease=deferred->Lease();Check(bool(lease),"independent OS lease acquired");
                    Check(deferred->Matches(*lease),"same exact file and range match");
                    if(name=="sprites/packed.spr") {
                        auto alternate=overlay::OpenReader("sprites/alternate.spr");
                        Check(bool(alternate)&&alternate->Size()==reader->Size(),"second equal-length PAK entry");
                        auto other=alternate->DeferredSource();
                        Check(bool(other)&&!other->Matches(*lease),"different span of same PAK cannot use the lease");
                        Check(EqualVfs(fs,"sprites/alternate.spr",newer),"second PAK entry has different bytes");
                    }
                    std::vector<std::uint8_t> tail(113),head(71);
                    bool readGood{};
                    std::thread worker([&]{readGood=lease->ReadAt(next.size-113,tail);});
                    Check(reader->ReadAt(0,head)==71,"engine read alongside independent worker");worker.join();
                    Check(readGood&&std::equal(tail.begin(),tail.end(),bytes.end()-113)&&
                        std::equal(head.begin(),head.end(),bytes.begin()),"PAK or loose offsets stay independent");
                }
                else Check(Disk(storage.Path(name,next))==bytes,"cache committed content");
                if(mode=="reuse"){
                    session.Reset();Check(EqualVfs(fs,name,old),"reset clears overlay");
                    Check(session.Begin(4,url,{{name,next}}),"reuse manifest");Ready(session);
                    Check(session.GetStatus().cached==1&&session.GetStatus().downloaded==0,"verified cache reused without download");
                    Check(EqualVfs(fs,name,bytes),"reused cache final VFS");
                }
                if(mode=="same-generation"){
                    Check(session.Begin(3,url+"third/",{{name,third}}),"same generation changed SHA accepted");Ready(session);
                    Check(session.GetStatus().downloaded==1&&EqualVfs(fs,name,newer),"generation number does not mask changed content");
                    Check(fsys::exists(storage.Path(name,next)),"previous content addressed cache remains independent");
                }
                if(mode=="old-hardlink"){
                    Check(Disk(base/"old-linked-source.bin")==old,"old linked source preserved");
                    Check(SameFile(FileInfo(base/"game"/name),FileInfo(base/"old-linked-source.bin")),"original hardlink identity preserved");
                    Check(!SameFile(FileInfo(storage.Path(name,next)),FileInfo(base/"old-linked-source.bin")),"new cache independent file identity");
                }
            }
        }else if(mode=="shadow"){
            const auto game=base/"game", shadow=base/"higher-priority";
            fsys::create_directories((shadow/name).parent_path());
            std::ofstream replacement(shadow/name,std::ios::binary);
            replacement.write(reinterpret_cast<const char*>(newer.data()),newer.size());replacement.close();
            Check(fs->RemoveSearchPath(game.string().c_str()),"switch to alternate path for memoization");
            fs->AddSearchPath(shadow.string().c_str(),"GAME");
            Check(session.Begin(1,url,{{name,third}}),"prime digest cache for alternate VFS winner");
            Ready(session);
            Check(session.Reset()&&fs->RemoveSearchPath(shadow.string().c_str()),"restore original mount");
            fs->AddSearchPath(game.string().c_str(),"GAME");
            Check(session.Begin(2,url,{{name,next}}),"shadow begin");
            const auto until=std::chrono::steady_clock::now()+5s;
            while(session.GetStatus().phase!=update::Phase::verifying&&std::chrono::steady_clock::now()<until){session.Pump();std::this_thread::sleep_for(2ms);}
            Check(session.GetStatus().phase==update::Phase::verifying,"shadow final pass reached");
            Check(fs->RemoveSearchPath(game.string().c_str()),"remove original lookup path while preserving its read lease");
            fs->AddSearchPath(shadow.string().c_str(),"GAME");
            fs->AddSearchPath(game.string().c_str(),"GAME");
            Check(EqualVfs(fs,name,newer),"actual VFS winner changes despite pinned original bytes");
            Pump(session);
            Check(session.GetStatus().phase==update::Phase::failed,"final verification rejects higher-priority stale winner");
            const auto& s=session.GetStatus();
            Check(s.leased==0&&s.profile.leaseCheck.calls==1&&s.profile.leaseOpen.calls==2,
                  "different VFS winner falls back to independent reopen");
            Check(s.hashedBytes==2ull*next.size&&s.reused==0,"rejected lease requires fresh SHA despite a cached digest");
        }else if(mode=="download-releases-lease"){
            const std::string companion="models/unchanged.mdl";
            const auto path=base/"game"/companion;
            Check(EqualVfs(fs,companion,bytes),"companion matches before transfer");
            Check(session.Begin(1,url,{{companion,next},{name,next}}),"mixed manifest accepted");
            const auto until=std::chrono::steady_clock::now()+5s;
            while(session.GetStatus().phase!=update::Phase::verifying&&std::chrono::steady_clock::now()<until) {
                session.Pump();
                std::this_thread::sleep_for(2ms);
            }
            Check(session.GetStatus().phase==update::Phase::verifying&&session.GetStatus().downloaded==1,
                  "transfer completed after releasing first-pass leases");
            {
                std::ofstream replacement(path,std::ios::binary|std::ios::trunc);
                replacement.write(reinterpret_cast<const char*>(old.data()),old.size());
                Check(bool(replacement),"can write previous winner after download begins");
            }
            Pump(session);
            Check(session.GetStatus().phase==update::Phase::failed&&session.GetStatus().leased==0,
                  "post-transfer verification rejects changed companion.");
            Check(EqualVfs(fs,name,old),"failed verification rolls back the downloaded mount");
            std::ofstream restore(path,std::ios::binary|std::ios::trunc);
            restore.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());
            Check(bool(restore),"restore verified fixture bytes");
        }else if(mode=="lease"){
            // Pin proved bytes while independently resolving the final winner.
            const auto path=(base/"game"/name).string();
            const auto write=[&]{return CreateFileA(path.c_str(),GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr);};
            Check(session.Begin(1,url,{{name,next}}),"lease begin");
            const auto until=std::chrono::steady_clock::now()+5s;
            while(session.GetStatus().phase!=update::Phase::verifying&&std::chrono::steady_clock::now()<until){session.Pump();std::this_thread::sleep_for(2ms);}
            Check(session.GetStatus().phase==update::Phase::verifying,"lease final pass reached");
            Check(write()==INVALID_HANDLE_VALUE&&GetLastError()==ERROR_SHARING_VIOLATION,"proved source cannot be opened for writing");
            Check(!DeleteFileA(path.c_str())&&GetLastError()==ERROR_SHARING_VIOLATION,"proved source cannot be deleted");
            Check(!MoveFileExA(path.c_str(),(path+".moved").c_str(),0),"proved source cannot be renamed");
            Ready(session);
            const auto& s=session.GetStatus();
            Check(s.profile.openReader.calls==2&&s.profile.leaseCheck.calls==1,"final pass searches the VFS again under the read lease");
            Check(s.leased==1&&s.profile.leaseOpen.calls==1,"final pass avoids the duplicate OS reopen");
            Check(EqualVfs(fs,name,bytes),"leased source is the consumer body");
            const auto writer=write();Check(writer!=INVALID_HANDLE_VALUE,"lease released at ready");CloseHandle(writer);
        }else if(mode=="mtime-change"||mode=="replace-source"){
            const auto path=base/"game"/name;
            Check(session.Begin(1,url,{{name,next}}),"stamp baseline begin");Ready(session);
            Check(session.Reset(),"stamp baseline reset");
            const auto time=fsys::last_write_time(path);
            if(mode=="replace-source"){
                auto replacement=path;replacement+=".replacement";
                std::ofstream out(replacement,std::ios::binary);out.write(reinterpret_cast<const char*>(old.data()),old.size());out.close();
                Check(MoveFileExA(replacement.string().c_str(),path.string().c_str(),MOVEFILE_REPLACE_EXISTING),"atomic source replacement");
            }else{
                std::ofstream out(path,std::ios::binary|std::ios::trunc);out.write(reinterpret_cast<const char*>(old.data()),old.size());out.close();
            }
            fsys::last_write_time(path,time);
            Check(session.Begin(1,url,{{name,next}}),"same size and timestamp changed source begin");Ready(session);
            Check(session.GetStatus().downloaded==1&&session.GetStatus().hashedBytes>=next.size,"changed source cannot reuse old digest");
            Check(EqualVfs(fs,name,bytes),"changed source repaired through actual overlay");
            session.Reset();
            std::ofstream restore(path,std::ios::binary|std::ios::trunc);restore.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());restore.close();
        }else if(mode=="transaction"){
            Check(!session.Commit(),"cannot commit before final verification");
            Check(session.Begin(1,url,{{name,next}}),"first version accepted");Ready(session);
            Check(session.Changed()==std::vector<std::string>{name},"actual stale VFS recorded");
            Check(session.Commit(),"commit after consumer refresh");
            Check(!session.Commit(),"double commit rejected");
            Check(session.Reset()&&EqualVfs(fs,name,bytes),"reset preserves committed version");
            Check(session.Begin(1,url,{{name,next}}),"same committed version accepted");Ready(session);
            Check(session.GetStatus().downloaded==0&&session.Changed().empty(),"matching overlay avoids transfer and cache retirement");
            Check(EqualVfs(fs,name,bytes),"matching previous mount retained");
            Check(session.Reset()&&EqualVfs(fs,name,bytes),"cancel matching restores prior version");
            Check(session.Begin(1,url+"third/",{{name,third}}),"next same generation SHA accepted");Ready(session);
            Check(EqualVfs(fs,name,newer),"new version visible before consumer refresh");
            Check(session.Reset()&&EqualVfs(fs,name,bytes),"consumer failure rolls back committed prior version");
            Check(!session.Begin(1,url,{{"models/x.dll",next}}),"bad manifest rejected with prior mount");
            Check(EqualVfs(fs,name,bytes),"bad manifest keeps prior mount");
            Check(session.Begin(2,url,{}),"removed resource accepted");Ready(session);
            Check(session.Changed()==std::vector<std::string>{name},"removed overlay retires prior consumers");
            Check(EqualVfs(fs,name,old),"removed resource reads original source");
            Check(session.Reset()&&EqualVfs(fs,name,bytes),"cancel removal restores prior overlay");
        }else if(mode=="rollback-failure"){
            Check(storage.Store(name,next,bytes),"prepare previous cache");
            Check(overlay::Begin(storage.Root(),{{name,storage.Path(name,next)}}),"previous cache mounted");
            Check(session.Begin(1,url,{}),"empty next manifest");Ready(session);
            Check(fsys::remove(storage.Path(name,next)),"external removal of rollback source");
            Check(!session.Reset()&&session.GetStatus().phase==update::Phase::failed,"missing rollback source cannot report success");
            Check(!session.GetStatus().error.empty(),"rollback error reported");
            Check(storage.Store(name,next,bytes),"restore external rollback source");
            Check(session.Reset()&&EqualVfs(fs,name,bytes),"retry restores valid previous generation");
        }else if(mode=="bad-sha"){
            Check(session.Begin(2,url,{{name,next}}),"bad server body setup");Pump(session);
            Check(session.GetStatus().phase==update::Phase::failed&&!session.GetStatus().error.empty(),"bad SHA fails session");
            Check(!fsys::exists(storage.Path(name,next)),"bad SHA never commits cache");Check(EqualVfs(fs,name,old),"bad SHA keeps old VFS source");
        }else if(mode=="cancel"){
            Check(session.Begin(2,url,{{name,next}}),"cancel setup");
            const auto until=std::chrono::steady_clock::now()+5s;
            while(!fsys::exists(base/"http-started")&&std::chrono::steady_clock::now()<until){session.Pump();std::this_thread::sleep_for(2ms);}
            Check(fsys::exists(base/"http-started"),"actual transfer started");
            auto inFlight=session.GetDownloadProgress();
            while(!inFlight.received&&std::chrono::steady_clock::now()<until){
                session.Pump();std::this_thread::sleep_for(2ms);inFlight=session.GetDownloadProgress();
            }
            Check(inFlight.resourceIndex==0&&inFlight.size==next.size&&inFlight.received>0&&
                inFlight.received<inFlight.size&&session.GetStatus().downloaded==0,
                "slow HTTP exposes received bytes before the completed file count advances");
            session.Reset();Check(session.GetStatus().phase==update::Phase::idle&&session.Resources().empty(),"reset discards old state");
            Check(!session.GetDownloadProgress().size,"cancelled HTTP file no longer reports progress");
            Check(session.Begin(2,url+"fresh/",{{name,third}}),"new same-generation connection accepted after cancel");Ready(session);
            Check(!session.GetDownloadProgress().size,"final VFS success exposes no in-flight file");
            Check(EqualVfs(fs,name,newer),"only new connection body mounted");
            Check(!fsys::exists(storage.Path(name,next)),"old cancelled result never commits");
            Check(fsys::exists(storage.Path(name,third)),"new connection committed");
        }else if(mode=="mixed-roots"){
            const std::string other="sprites/mixed.spr";
            Check(storage.Store(other,next,bytes),"new short sprite cached");
            Check(session.Begin(1,url,{{name,next},{other,next}}),"mixed manifest accepted");Ready(session);
            const auto snapshot=overlay::Capture();
            Check(snapshot.paths.size()==2 && !snapshot.oldRoot.empty(),"both cache roots were mounted");
            Check(EqualVfs(fs,name,bytes) && EqualVfs(fs,other,bytes) && session.GetStatus().downloaded==0,
                  "engine reads old and short resources together");
            Check(session.Commit() && session.Begin(2,url,{}),"begin removal of both bindings");Ready(session);
            Check(session.Reset() && EqualVfs(fs,name,bytes) && EqualVfs(fs,other,bytes),"rollback restores both roots");
            overlay::Clear();
            Check(fsys::remove(snapshot.paths.at(name)) && !overlay::Restore(snapshot),
                  "standalone restore detects a missing old resource immediately");
        }else if(mode=="deep-root"){
            const auto parent=base/std::string(241-base.string().size(), 'p');
            const auto deep=parent/"gcr";
            const auto previous=parent/"goldcraft-resource-cache";
            cache::Cache deepCache(deep.string(),previous.string());
            Check(deepCache.Path(name,next).size()==259 && previous.string().size()>=MAX_PATH,
                  "the compact path fits the engine at the length boundary");
            update::Session deepSession(deep.string(),previous.string());
            Check(deepSession.Begin(1,url,{{name,next}}),"deep installation accepts its missing legacy root");
            Ready(deepSession);
            Check(deepSession.GetStatus().downloaded==1 && EqualVfs(fs,name,bytes) && deepSession.Commit(),
                  "download and engine read under the 259 byte path");
        }else if(mode=="short-collision"){
            // These different 8-byte files have the same first 32 SHA-256 bits.
            std::array<std::uint64_t,2> values{46973,80183};
            std::array<Entry,2> entries{};
            std::array<std::string,2> stored{};
            auto body = [&](int i) { return std::span(reinterpret_cast<const std::uint8_t*>(&values[i]), sizeof(values[i])); };
            for (int i=0;i<2;++i) { cache::Hash h; h.Update(body(i)); entries[i]={true,8,h.Finish()}; }
            Check(entries[0]!=entries[1] && storage.Path(name,entries[0])==storage.Path(name,entries[1]),"real SHA prefix collision");
            auto first = std::async(std::launch::async,[&]{cache::Cache writer(storage.Root()); return writer.Store(name,entries[0],body(0),&stored[0]);});
            cache::Cache writer(storage.Root());
            Check(writer.Store(name,entries[1],body(1),&stored[1]) && first.get(),"concurrent collision publication");
            Check(stored[0]!=stored[1],"colliding strong digests kept independently");
            for (int i=0;i<2;++i) {
                Check(session.Begin(i+1,url,{{name,entries[i]}}),"begin matching collision body");Ready(session);
                const std::vector<std::uint8_t> wanted(body(i).begin(),body(i).end());
                Check(session.GetStatus().downloaded==0 && EqualVfs(fs,name,wanted),"collision resolves through full digest and real VFS");
                Check(session.Commit(),"commit collision mapping");
            }
            Check(Disk(stored[0])!=Disk(stored[1]),"both committed versions remain available");
        }else if(mode=="map-delta"){
            const std::string common="sprites/common.spr", extra="models/extra.mdl";
            const auto shared=base/"game"/common;
            fsys::create_directories(shared.parent_path());
            fsys::copy_file(base/"new.bin",shared);
            fsys::copy_file(base/"new.bin",base/"game"/extra);
            Check(session.Begin(1,url,{{common,next}}),"initial shared file");Ready(session);
            Check(session.Commit(),"commit shared file");
            Check(session.Begin(2,url,{{extra,next},{common,next}}),"add a native file");Ready(session);
            const auto& s=session.GetStatus();
            Check(s.checked==2 && s.profile.openReader.calls==3 && s.leased==1,
                  "shared file opens only in the final view");
            Check(session.Reset(),"cancel uncommitted view");
            Check(session.Begin(3,url,{{common,next},{extra,next}}),"retry cancelled view");Ready(session);
            Check(s.profile.openReader.calls==3 && session.Commit(),"cancelled catalog never becomes a hint");

            // A cache repair changes the mount. Damage the deferred file between
            // staging and final resolution, then require automatic HTTP repair.
            Check(storage.Store(name,next,bytes),"seed verified cache");
            {
                std::atomic<bool> cancelled{};
                const auto stored=storage.Path(name,next);
                overlay::Paths paths;
                for (std::size_t i=0;i<overlay::MountLanes;++i)
                    paths.emplace(i ? "models/alias"+std::to_string(i)+".mdl" : name,stored);
                auto plan=overlay::PlanMount(storage.Root(),{}, {},paths);
                Check(plan && !overlay::StageForVerification(*plan),"unverified plan cannot replace the view");
                paths.clear();
                for(std::size_t i=0;i+1<overlay::MountLanes;++i)
                    Check(overlay::CheckMountPaths(*plan,i,cancelled),"plan owns each input path");
                cancelled=true;
                Check(!overlay::CheckMountPaths(*plan,overlay::MountLanes-1,cancelled) &&
                      !overlay::StageForVerification(*plan) && EqualVfs(fs,name,old),"cancelled lane preserves GAME");
                cancelled=false;
                auto bad=overlay::PlanMount(storage.Root(),{}, {},{{name,storage.Root()+"/ffffffff.mdl"}});
                Check(bad && !overlay::CheckMountPaths(*bad,overlay::MountLanes-1,cancelled) &&
                      !overlay::StageForVerification(*bad) && EqualVfs(fs,name,old),"missing file rejects staging");
                Check(overlay::CheckMountPaths(*plan,overlay::MountLanes-1,cancelled) &&
                      overlay::StageForVerification(*plan) && EqualVfs(fs,name,bytes),"completed plan publishes once");
                Check(!overlay::StageForVerification(*plan) && EqualVfs(fs,name,bytes),"cannot replay a consumed plan");
                overlay::Clear();
            }
            Check(session.Begin(4,url,{{extra,next},{name,next},{common,next}}),"begin staged mount");
            const auto until=std::chrono::steady_clock::now()+5s;
            while(s.phase==update::Phase::checking && std::chrono::steady_clock::now()<until)session.Pump();
            Check(s.phase==update::Phase::verifying && s.profile.openReader.calls==1 && s.cached==1,
                  "only new binding probed before mount");
            Check(fsys::remove(shared),"remove deferred source");
            Ready(session);
            Check(s.checked==3 && s.downloaded==1 && s.profile.mount.calls==2 && s.profile.openReader.calls==7 &&
                  EqualVfs(fs,name,bytes) && EqualVfs(fs,common,bytes),"repair triggers a complete new final pass");
            Check(session.Changed().size()==2 && session.Reset(),"roll back both mounts");
            Check(EqualVfs(fs,name,old) && !fsys::exists(shared),"restore original view");
            fsys::copy_file(base/"old.bin",shared);
            Check(session.Begin(5,url,{{extra,next},{common,next},{name,next}}),"same-size deferred damage");Ready(session);
            Check(s.checked==3 && s.downloaded==0 && s.cached==2 && EqualVfs(fs,common,bytes) && Disk(shared)==old && session.Commit(),
                  "wrong same-size file repaired without overwriting GAME");
            Check(session.Begin(6,url,{{name,next},{extra,next}}),"retain just one binding");Ready(session);
            Check(s.checked==2 && s.profile.openReader.calls==2 && !s.leased && s.profile.mount.calls==1 &&
                  EqualVfs(fs,name,bytes) && EqualVfs(fs,common,old),"retained override only opened in final view");
            Check(session.Reset() && EqualVfs(fs,common,bytes),"undo partial binding change");
            Check(session.Begin(7,url,{{extra,next}}),"drop both active bindings");Ready(session);
            Check(s.checked==1 && s.profile.openReader.calls==1 && s.profile.mount.calls==1 &&
                  EqualVfs(fs,name,old) && EqualVfs(fs,common,old),"resolve shared file after removing bindings");
            Check(session.Reset(),"restore bindings before testing stale paths");
            const auto object=fsys::path(overlay::Capture().paths.at(name));
            const auto original=base/"game"/name;
            fsys::copy_file(base/"new.bin",original,fsys::copy_options::overwrite_existing);
            for (bool missing : {false,true}) {
                if (missing) Check(fsys::remove(object),"remove inherited cache object");
                else fsys::copy_file(base/"old.bin",object,fsys::copy_options::overwrite_existing);
                Check(session.Begin(missing?9:8,url,{{name,next},{extra,next}}),"reuse stale override");
                Ready(session);
                Check(!s.downloaded && s.checked==2 && !overlay::HasPaths() && EqualVfs(fs,name,bytes) &&
                      EqualVfs(fs,common,old),"stale override yields to verified underlying body");
                fsys::copy_file(base/"new.bin",object,fsys::copy_options::overwrite_existing);
                Check(session.Reset() && EqualVfs(fs,common,bytes),"cancel restores original bindings");
            }
            fsys::copy_file(base/"old.bin",original,fsys::copy_options::overwrite_existing);
        }else if(mode=="history" || mode=="history-legacy"){
            const bool legacy=mode=="history-legacy";
            const std::string common="models/shared.mdl";
            const std::string other=name.ends_with(".spr")?"sprites/alternate.spr":"models/alternate.mdl";
            fsys::create_directories(base/"game/models");
            fsys::copy_file(base/"new.bin",base/"game"/common);
            if(!name.ends_with(".spr"))fsys::copy_file(base/"third.bin",base/"game"/other);
            const std::vector<update::Resource> first{{common,next},{name,next}}, second{{common,next},{other,third}};
            auto admit=[&](const auto& entries,unsigned pass){
                update::Session fresh(storage.Root(),(base/"old").string());
                if(pass){
                    const auto until=std::chrono::steady_clock::now()+5s;
                    do {
                        Check(fresh.Begin(1,url,{{common,next}}),"wait for map record");
                        if(fresh.GetStatus().phase==update::Phase::verifying)break;
                        std::this_thread::sleep_for(1ms);
                    }while(std::chrono::steady_clock::now()<until);
                    Check(fresh.GetStatus().phase==update::Phase::verifying,"received last committed view");
                }
                Check(fresh.Begin(2,url,entries),"begin history case");Ready(fresh);
                const auto& s=fresh.GetStatus();
                Check(s.checked==2 && !s.downloaded && EqualVfs(fs,common,bytes) &&
                      EqualVfs(fs,entries.back().name,entries.back().name==name?bytes:newer),
                      "actual winners visible on each map");
                if(pass==1)Check(s.persisted==1 && s.hashedBytes==next.size,
                                 "different PAK range or file requires its own verified digest");
                if(pass==2)Check(s.persisted==2 && !s.hashedBytes,
                                 "unchanged map files survive a restart on a different map");
                if(legacy && pass==2)Check(s.profile.openReader.calls==2 && s.cached==1 && s.leased==1,
                                          "previous layout needs just one final VFS pass");
                Check(fresh.Commit(),"commit verified history");
            };
            admit(first,0);overlay::Clear();
            if(!legacy)admit(second,1);
            const auto before=Disk(base/"cache/verified.bin");
            admit(first,2);overlay::Clear();
            Check(before==Disk(base/"cache/verified.bin"),"unchanged history was not rewritten");
        }else if(mode.starts_with("prepare-")){
            const auto object=fsys::path(storage.Path(name,next)),original=base/"game"/name;
            Check(storage.Store(name,next,bytes),"seed content object");
            {
                update::Session seed(storage.Root());
                Check(seed.Begin(1,url,{{name,next}}),"seed override");Ready(seed);
                Check(seed.GetStatus().cached==1 && seed.Commit(),"publish real verified winner");
            }
            overlay::Clear();
            const auto memo=Disk(base/"cache/verified.bin");
            update::Session fresh(storage.Root());
            fresh.Prepare(12);fresh.CancelPreparation();
            Prepare(fresh,13);
            Check(EqualVfs(fs,name,old) && Disk(base/"cache/verified.bin")==memo,
                  "unfinished manifest cannot publish paths or proof");
            const auto& s=fresh.GetStatus();
            if(mode=="prepare-cancel")fresh.CancelPreparation();
            if(mode=="prepare-missing")Check(fsys::remove(object),"prepare released its file");
            if(mode=="prepare-damaged" || mode=="prepare-original"){
                const auto saved=fsys::last_write_time(object);
                fsys::copy_file(base/"old.bin",object,fsys::copy_options::overwrite_existing);
                fsys::last_write_time(object,saved);
                if(mode=="prepare-original")
                    fsys::copy_file(base/"new.bin",original,fsys::copy_options::overwrite_existing);
            }
            if(mode=="prepare-manifest")Check(storage.Store(name,third,newer),"seed alternative digest");
            const bool altered=mode=="prepare-manifest";
            Check(fresh.Begin(2,url,{{name,altered?third:next}},mode=="prepare-other"?14:13),
                  "begin after partial manifest");
            Ready(fresh);
            const bool available=!altered && mode!="prepare-cancel" && mode!="prepare-other";
            const bool repaired=mode=="prepare-missing" || mode=="prepare-damaged";
            Check(s.checked==1 && s.prepared==unsigned(available) && s.downloaded==unsigned(repaired) &&
                  EqualVfs(fs,name,altered?newer:bytes),"fresh winner verified independently of prior location");
            if(mode=="prepare-hit")
                Check(s.cached==1 && s.persisted==1 && s.profile.openReader.calls==1 &&
                      !s.profile.cacheOpen.calls && !s.hashedBytes,"one final lookup after preparation");
            if(mode=="prepare-original")
                Check(!overlay::HasPaths() && s.hashedBytes>=next.size,"bad override yielded to GAME after staging");
            if(repaired)Check(s.hashedBytes>=next.size && Disk(object)==bytes,"repaired contents read back");
            Check(fresh.Reset() && !overlay::HasPaths() && Disk(base/"cache/verified.bin")==memo,
                  "cancelled preparation and admission preserve the committed view");
            if(mode=="prepare-original")
                fsys::copy_file(base/"old.bin",original,fsys::copy_options::overwrite_existing);
        }else if(mode=="versions"){
            const auto original=base/"game"/name, memo=base/"cache/verified.bin";
            auto begin=[&](update::Session& fresh) {
                const auto end=std::chrono::steady_clock::now()+5s;
                do{
                    Check(fresh.Begin(1,url,{{name,next}}),"load persisted result");
                    if(fresh.GetStatus().phase==update::Phase::verifying)return;
                    std::this_thread::sleep_for(1ms);
                }while(std::chrono::steady_clock::now()<end);
                throw std::runtime_error("unbound catalog not loaded");
            };
            {
                update::Session fresh(storage.Root());
                Check(fresh.Begin(1,url,{{name,next}}),"seed full hash");Ready(fresh);
                Check(fresh.GetStatus().hashedBytes==next.size && fresh.Commit(),"seed committed winner");
            }
            const auto records=storage.ReadVerified();
            Check(records.size()==1 && records[0].digest==next.sha256 && records[0].revision.usn &&
                  records[0].revision.journal,"versioned file emitted under this Windows account");
            const auto sealed=Disk(memo);
            auto write=[&](const auto& data){
                std::ofstream out(memo,std::ios::binary|std::ios::trunc);
                out.write(reinterpret_cast<const char*>(data.data()),data.size());
                Check(bool(out),"write disposable sidecar fixture");
            };
            auto probe=[&](bool reuse){
                update::Session fresh(storage.Root());
                begin(fresh);Ready(fresh);
                const auto& s=fresh.GetStatus();
                Check(s.checked==1 && s.profile.openReader.calls==1 && s.downloaded==0 &&
                      s.persisted==unsigned(reuse) && s.hashedBytes==(reuse?0u:next.size) &&
                      EqualVfs(fs,name,bytes),"restart checks exact VFS identity or hashes the file");
                Check(fresh.Reset(),"uncommitted proof discarded");
            };
            probe(true);
            for(int i=0;i<6;++i){
                auto stale=records;
                if(i==0)++stale[0].revision.usn;
                if(i==1)++stale[0].revision.journal;
                if(i==2)++stale[0].stamp[6]; // PAK subrange
                if(i==3)++stale[0].stamp[10]; // file identifier
                if(i==4)stale[0].digest=third.sha256;
                if(i==5)stale.push_back(records.front()); // ambiguous duplicate
                Check(storage.WriteVerified(stale),"write stale fixture");
                const auto snapshot=Disk(memo);probe(false);
                Check(snapshot==Disk(memo),"cancel leaves previous sidecar untouched");
            }
            auto damaged=sealed;damaged[damaged.size()/2]^=0x10;write(damaged);probe(false);
            damaged.resize(17);write(damaged);probe(false);
            write(sealed);probe(true);
            const auto saved=fsys::last_write_time(original);
            fsys::copy_file(base/"old.bin",original,fsys::copy_options::overwrite_existing);
            fsys::last_write_time(original,saved);
            {
                update::Session fresh(storage.Root());begin(fresh);Ready(fresh);
                const auto& s=fresh.GetStatus();
                Check(s.hashedBytes>=next.size && s.downloaded==1 && !s.persisted &&
                      Disk(original)==old && EqualVfs(fs,name,bytes),"restored mtime cannot hide same-size damage");
                Check(fresh.Reset() && EqualVfs(fs,name,old),"repair can roll back");
            }
            Check(Disk(memo)==sealed,"failed consumer cannot publish new repair");
            fsys::copy_file(base/"new.bin",original,fsys::copy_options::overwrite_existing);
            fsys::last_write_time(original,saved);
            probe(false);
            {
                update::Session fresh(storage.Root());begin(fresh);Ready(fresh);
                Check(fresh.GetStatus().hashedBytes==next.size && fresh.Commit(),"same catalog can commit a new file version");
            }
            probe(true);
            Check(Disk(memo)!=sealed,"changed identity persisted");
            const auto replaced=base/"game"/"replacement.tmp";
            fsys::copy_file(base/"new.bin",replaced);
            fsys::last_write_time(replaced,saved);
            Check(!SameFile(FileInfo(original),FileInfo(replaced)),"distinct file with identical contents");
            Check(MoveFileExW(replaced.c_str(),original.c_str(),MOVEFILE_REPLACE_EXISTING)!=0,
                  "replace verified file with a different file ID");
            probe(false);
            Check(fsys::remove(memo),"drop optional proof file");
            fsys::create_directory(memo);
            {
                update::Session fresh(storage.Root());begin(fresh);Ready(fresh);
                Check(fresh.GetStatus().hashedBytes==next.size && !fresh.GetStatus().persisted &&
                      fresh.Commit(),"unwritable proof path still allows fully verified admission");
            }
            Check(fsys::is_directory(memo) && storage.ReadVerified().empty(),"writer never replaces directory");
            probe(false);
        }else if(mode=="catalog"){
            const auto original=base/"game"/name;
            { std::ofstream f(original,std::ios::binary|std::ios::trunc); f.write(reinterpret_cast<const char*>(bytes.data()),bytes.size()); }
            {
                update::Session fresh(storage.Root());
                Check(fresh.Begin(1,url,{{name,next}}),"begin original file");Ready(fresh);
                Check(fresh.GetStatus().downloaded==0 && fresh.Commit(),"commit original in place");
                Check(fresh.Begin(2,url,{{name,next}}),"begin unchanged view");Ready(fresh);
                Check(fresh.GetStatus().profile.openReader.calls==1 && fresh.GetStatus().hashedBytes==0,"single final lookup for original");
                const std::string extra="models/extra.mdl";
                fsys::copy_file(original,base/"game"/extra);
                Check(fresh.Begin(3,url,{{extra,next},{name,next}}),"add a temporary native resource");Ready(fresh);
                Check(fresh.Commit() && fresh.Begin(4,url,{{name,next}}),"reload without the native resource");Ready(fresh);
                Check(fresh.GetStatus().checked==1 && fresh.GetStatus().profile.openReader.calls==1 &&
                      fresh.GetStatus().profile.mount.calls==0 && fresh.Commit(),"manifest subset gets one final VFS pass");
            }
            auto catalog=Disk(base/"cache/index.bin");
            Check(catalog.size()==4+2+name.size()+4+32 && catalog[3]==2 && catalog[4]==0 &&
                  std::equal(next.sha256.begin(),next.sha256.end(),catalog.end()-32),
                  "committed catalog records the unbound file and entire digest");
            Check(!fsys::exists(storage.Path(name,next)),"correct original body never copied");
            { std::ofstream f(original,std::ios::binary|std::ios::trunc); f.write(reinterpret_cast<const char*>(old.data()),old.size()); }
            { std::ofstream f(base/"cache/index.bin",std::ios::binary|std::ios::trunc); f<<"torn catalog"; }
            const std::string extra="models/extra.mdl";
            const std::vector<update::Resource> mixed{{name,next},{extra,next}};
            {
                update::Session restarted(storage.Root());
                Check(restarted.Begin(3,url,mixed),"damaged catalog remains optional on restart");Ready(restarted);
                Check(restarted.GetStatus().downloaded==1 && EqualVfs(fs,name,bytes) && Disk(original)==old && restarted.Commit(),
                      "corrupt index and original repaired through HTTP without overwriting original");
            }
            overlay::Clear();
            const auto committed=Disk(base/"cache/index.bin");
            const auto second=4+2+extra.size()+4+32;
            Check(committed.size()==second+2+name.size()+4+32 && committed[4]==0 && committed[second]==1,
                  "flags follow sorted names despite reversed input order");
            {
                update::Session fresh(storage.Root());
                // Catalog loading is asynchronous. An unbound subset enters
                // verification directly once the worker has published it.
                const auto until=std::chrono::steady_clock::now()+5s;
                const auto& s=fresh.GetStatus();
                do {
                    if(!fresh.Begin(4,url,{{extra,next}}))throw std::runtime_error("catalog probe failed");
                    if(s.phase==update::Phase::verifying)break;
                    std::this_thread::sleep_for(1ms);
                } while(std::chrono::steady_clock::now()<until);
                Check(s.phase==update::Phase::verifying && fresh.Reset(),"disk hint loaded without a commit");
                Check(fresh.Begin(5,url,mixed),"restart with mixed bindings");Ready(fresh);
                Check(s.checked==2 && s.profile.openReader.calls==2 && s.cached==1 && s.leased==1 &&
                      s.profile.cacheOpen.calls==1 && s.hashedBytes==0 && s.persisted==2 &&
                      fresh.Changed()==std::vector<std::string>{name} && EqualVfs(fs,name,bytes),
                      "restart verifies compact and native winners without reading identical bodies");
                Check(fresh.Reset() && EqualVfs(fs,name,old),"cancel remount and restore GAME");
                fsys::copy_file(base/"old.bin",base/"game"/extra,fsys::copy_options::overwrite_existing);
                Check(storage.Store(extra,next,bytes) && fresh.Begin(6,url,mixed),"same-size damage after restart");Ready(fresh);
                Check(s.checked==2 && s.profile.openReader.calls==4 && s.cached==2 && !s.downloaded &&
                      EqualVfs(fs,extra,bytes) && Disk(base/"game"/extra)==old,
                      "stale ordinary hint still repairs and rechecks the entire final view");
            }
            Check(Disk(base/"cache/index.bin")==committed && EqualVfs(fs,extra,old),"cancel preserves committed hints");
            fsys::copy_file(base/"new.bin",base/"game"/extra,fsys::copy_options::overwrite_existing);
            // An index hint must never force HTTP or hide a valid original.
            // Test a same-length wrong candidate and an absent candidate.
            fsys::copy_file(base/"new.bin",original,fsys::copy_options::overwrite_existing);
            for(bool missing:{false,true}){
                const auto object=fsys::path(storage.Path(name,next));
                if(missing)Check(fsys::remove(object),"drop cached hint");
                else fsys::copy_file(base/"old.bin",object,fsys::copy_options::overwrite_existing);
                update::Session fresh(storage.Root());
                const auto until=std::chrono::steady_clock::now()+5s;
                do{
                    Check(fresh.Begin(8,url,{{extra,next}}),"wait for restart catalog");
                    if(fresh.GetStatus().phase==update::Phase::verifying)break;
                    std::this_thread::sleep_for(1ms);
                }while(std::chrono::steady_clock::now()<until);
                Check(fresh.GetStatus().phase==update::Phase::verifying && fresh.Begin(9,url,mixed),"stale compact hint");
                Ready(fresh);
                const auto& s=fresh.GetStatus();
                Check(!s.downloaded && !s.cached && s.profile.cacheOpen.calls==1 && s.profile.openReader.calls==3 &&
                      s.hashedBytes==(missing?2ull:3ull)*next.size && !overlay::HasPaths() && EqualVfs(fs,name,bytes) &&
                      fresh.Changed().empty() && fresh.Reset(),"stale binding falls back to the engine winner");
            }
            fsys::copy_file(base/"old.bin",original,fsys::copy_options::overwrite_existing);
            Check(storage.Store(name,next,bytes),"restore fixture cache");
            auto fallback=[&](const auto& invalid){
                { std::ofstream f(base/"cache/index.bin",std::ios::binary|std::ios::trunc);
                  f.write(reinterpret_cast<const char*>(invalid.data()),invalid.size());Check(bool(f),"write invalid hint"); }
                update::Session fresh(storage.Root());
                Check(fresh.Begin(7,url,mixed),"restart with invalid hint");Ready(fresh);
                Check(fresh.GetStatus().profile.openReader.calls==4 && EqualVfs(fs,name,bytes) && EqualVfs(fs,extra,bytes),
                      "invalid catalog falls back to full verification");
            };
            auto invalid=committed;invalid[4]=2;fallback(invalid);
            invalid=committed;invalid.pop_back();fallback(invalid);
            invalid=committed;invalid[3]=1;
            invalid.erase(invalid.begin()+second);invalid.erase(invalid.begin()+4);fallback(invalid);
        }else if(mode=="cache-hardlink"){
            const auto target=fsys::path(storage.Path(name,next));fsys::create_directories(target.parent_path());
            fsys::create_hard_link(base/"old-linked-source.bin",target);const auto before=FileInfo(base/"old-linked-source.bin");
            Check(SameFile(before,FileInfo(target)),"cache hardlink setup");
            Check(storage.Store(name,next,bytes),"atomic store succeeds over hardlink destination");
            Check(Disk(base/"old-linked-source.bin")==old,"hardlink source bytes preserved");
            Check(SameFile(before,FileInfo(base/"old-linked-source.bin")),"source file ID preserved");
            Check(!SameFile(before,FileInfo(target))&&Disk(target)==bytes,"destination replaced independently");
            Check(!storage.Store(name,next,old),"incorrect digest cannot replace valid cached target");
            Check(Disk(target)==bytes,"failed store leaves existing content intact");
        }else if(mode=="invalid"){
            Check(overlay::SafeName("resource/csol/wall/v1/WallUpgradeScheme.res"),"published wall scheme accepted");
            Check(overlay::SafeName("resource/csol/hud/v1/CsolHudScheme.res"),"published HUD scheme accepted");
            Check(overlay::SafeName("resource/csol/zecounter/v1/ZeCounterScheme.res"),"published counter scheme accepted");
            Check(!overlay::SafeName("resource/csol/zecounter/v2/ZeCounterScheme.res"),"unpublished counter revision rejected");
            Check(!overlay::SafeName("resource/csol/zecounter/v1/Other.res"),"arbitrary counter schemes rejected");
            Check(!overlay::SafeName("resource/csol/wall/v1/OtherScheme.res"),"arbitrary schemes remain rejected");
            for(const std::string bad:std::vector<std::string>{"../x.mdl","models/CON.mdl","models/x.mdl:ads","models/x.mdl.","models//x.mdl","models/.x.mdl","models/x.dll","resource/x.cfg","C:/x.mdl",std::string("models/")+std::string(260,'x')+".mdl"}){
                Check(!session.Begin(1,url,{{bad,next}}),"invalid manifest path rejected");
                Check(session.GetStatus().phase==update::Phase::failed,"invalid path fails before transfer");
            }
            Check(!session.Begin(1,url,{{name,next},{name,third}}),"conflicting manifest entries rejected");
            Check(!session.Begin(1,url,{{name,next},{"MODELS/UPDATE.MDL",third}}),"case collision rejected");
            Check(!session.Begin(0,url,{{name,next}}),"zero generation rejected");
            Check(!session.Begin(1,"file:///C:/tmp",{{name,next}}),"non-http URL rejected");
            const auto objectTail = storage.Path(name, next).size() - storage.Root().size();
            const auto baseLength = base.string().size() + 1;
            Check(baseLength + objectTail < MAX_PATH, "fixture can create a cache at the path boundary");
            const auto deepRoot = base / std::string(MAX_PATH - baseLength - objectTail, 'x');
            cache::Cache tooDeep(deepRoot.string());
            Check(!tooDeep.Store(name, next, bytes) && tooDeep.Error() == "Cached resource path exceeds host filesystem limit",
                  "physical cache path at MAX_PATH is rejected");
            Check(!fsys::exists(deepRoot) && !fsys::exists(base / "cache"), "invalid identities created no files");
        }else throw std::runtime_error("unknown mode");
        session.Reset();
        }
        std::cout<<"PASS "<<mode<<" "<<checks<<" checks\n";return 0;
    }catch(const std::exception& error){std::cerr<<"FAIL "<<mode<<" "<<checks<<" checks: "<<error.what()<<"\n";return 1;}
}
