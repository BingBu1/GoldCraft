// SPDX-License-Identifier: GPL-3.0-or-later
#include "network.hpp"
#include "client_api.hpp"
#include <cstdio>
#include <vector>
#include <string>

namespace {
using namespace bing::rooms;
struct Library {
    HMODULE module{};
    const ClientAPI* api{};
    explicit Library(const fs::path& path) {
        module=LoadLibraryExW(path.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        auto fn=module?reinterpret_cast<GetAPI>(GetProcAddress(module,"BingSangRoomLink")):nullptr;
        Check(fn && Compatible(api=fn()),"RoomLink ABI unavailable");
    }
    ~Library() {FreeLibrary(module);}
};
struct Session {
    const ClientAPI& api;
    void* handle{};
    ClientState state{};
    Socket game;
    unsigned endpoint{};
    Session(const Library& lib,unsigned port,const fs::path& dir,const char* label):api(*lib.api) {
        Name name{};
        Check(Set(name,label),"probe name");
        handle=api.open("127.0.0.1",port,&name,dir.c_str());
        Check(handle!=nullptr,"open");
    }
    Session(const Session&)=delete;
    ~Session(){api.destroy(handle);}
    template<class F> void Wait(F condition,const char* label,int timeout=15000) {
        auto end=Now()+timeout;
        do {
            api.snapshot(handle,&state);
            if (condition(state)) return;
            if (state.link==Link::Fault || state.link==Link::Unreachable || state.link==Link::ServerChanged ||
                state.view.result==Result::StartFailed) break;
            Sleep(20);
        } while (Now()<end);
        std::fprintf(stderr,"probe %s: link=%u result=%u state=%u room=%u ack=%u\n",label,
            unsigned(state.link),unsigned(state.view.result),unsigned(state.view.current.phase),state.view.current.id,state.view.reply);
        throw std::runtime_error(label);
    }
    void Ready() {Wait([](auto& s){return s.link==Link::Online && s.view.self;},"lobby");}
    void Action(Request q,Result expect=Result::Ok) {
        auto before=state.view.reply;
        if (!q.room && q.op!=Op::Create) q.room=state.view.current.id;
        Check(api.submit(handle,&q),"request queued");
        Check(!api.submit(handle,&q),"duplicate request accepted while pending");
        Wait([&](auto& s){return s.view.reply==before+1 && !s.pending;},"response");
        if (state.view.result!=expect) {
            std::fprintf(stderr,"op=%u result=%u expected=%u\n",unsigned(q.op),unsigned(state.view.result),unsigned(expect));
            throw std::runtime_error("unexpected server response");
        }
    }
    void Action(Op op,Id target=0,Result expect=Result::Ok) {
        Request q;
        q.op=op;q.target=target;q.ready=1;
        Action(q,expect);
    }
    void Play() {
        Wait([](auto& s){return s.view.current.phase==Phase::Playing && s.proxyPort;},"room startup",170000);
    }
    void Query(const char* map) {
        // The relay pins the first source address of this client. Reuse
        // it when checking a surviving room after a different one closes.
        if (!game || endpoint!=state.proxyPort) {
            game=Socket{};
            game.Bind(Loop(0));
            game.Connect(Loop(state.proxyPort));
            endpoint=state.proxyPort;
        }
        // The dedicated -nomaster fixture has no Steam server browser.
        // Use ReHLDS SVC_Ping directly and compare the room ticket against
        // the worker's live report, also checked through its HTTP endpoint.
        constexpr char ping[]="\xff\xff\xff\xffping\n";
        constexpr char reply[]="\xff\xff\xff\xffj";
        std::array<Byte,PacketLimit> data{};
        auto deadline=Now()+8000;
        for (auto next=Tick{};Now()<deadline;Sleep(15)) {
            if (Now()>=next) {game.Send(AsBytes(ping));next=Now()+600;}
            int n=game.Receive(data);
            if (n!=sizeof(reply) || std::memcmp(data.data(),reply,sizeof(reply))) continue;
            api.snapshot(handle,&state);
            Check(std::string_view(Maps[state.view.current.map].bsp)==map,"game reported another room's BSP");
            std::printf("Room %u: game ping returned on proxy %u, live ticket %d (%s).\n",
                state.view.current.id,state.proxyPort,Maps[state.view.current.map].ticket,map);
            return;
        }
        throw std::runtime_error("ReHLDS SVC_Ping timeout");
    }
};
}
int wmain(int argc,wchar_t** argv) try {
    setvbuf(stdout,nullptr,_IONBF,0);
    Check(argc==5,"usage: room_probe <absolute-DLL> <port> <profile> <mode>");
    Winsock sockets;
    Library lib(argv[1]);
    int port=_wtoi(argv[2]);
    Check(port>0 && port<65536,"invalid port");
    auto dir=fs::path(argv[3]);
    MakeDirectory(dir);
    auto mode=std::wstring_view(argv[4]);
    Session leader(lib,port,dir,"房主");
    if (mode==L"changed") {
        leader.Wait([](auto& s){return s.link==Link::ServerChanged && !s.view.self;},"changed certificate");
        std::puts("Changed identity blocked before lobby request.");
        return 0;
    }
    leader.Ready();
    auto grades=leader.state.view.grades;
    std::printf("Online, %u slots. Grades:",leader.state.view.capacity);
    for (unsigned i=0;i<grades.size();++i) std::printf(" %d=%u",Maps[i].ticket,grades[i]);
    std::putchar('\n');
    if (mode==L"list") return 0;
    Check(std::all_of(grades.begin(),grades.end(),[](Byte n){return n>0;}),"missing map");
    Request q;
    q.op=Op::Create;q.limit=10;q.grade=2;
    Set(q.title,"围栏训练队");
    if (mode==L"mixed" || mode.starts_with(L"legacy-")) {
        constexpr int tickets[]{16074,16075,16076,16079,16080,77,85,98,101,106,113,
                                60201,60202,60203,60204,60205,60206,60207,60208,60209};
        MapMask expected{};
        for (unsigned i=0;i<grades.size();++i)
            if (std::find(std::begin(tickets),std::end(tickets),Maps[i].ticket)!=std::end(tickets))
                expected|=MapMask{1}<<i;
        Check(leader.state.view.classicMaps==expected && std::popcount(expected)==20,"classic catalog");
        std::printf("Classic tickets: %u (including eight challenges)\n",unsigned(std::popcount(expected)));
        const auto check=[](const Session& peer,unsigned map,bool classic,unsigned grade) {
            const auto& room=peer.state.view.current;
            Check(room.map==map && room.classic==classic && room.grade==grade,"unexpected room rules");
        };
        if (mode.starts_with(L"legacy-")) {
            q.grade=1;q.classic=1;
            for (q.map=0;q.map<grades.size();++q.map)
                if (std::to_wstring(Maps[q.map].ticket)==mode.substr(7)) break;
            Check(Available(expected,q.map),"invalid classic test ticket");
            leader.Action(q);
            check(leader,q.map,true,1);
            leader.Action(Op::Start);
            leader.Play();
            leader.Query(Maps[q.map].bsp);
            check(leader,q.map,true,1);
            leader.Action(Op::Leave);
            std::puts("CLASSIC_OK");
            return 0;
        }
        Session second(lib,port,dir,"经典队"),viewer(lib,port,dir,"访客");
        second.Ready();viewer.Ready();
        q.map=13;
        leader.Action(q);
        Set(q.title,"经典生存队");
        second.Action(q);
        q.op=Op::Change;q.classic=1;
        second.Action(q,Result::Invalid);
        check(second,13,false,2);
        q.grade=1;
        second.Action(q);
        check(second,13,true,1);
        q.classic=0;q.grade=3;
        second.Action(q);
        check(second,13,false,3);
        q.classic=1;q.grade=1;
        second.Action(q);
        viewer.Wait([](auto& s){return s.view.count==2 && !s.view.list[0].classic &&
            s.view.list[1].classic && s.view.list[1].map==13;},"mixed lobby");
        // Exercise the waiting-room selector with a separate observer.
        for (unsigned i=0;i<grades.size();++i) {
            if (!FixedGrade(i)) continue;
            q.map=Byte(i);
            second.Action(q);
            check(second,i,true,1);
            viewer.Wait([&](auto& s){return s.view.count==2 && s.view.list[1].classic &&
                s.view.list[1].map==i && s.view.list[1].grade==1;},"challenge listing");
            q.classic=0;q.grade=Byte(FixedGrade(i));
            second.Action(q);
            check(second,i,false,FixedGrade(i));
            q.classic=1;q.grade=1;
        }
        q.map=13;
        second.Action(q);
        leader.Action(Op::Start);
        second.Action(Op::Start);
        leader.Play();second.Play();
        leader.Query("zs_trap");second.Query("zs_trap");
        check(leader,13,false,2);
        check(second,13,true,1);
        Check(leader.state.proxyPort!=second.state.proxyPort,"shared proxy");
        q.classic=0;q.grade=2;
        second.Action(q,Result::Busy);
        leader.Action(Op::Leave);
        viewer.Wait([](auto& s){return s.view.count==1 && s.view.list[0].classic;},"remaining room");
        second.Query("zs_trap");
        check(second,13,true,1);
        second.Action(Op::Leave);
        viewer.Wait([](auto& s){return s.view.count==0;},"both closed");
        std::puts("MIXED_OK");
        return 0;
    }
    if (mode==L"lobby-ui") {
        // Local UI exercise. The test directory coordinates teardown even if
        // the graphical client stops early. Neither session starts a match.
        Check(leader.state.view.capacity>=2 && !leader.state.view.count,"requires an empty two-room fixture");
        Check(!fs::exists(dir/"release"),"stale lobby fixture");
        Session publicHost(lib,port,dir,"守卫");
        publicHost.Ready();
        Request locked=q;
        Set(locked.password,"1234");
        Set(locked.title,"围栏小队");
        leader.Action(locked);
        q.map=2;
        Set(q.title,"失落之城 · 一起通关");
        publicHost.Action(q);
        Check(leader.state.view.current.number==1 && publicHost.state.view.current.number==2,"unexpected slot order");
        std::puts("LOBBY_UI_READY");
        unsigned previous=0;
        const auto end=Now()+300000;
        while (!fs::exists(dir/"release") && Now()<end) {
            for (auto* peer:{&leader,&publicHost}) peer->api.snapshot(peer->handle,&peer->state);
            auto joined=[](const auto& s) {return s.state.view.current.id && s.state.view.count>1;};
            const auto& first=leader.state.view;
            const auto& second=publicHost.state.view;
            unsigned current=unsigned(joined(leader)) | unsigned(joined(publicHost))*2;
            if (joined(leader) && first.players[1].ready) current|=4;
            if (joined(publicHost) && second.players[1].ready) current|=8;
            if (first.current.id && first.self!=first.current.leader) current|=16;
            if (second.current.id && second.self!=second.current.leader) current|=32;
            if (current!=previous) {
                std::printf("locked=%u open=%u ready=%u,%u transferred=%u,%u\n",current&1,(current>>1)&1,
                    (current>>2)&1,(current>>3)&1,(current>>4)&1,(current>>5)&1);
                previous=current;
            }
            if (joined(leader) && first.players[1].ready && first.self==first.current.leader) {
                leader.Action(Op::Transfer,first.players[1].id);
                leader.Action(Op::Ready);
                std::puts("LOBBY_UI_TRANSFERRED");
            }
            Sleep(45);
        }
        Check(fs::exists(dir/"release"),"lobby fixture timed out");
        for (auto* peer:{&leader,&publicHost})
            if (peer->state.view.current.id) peer->Action(Op::Leave);
        return 0;
    }
    if (mode==L"invite") {
        leader.Action(q);
        leader.Wait([](auto& s){return s.view.count==2;},"manual UI join",150000);
        leader.Action(Op::Transfer,leader.state.view.players[1].id);
        leader.Action(Op::Ready);
        leader.Wait([](auto& s){return s.view.count==1 || s.view.result==Result::Kicked ||
            s.view.current.phase==Phase::Playing;},"UI play",150000);
        return 0;
    }
    if (mode==L"classic" || mode==L"paired") {
        q.map=13;q.grade=4;
        leader.Action(q);
        leader.Action(Op::Start);
        leader.Play();
        Check(leader.state.view.current.map==13 && leader.state.view.current.grade==4,"ticket normalization");
        leader.Query("zs_trap");
        if (mode==L"paired") {
            // Keep a real first worker while the graphical client opens a
            // second room. A bounded, test-only barrier releases the slot.
            Check(!fs::exists(dir/"release"),"stale paired fixture");
            auto id=leader.state.view.current.id;
            auto end=Now()+240000;
            std::puts("PAIRED_READY");
            do {
                leader.api.snapshot(leader.handle,&leader.state);
                const auto& current=leader.state.view.current;
                Check(leader.state.link==Link::Online && current.id==id &&
                    current.phase==Phase::Playing && current.map==13 && current.grade==4,
                    "first worker changed with second room");
                if (fs::exists(dir/"release")) break;
                Sleep(125);
            } while (Now()<end);
            Check(fs::exists(dir/"release"),"paired fixture timed out");
        }
        leader.Action(Op::Leave);
        return 0;
    }
    Set(q.password,"1234");
    leader.Action(q);
    Id room=leader.state.view.current.id;
    Session guest(lib,port,dir,"队员"),other(lib,port,dir,"另一队"),extra(lib,port,dir,"观察");
    guest.Ready();other.Ready();extra.Ready();
    q.op=Op::Join;q.room=room;
    q.password={};
    guest.Action(q,Result::WrongPassword);
    Set(q.password,"1234");
    Sleep(1050);
    guest.Action(q);
    guest.Action(Op::Start,0,Result::Denied);
    leader.Action(Op::Start,0,Result::NotReady);
    guest.Action(Op::Ready);
    extra.Action(q);
    leader.Action(Op::Kick,extra.state.view.self);
    extra.Wait([](auto& s){return !s.view.current.id && s.view.result==Result::Kicked;},"kick");
    leader.Action(Op::Transfer,guest.state.view.self);
    leader.Action(Op::Ready);
    q.op=Op::Create;q.room=0;q.map=1;q.grade=3;q.password={};
    Set(q.title,"魔方训练队");
    other.Action(q);
    Check(other.state.view.current.id!=room,"duplicate room");
    extra.Wait([](auto& s){return s.view.count==2 && !s.view.current.id;},"list");
    std::puts("Four peers: password, permissions, readiness, leader transfer, kick, independent rooms passed.");
    if (mode==L"control") return 0;
    Check(mode==L"dual","invalid mode");
    guest.Action(Op::Start);
    other.Action(Op::Start);
    leader.Play();guest.Play();other.Play();
    Check(leader.state.view.current.id==room && guest.state.view.current.id==room &&
          other.state.view.current.id!=room && other.state.view.current.map==1 &&
          leader.state.view.current.grade==2 && other.state.view.current.grade==3,"wrong worker");
    leader.Query("zs_trap");
    guest.Query("zs_trap");
    other.Query("zs_chaos");
    q.op=Op::Join;q.room=other.state.view.current.id;
    extra.Action(q);
    extra.Play();
    extra.Query("zs_chaos");
    std::puts("DUAL_READY");
    Sleep(16000);
    guest.Action(Op::Kick,leader.state.view.self);
    leader.Wait([](auto& s){return !s.proxyPort && s.view.result==Result::Kicked;},"revoke active relay");
    guest.Action(Op::Leave);
    extra.Wait([](auto& s){return s.view.current.map==1 && s.proxyPort && s.view.count==2;},"other room survived");
    Sleep(3000);
    other.Action(Op::Leave);
    extra.Wait([](auto& s){return s.view.current.leader==s.view.self;},"leader inherited");
    extra.Action(Op::Leave);
    leader.Wait([](auto& s){return !s.view.count;},"empty lobby");
    std::puts("Both rooms vacated. Independent game traffic verified.");
    return 0;
} catch (const std::exception& e) {std::fprintf(stderr,"probe failed: %s\n",e.what());return 1;}
