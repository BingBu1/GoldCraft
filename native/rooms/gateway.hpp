// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "host.hpp"
#include "secure.hpp"
#include <unordered_map>
#include <cstdio>

namespace bing::rooms {
namespace detail {
inline bool Gameplay(Bytes bytes) {
    // Arbitrary control packets, RCON and remote admin commands do not
    // belong to a player tunnel. ReHLDS still validates every game packet.
    if (bytes.size()<4) return false;
    if (bytes[0]!=0xff || bytes[1]!=0xff || bytes[2]!=0xff || bytes[3]!=0xff) return true;
    std::string_view line(reinterpret_cast<const char*>(bytes.data()+4),bytes.size()-4);
    return line.starts_with("getchallenge") || line.starts_with("connect ") ||
        line.starts_with("challenge ") || line.starts_with("TSource Engine Query") ||
        line.starts_with("details") || line.starts_with("ping") || line.starts_with("infostring");
}
struct Relay {
    Id room;
    Socket socket;
    Tunnel tunnel;
    Relay(Id id,Id client,unsigned port):room(id) {
        auto local=Loop(0);
        // A separate source address per membership keeps GoldSrc's per-address
        // connection state distinct even when players share a public NAT.
        local.sin_addr.s_addr=htonl(0x7f000100u+1u+(client%0xfc00u));
        socket.Bind(local);
        socket.Connect(Loop(port));
    }
};
struct Peer {
    Endpoint remote;
    Member member;
    Channel channel;
    std::unique_ptr<Relay> relay;
    Tick created,last,window{},control{},game{};
    unsigned packets{},actions{};
    bool refresh{},closed{};
    Peer(SSL_CTX* ctx,Id id,const Endpoint& e,Tick now):
        remote(e),channel(ctx,id,true),created(now),last(now){}
};
}

class Gateway {
    using Peer=detail::Peer;
    using Relay=detail::Relay;
    const Settings& s_;
    Slots& workers_;
    Lobby lobby_;
    Socket& wire_;
    SSL_CTX* context_;
    std::unordered_map<std::uint64_t,std::unique_ptr<Peer>> peers_;
    std::vector<WSAPOLLFD> reads_;
    std::vector<Peer*> order_;
    Tick status_{},handshake_{};
    unsigned attempts_{};
    bool dirty_{};
    void Flush(Peer& p) {
        p.channel.Drain([&](Bytes b){wire_.Send(b,&p.remote);});
    }
    void Notify(Peer& p) {
        if (!p.member.player.id || !p.channel.Ready()) return;
        std::array<Byte,ControlLimit> packet;
        auto size=Encode(lobby_.Snapshot(p.member),packet);
        if (size) p.channel.Write({packet.data(),size});
        p.refresh=false;
    }
    Room* Playing(Peer& p) {
        auto* room=lobby_.Find(p.member.room);
        return room && room->info.phase==Phase::Playing &&
            workers_[room->info.number-1].state==State::Running && room->Find(p.member.player.id)==&p.member?room:nullptr;
    }
    void Drop(Peer& p) {
        dirty_|=p.member.room!=0;
        lobby_.Drop(p.member);
        p.relay.reset();
        p.closed=true;
    }
    void Process(Peer& p,Bytes b,Tick now) {
        if (p.closed || b.empty()) return;
        if (b[0]==Byte(Type::Payload)) {
            if (auto* r=Playing(p);r && p.relay && p.relay->room==r->info.id) {
                p.relay->tunnel.Receive(r->info.id,b,[&](Bytes game){
                    if (detail::Gameplay(game) && p.relay->socket.Send(game)) p.game=now;
                });
            }
            return;
        }
        if (b.size()!=sizeof(Request) || b[0]!=Byte(Type::Request) || ++p.actions>12) return;
        Request q;
        std::memcpy(&q,b.data(),sizeof(q));
        if (!Utf8(Read(q.title)) || !Utf8(Read(q.name)) || !Utf8(Read(q.password))) return;
        auto old=p.member.last;
        auto previous=p.member.room;
        if (!lobby_.Dispatch(p.member,q,now)) return;
        p.last=now;
        if (q.op==Op::Close && q.serial==p.member.last && p.member.result==Result::Ok) {Drop(p);return;}
        if (previous!=p.member.room) {
            p.relay.reset();
            p.game=now;
        }
        dirty_|=p.member.last!=old && p.member.result==Result::Ok;
        p.refresh=true;
    }
    void Receive(Tick now) {
        std::array<Byte,MaxWire> data;
        for (unsigned j=0;j<384;++j) {
            Endpoint sender{};
            int n=wire_.Receive(data,&sender);
            if (n<0) {
                if (WSAGetLastError()==WSAEMSGSIZE) continue;
                break;
            }
            Bytes bytes{data.data(),std::size_t(n)};
            Envelope tag{};
            if (!Tagged(bytes,tag)) continue;
            auto key=Key(sender);
            auto found=peers_.find(key);
            if (found==peers_.end()) {
                if (bytes.size()<sizeof(tag)+25 || data[sizeof(tag)]!=22 || data[sizeof(tag)+13]!=1 ||
                    peers_.size()>=MaxMembers*MaxRooms+128) continue;
                if (now-handshake_>=1000) {handshake_=now;attempts_=0;}
                if (++attempts_>80) continue;
                try {
                    auto p=std::make_unique<Peer>(context_,tag.link,sender,now);
                    found=peers_.emplace(key,std::move(p)).first;
                } catch (...) {continue;}
            }
            auto& p=*found->second;
            if (p.channel.Tag()!=tag.link || p.closed) continue;
            if (now-p.window>=1000) {p.packets=0;p.actions=0;p.window=now;}
            if (++p.packets>(p.member.player.id?800:48)) continue;
            p.channel.Input(bytes,[&](Bytes raw){Process(p,raw,now);});
            Flush(p);
        }
    }
    void Route(Peer& p) {
        auto* room=Playing(p);
        if (!room || !p.relay || p.relay->room!=room->info.id || p.closed) return;
        std::array<Byte,PacketLimit> data;
        for (int j=0;j<64;++j) {
            int n=p.relay->socket.Receive(data);
            if (n<=0) break;
            p.relay->tunnel.Send(p.member.room,Bytes{data.data(),std::size_t(n)},[&](Bytes b){p.channel.Write(b);});
            Flush(p);
        }
    }
    void Workers(Tick now) {
        unsigned index=0;
        for (Room& room:lobby_.Rooms()) {
            auto& worker=workers_[index++];
            auto& info=room.info;
            if (info.phase==Phase::Empty) continue;
            if (info.phase==Phase::Waiting) {
                if (now-room.since>15*60*1000) {room.End(Result::Idle);dirty_=true;}
                continue;
            }
            const auto state=worker.state.load();
            if (state==State::Idle) {
                if (info.phase==Phase::Starting) worker.Launch(s_,info);
                else if (info.phase==Phase::Closing) room={};
            } else if (state==State::Failed || state==State::Ended) {
                const auto reason=info.phase==Phase::Starting?Result::StartFailed:Result::Stopped;
                room.End(reason);
                worker.Reset();
                room={};
                dirty_=true;
            } else if (info.phase==Phase::Closing) worker.stop=true;
            else if (state==State::Retiring) {
                room.End(info.phase==Phase::Starting?Result::StartFailed:Result::Stopped);
                dirty_=true;
            } else if (state==State::Running) {
                if (info.phase!=Phase::Playing) {
                    info.phase=Phase::Playing;
                    room.since=now;
                    dirty_=true;
                }
                unsigned scene=worker.scene.load();
                if ((scene>>16)!=unsigned(Maps[info.map].ticket) || (scene&255)!=info.grade) {
                    for (unsigned i=0;i<std::size(Maps);++i) {
                        if (unsigned(Maps[i].ticket)==(scene>>16) && WorkerStatus::Classic(scene)==bool(info.classic) &&
                            ValidSelection(s_.grades,s_.classicMaps,i,Byte(scene),info.classic)) {
                            info.map=Byte(i);
                            info.grade=Byte(scene);
                            dirty_=true;
                            break;
                        }
                    }
                }
            }
        }
    }
    void Refresh(Tick now) {
        for (auto it=peers_.begin();it!=peers_.end();) {
            auto& p=*it->second;
            if (!p.channel.Ready()) p.channel.Timer();
            if (p.closed || !p.channel.Alive() || now-p.last>(p.member.player.id?24000:6500)) {
                Drop(p);
                it=peers_.erase(it);
                continue;
            }
            auto* r=Playing(p);
            if (!r || (p.relay && p.relay->room!=r->info.id)) p.relay.reset();
            if (r && !p.relay) {
                try {
                    p.relay=std::make_unique<Relay>(r->info.id,p.member.player.id,s_.gameBase+r->info.number-1);
                    p.game=now;
                } catch (...) {
                    lobby_.Drop(p.member);
                    p.member.result=Result::StartFailed;
                    dirty_=true;
                }
            }
            if (p.relay && now-p.game>5*60*1000) {
                p.relay.reset();
                lobby_.Drop(p.member);
                p.member.result=Result::Idle;
                dirty_=true;
            }
            ++it;
        }
        for (auto& [key,ptr]:peers_) {
            Peer& p=*ptr;
            if (dirty_ || p.refresh) Notify(p);
            Flush(p);
        }
        dirty_=false;
    }
public:
    Gateway(const Settings& s,Slots& workers,Socket& wire,SSL_CTX* ctx):
        s_(s),workers_(workers),lobby_(s.grades,Byte(s.capacity),s.classicMaps),wire_(wire),context_(ctx) {
        peers_.reserve(MaxMembers*MaxRooms+128);
        reads_.reserve(MaxMembers*MaxRooms+1);
        order_.reserve(MaxMembers*MaxRooms);
    }
    void TickOnce(Downloads& downloads) {
        reads_.clear();order_.clear();
        reads_.push_back({wire_.Get(),POLLRDNORM,0});
        for (auto& [key,ptr]:peers_) if (ptr->relay) {
            reads_.push_back({ptr->relay->socket.Get(),POLLRDNORM,0});
            order_.push_back(ptr.get());
        }
        const int n=WSAPoll(reads_.data(),ULONG(reads_.size()),20);
        Check(n!=SOCKET_ERROR,"room UDP poll");
        auto now=Now();
        if (n && reads_[0].revents) Receive(now);
        if (n) for (unsigned i=0;i<order_.size();++i)
            if (reads_[i+1].revents) Route(*order_[i]);
        Workers(now);
        Refresh(now);
        if (now>=status_) {
            unsigned rooms=0,online=0;
            for (auto& room:lobby_.Rooms()) if (room.Active()) {++rooms;online+=room.info.count;}
            downloads.Status(online,rooms);
            status_=now+1000;
        }
    }
    void Close() {
        for (auto& room:lobby_.Rooms()) if (room.Active()) room.End(Result::Stopped);
        for (auto& [key,p]:peers_) {Notify(*p);Flush(*p);}
        for (auto& worker:workers_) worker.stop=true;
    }
};
}
