// SPDX-License-Identifier: GPL-3.0-or-later
#include "identity.hpp"
#include "worker_status.hpp"
#include <cstdio>
#include <vector>

using namespace bing::rooms;
int checks;
#define CHECK(x) do { ++checks; if (!(x)) { std::printf("FAILED line %d: %s\n",__LINE__,#x); return 1; } } while(false)
int main() try {
    Winsock ws;
    Grades grades; grades.fill(6);
    // v3 clients predating classic challenges otherwise reject every room.
    constexpr MapMask sources=(1u<<1)|(1u<<4)|(1u<<5)|(1u<<11)|(1u<<13)|(1u<<17);
    static_assert(std::popcount(ChallengeMask)==8);
    for (unsigned i=0;i<grades.size();++i) {
        if (!FixedGrade(i)) continue;
        auto installed=grades;
        installed[i]=0;
        Lobby mixed(installed,2,sources|ChallengeMask);
        Member leader,oldPeer,viewer;
        Request q;
        Set(q.name,"队长");
        Set(q.title,"经典挑战");
        CHECK(mixed.Dispatch(leader,q,0) && mixed.Dispatch(viewer,q,0));
        q.capabilities=0;
        CHECK(mixed.Dispatch(oldPeer,q,0));
        auto request=[&](Member& person,Op op,Id id=0) {
            q.op=op;q.room=id;q.serial=person.last+1;
            Check(mixed.Dispatch(person,q,0),"classic dispatch");
            return person.result;
        };
        std::array<Byte,ControlLimit> buffer;
        auto readView=[&](Member& who) {
            const auto view=mixed.Snapshot(who);
            View decoded;
            Check(Decode({buffer.data(),Encode(view,buffer)},decoded),"classic view");
            return decoded;
        };
        q.map=Byte(i);q.limit=3;q.grade=1;q.classic=1;
        CHECK(request(oldPeer,Op::Create)==Result::Invalid);
        CHECK(request(leader,Op::Create)==Result::Ok);
        const auto id=leader.room;
        CHECK(readView(viewer).list[0].map==i && readView(viewer).list[0].classic==1);
        CHECK(readView(oldPeer).classicMaps==sources && !readView(oldPeer).count);
        CHECK(request(oldPeer,Op::Join,id)==Result::Gone);
        CHECK(request(viewer,Op::Join,id)==Result::Ok);
        CHECK(readView(viewer).current.map==i && readView(viewer).current.grade==1);
        q.grade=Byte(FixedGrade(i));
        CHECK(request(leader,Op::Change,id)==Result::Invalid);
        q.grade=1;q.map=11;
        CHECK(request(leader,Op::Change,id)==Result::Ok);
        CHECK(request(oldPeer,Op::Join,id)==Result::Ok);
        q.map=Byte(i);
        CHECK(request(leader,Op::Change,id)==Result::Invalid);
        auto* room=mixed.Find(id);
        room->info.phase=Phase::Playing;
        room->info.map=Byte(i); // worker reported the in-game vote winner
        const auto prior=readView(oldPeer);
        CHECK(Available(sources,prior.current.map) && prior.current.classic &&
              std::string_view(Maps[prior.current.map].bsp)==Maps[i].bsp);
        CHECK(readView(leader).current.map==i && room->info.map==i);
        auto bad=mixed.Snapshot(leader);
        bad.classicMaps|=1u<<28; // 117 does not have classic tables
        CHECK(!Decode({buffer.data(),Encode(bad,buffer)},bad));
    }
    for (auto classic : {0,1}) {
        constexpr MapMask finale=MapMask{1}<<TrapgateIndex;
        auto installed=grades;
        if (classic) installed[TrapgateIndex]=0; // independent classic installation
        Lobby mixed(installed,2,finale|(1u<<1));
        Member leader,oldPeer,viewer;
        Request q;
        Set(q.name,"队长");Set(q.title,"终章");
        CHECK(mixed.Dispatch(leader,q,0) && mixed.Dispatch(viewer,q,0));
        q.capabilities=ClassicChallenges;
        CHECK(mixed.Dispatch(oldPeer,q,0));
        auto request=[&](Member& who,Op op,Id id=0) {
            q.op=op;q.room=id;q.serial=who.last+1;
            Check(mixed.Dispatch(who,q,0),"finale dispatch");
            return who.result;
        };
        std::array<Byte,ControlLimit> packet{};
        auto view=[&](Member& who) {
            View decoded;
            auto length=Encode(mixed.Snapshot(who),packet);
            Check(Decode({packet.data(),length},decoded),"finale view");
            return decoded;
        };
        q.map=TrapgateIndex;q.limit=3;q.grade=1;q.classic=Byte(classic);
        CHECK(request(oldPeer,Op::Create)==Result::Invalid);
        CHECK(request(leader,Op::Create)==Result::Ok);
        const auto id=leader.room;
        CHECK(view(viewer).list[0].map==TrapgateIndex);
        CHECK(packet[45]==1 && packet[46]==2 && packet[47]==installed[TrapgateIndex]);
        const auto before=view(oldPeer);
        CHECK(!before.count && !before.grades[TrapgateIndex] && !(before.classicMaps&finale));
        CHECK(packet[45]==0 && packet[46]==2 && packet[47]==0);
        CHECK(request(oldPeer,Op::Join,id)==Result::Gone);
        q.map=1;
        CHECK(request(leader,Op::Change,id)==Result::Ok);
        CHECK(request(oldPeer,Op::Join,id)==Result::Ok);
        q.map=TrapgateIndex;
        CHECK(request(leader,Op::Change,id)==Result::Invalid);
        auto* room=mixed.Find(id);
        room->info.phase=Phase::Playing;
        room->info.map=TrapgateIndex;
        CHECK(view(oldPeer).current.map==1 && view(leader).current.map==TrapgateIndex);
        CHECK(room->info.map==TrapgateIndex);
    }
    Lobby lobby(grades,2,1u<<1);
    Member host,guest,other,fourth;
    Request req;
    Set(req.name,"测试队员");
    for (auto* m:{&host,&guest,&other,&fourth}) CHECK(lobby.Dispatch(*m,req,0));
    auto act=[&](Member& m,Op op,Id room=0,Id target=0) {
        req.serial=m.last+1;req.room=room;req.target=target;req.op=op;
        Check(lobby.Dispatch(m,req,6000),"dispatch");
        return m.result;
    };
    Set(req.title,"围栏小队");Set(req.password,"room");
    req.grade=6;req.limit=2;
    CHECK(act(host,Op::Create)==Result::Ok);
    auto first=host.room;
    CHECK(first && lobby.Dispatch(host,req,2000) && host.room==first);
    CHECK(act(host,Op::Create)==Result::Invalid);
    req.map=1;
    CHECK(act(other,Op::Create)==Result::Ok && other.room!=first);
    CHECK(act(guest,Op::Create)==Result::Full);
    req.password={};
    CHECK(act(guest,Op::Join,first)==Result::WrongPassword);
    Set(req.password,"room");
    CHECK(act(guest,Op::Join,first)==Result::RateLimit);
    CHECK(act(fourth,Op::Join,first)==Result::Ok);
    CHECK(act(fourth,Op::Kick,first,host.player.id)==Result::Denied);
    CHECK(act(host,Op::Start,first)==Result::NotReady);
    req.ready=1;
    CHECK(act(fourth,Op::Ready,first)==Result::Ok);
    CHECK(act(host,Op::Change,first)==Result::Ok && !fourth.player.ready);
    req.unlock=1;
    CHECK(act(host,Op::Change,first)==Result::Invalid && lobby.Find(first)->info.locked);
    req.password={};
    CHECK(act(fourth,Op::Change,first)==Result::Denied);
    CHECK(act(host,Op::Change,first)==Result::Ok && !lobby.Find(first)->info.locked && Read(lobby.Find(first)->password).empty());
    req.unlock=0;
    Set(req.password,"updated");
    CHECK(act(host,Op::Change,first)==Result::Ok && lobby.Find(first)->info.locked);
    req.password={};
    CHECK(act(host,Op::Change,first)==Result::Ok && Read(lobby.Find(first)->password)=="updated");
    CHECK(act(fourth,Op::Ready,first)==Result::Ok);
    // The mode belongs to the waiting room, not the person or a global grade.
    req.classic=1;
    CHECK(act(host,Op::Change,first)==Result::Invalid && fourth.player.ready);
    req.grade=1;req.map=0;
    CHECK(act(host,Op::Change,first)==Result::Invalid && fourth.player.ready);
    req.map=1;req.classic=2;
    CHECK(act(host,Op::Change,first)==Result::Invalid && fourth.player.ready);
    req.classic=1;
    CHECK(act(fourth,Op::Change,first)==Result::Denied);
    CHECK(act(host,Op::Change,first)==Result::Ok && !fourth.player.ready);
    CHECK(lobby.Snapshot(fourth).current.classic==1 && !lobby.Snapshot(other).current.classic);
    CHECK(act(host,Op::Start,first)==Result::NotReady);
    CHECK(act(fourth,Op::Ready,first)==Result::Ok);
    CHECK(act(host,Op::Start,first)==Result::Ok);
    req.classic=0;
    CHECK(act(host,Op::Change,first)==Result::Busy && lobby.Snapshot(fourth).current.classic);
    CHECK(WorkerStatus::Classic(WorkerStatus::Scene(16074,1,1,true)));
    CHECK(!WorkerStatus::Classic(WorkerStatus::Scene(16074,1,7)));
    CHECK((WorkerStatus::Scene(16074,1,1,true)>>16)==16074);
    CHECK(act(host,Op::Start,first)==Result::Busy);
    CHECK(act(host,Op::Transfer,first,fourth.player.id)==Result::Ok);
    CHECK(act(fourth,Op::Kick,first,host.player.id)==Result::Ok && host.result==Result::Kicked);
    CHECK(!host.room && fourth.room==first && lobby.Find(other.room)->info.count==1);
    std::array<Byte,ControlLimit> packet;
    auto v=lobby.Snapshot(guest);
    auto n=Encode(v,packet);
    View decoded;
    CHECK(Decode({packet.data(),n},decoded) && decoded.count==2);
    CHECK(decoded.list[0].classic==1 && !decoded.list[1].classic && decoded.classicMaps==(1u<<1));
    for (unsigned i=0;i<n;++i) CHECK(!Decode({packet.data(),i},decoded));
    for (unsigned kind=0;kind<5;++kind) {
        auto bad=v;
        if (kind==0) bad.list[0].classic=2;
        if (kind==1) bad.list[0].grade=2;
        if (kind==2) bad.version=1;
        if (kind==3) bad.classicMaps=0;
        if (kind==4) bad.classicMaps|=1u<<30;
        CHECK(Encode(bad,packet)==n && !Decode({packet.data(),n},decoded));
    }
    CHECK(act(fourth,Op::Leave,first)==Result::Ok && !lobby.Find(first));
    CHECK(lobby.Rooms()[0].info.phase==Phase::Closing);
    CHECK(act(guest,Op::Join,first)==Result::Gone);
    lobby.Drop(other);
    CHECK(!other.room && lobby.Rooms()[1].info.phase==Phase::Empty);
    req.grade=7;
    CHECK(act(other,Op::Create)==Result::Invalid);
    req.grade=2;req.map=255;
    CHECK(act(other,Op::Create)==Result::Invalid);
    req.map=0;req.limit=32;req.password={};
    CHECK(act(other,Op::Create)==Result::Ok);
    std::array<Member,31> players{};
    for (auto& m:players) {
        Request q;
        q.name=req.name;
        CHECK(lobby.Dispatch(m,q,0) && act(m,Op::Join,other.room)==Result::Ok);
    }
    CHECK(act(host,Op::Join,other.room)==Result::Full);
    n=Encode(lobby.Snapshot(other),packet);
    CHECK(Decode({packet.data(),n},decoded) && decoded.count==32);
    lobby.Drop(other);
    CHECK(lobby.Find(players[0].room)->info.leader==players[0].player.id);

    auto serverCtx=ServerIdentity(L"unit.identity");
    auto clientCtx=NewContext(false);
    Fingerprint saved{};
    for (int round=0;round<2;++round) {
        if (round) serverCtx=ServerIdentity(L"unit.identity");
        Channel client(clientCtx.get(),0,false),server(serverCtx.get(),client.Tag(),true);
        client.Start();
        for(int i=0;i<12 && !(client.Ready()&&server.Ready());++i) {
            client.Drain([&](Bytes p){server.Input(p,[](Bytes){});});
            server.Drain([&](Bytes p){client.Input(p,[](Bytes){});});
        }
        if (!server.Ready() || !client.Ready()) ERR_print_errors_fp(stderr);
        CHECK(client.Ready() && server.Ready());
        Fingerprint pin{};
        CHECK(client.Identity(pin) && (!round || saved==pin));
        saved=pin;
        unsigned received=0;
        client.Write({packet.data(),n});
        client.Drain([&](Bytes p){server.Input(p,[&](Bytes b){if (Decode(b,decoded)) ++received;});});
        CHECK(received==1 && decoded.count==32);
        Tunnel tx,rx;
        std::array<Byte,PacketLimit> original;
        for(unsigned j=0;j<original.size();++j) original[j]=Byte(j*31);
        for(unsigned len:{1u,8u,1088u,1089u,1400u,4096u,8192u}) {
            std::vector<std::vector<Byte>> frames;
            tx.Send(first,{original.data(),len},[&](Bytes a){frames.emplace_back(a.begin(),a.end());});
            std::reverse(frames.begin(),frames.end());
            unsigned deliveries=0;
            for(auto& frame:frames) {
                server.Write(frame);
                server.Drain([&](Bytes p){client.Input(p,[&](Bytes b){
                    rx.Receive(first+1,b,[&](Bytes){throw std::runtime_error("cross-room packet");});
                    rx.Receive(first,b,[&](Bytes data){
                        if (data.size()==len && !std::memcmp(data.data(),original.data(),len)) ++deliveries;
                    });
                });});
            }
            CHECK(deliveries==1);
        }
    }
    fs::remove(L"unit.identity");
    std::printf("%d checks passed, native DTLS, 32 members, routing, room lifecycle\n",checks);
    return 0;
} catch(const std::exception& e) {std::fprintf(stderr,"%s\n",e.what());return 1;}
