// SPDX-License-Identifier: GPL-3.0-or-later
#include "secure.hpp"
#include "client_api.hpp"
#include <atomic>
#include <thread>
#include <mutex>

namespace bing::rooms {
namespace {
fs::path Pins(const fs::path& profile) {
    if (!profile.empty()) {
        Check(profile.is_absolute() && Plain(profile),"invalid profile");
        return profile;
    }
    // Keep trust in the installation, outside all writable game VFS roots.
    // Two portable installs (including isolated tests) never share trust.
    wchar_t local[32768]{};
    const auto n=GetModuleFileNameW(nullptr,local,DWORD(std::size(local)));
    Check(n && n<std::size(local),"profile folder");
    auto path=fs::path(local).parent_path()/L".bingsang-room-servers";
    MakeDirectory(path);
    return path;
}
bool Trust(const fs::path& profile,const Endpoint& endpoint,Channel& channel) {
    Fingerprint finger{},saved{};
    Check(channel.Identity(finger),"peer identity unavailable");
    const auto file=Pins(profile)/(std::to_wstring(ntohl(endpoint.sin_addr.s_addr))+L"-"+
        std::to_wstring(ntohs(endpoint.sin_port))+L".pin");
    if (!fs::exists(file) && SaveNew(file,finger)) return true;
    DWORD n{};
    Check(SafeRead(file,saved,n) && n==saved.size(),"room profile read failed");
    return saved==finger;
}
struct Proxy {
    Socket game;
    Endpoint source{};
    Id room{};
    Tunnel tunnel;
    explicit Proxy(Id id):room(id) {game.Bind(Loop(0));}
    void Poll(Channel& channel) {
        std::array<Byte,PacketLimit> data;
        for (unsigned i=0;i<96;++i) {
            Endpoint sender{};
            auto n=game.Receive(data,&sender);
            if (n<0) break;
            if (!n || sender.sin_addr.s_addr!=htonl(INADDR_LOOPBACK) || !sender.sin_port) continue;
            if (!source.sin_port) source=sender;
            if (Key(sender)!=Key(source)) continue;
            tunnel.Send(room,Bytes{data.data(),std::size_t(n)},[&](Bytes b){channel.Write(b);});
        }
    }
    void Return(Bytes raw) {
        if (source.sin_port) tunnel.Receive(room,raw,[&](Bytes data){game.Send(data,&source);});
    }
};

class Client {
    const std::string ip_;
    unsigned port_;
    Name name_;
    fs::path profile_;
    std::mutex mutex_;
    ClientState state_{};
    Request queue_{};
    std::atomic_bool stopping_{false},retry_{false};
    std::thread thread_;
    void LinkState(Link value) {
        std::lock_guard lock(mutex_);
        state_={};
        state_.link=value;
        queue_={};
    }
    Link Serve() {
        Winsock winsock;
        const auto remote=Address(ip_.c_str(),port_);
        Socket wire;
        auto any=Loop(0);
        any.sin_addr.s_addr=INADDR_ANY;
        wire.Bind(any);
        wire.Connect(remote);
        auto context=NewContext(false);
        Channel channel(context.get(),0,false);
        std::unique_ptr<Proxy> proxy;
        Request poll,action;
        poll.name=name_;
        bool trusted=false;
        Tick received=Now(),next=0;
        Id sequence=0,ack=0;
        auto drain=[&] {channel.Drain([&](Bytes p){wire.Send(p);});};
        channel.Start();
        drain();
        while (!stopping_.load(std::memory_order_relaxed)) {
            auto now=Now();
            if (!channel.Alive() || now-received>(sequence?16000:10000)) return Link::Unreachable;
            channel.Timer();
            WSAPOLLFD reads[]={{wire.Get(),POLLRDNORM,0},{proxy?proxy->game.Get():INVALID_SOCKET,POLLRDNORM,0}};
            int ready=WSAPoll(reads,proxy?2:1,10);
            if (ready==SOCKET_ERROR) return Link::Fault;
            now=Now();
            if (ready && reads[0].revents) {
                std::array<Byte,MaxWire> packet;
                for (int i=0;i<128;++i) {
                    int count=wire.Receive(packet);
                    if (count<=0) break;
                    channel.Input({packet.data(),std::size_t(count)},[&](Bytes bytes) {
                        if (!trusted || bytes.empty()) return;
                        if (bytes[0]==Byte(Type::Payload)) {
                            if (proxy) proxy->Return(bytes);
                            return;
                        }
                        View view;
                        if (!Decode(bytes,view) || view.sequence<=sequence || view.reply<ack ||
                            view.reply>ack+unsigned(action.serial!=0)) return;
                        if (view.current.id) {
                            if (!Utf8(Read(view.current.title))) return;
                            for (unsigned j=0;j<view.count;++j) if (!Utf8(Read(view.players[j].name))) return;
                        } else {
                            for (unsigned j=0;j<view.count;++j) if (!Utf8(Read(view.list[j].title))) return;
                        }
                        sequence=view.sequence;
                        received=now;
                        if (proxy && (proxy->room!=view.current.id || view.current.phase!=Phase::Playing)) proxy.reset();
                        if (!proxy && view.current.phase==Phase::Playing && view.current.id)
                            proxy=std::make_unique<Proxy>(view.current.id);
                        const auto port=std::uint16_t(proxy?proxy->game.Port():0);
                        std::lock_guard lock(mutex_);
                        if (action.serial && view.reply==action.serial) {
                            ack=action.serial;
                            SecureZeroMemory(&action,sizeof(action));
                            action={};
                            state_.pending=false;
                        }
                        state_.view=view;
                        state_.link=Link::Online;
                        state_.proxyPort=port;
                    });
                    if (channel.Ready() && !trusted) {
                        if (!Trust(profile_,remote,channel)) return Link::ServerChanged;
                        trusted=true;
                    }
                }
            }
            if (trusted) {
                if (!action.serial) {
                    std::lock_guard lock(mutex_);
                    if (queue_.serial) {
                        action=queue_;
                        SecureZeroMemory(&queue_,sizeof(queue_));
                        queue_={};
                        next=0;
                    }
                }
                if (now>=next) {
                    channel.Write(AsBytes(action.serial?action:poll));
                    next=now+(action.serial || !sequence?280:proxy?1600:850);
                }
                if (proxy && reads[1].revents) proxy->Poll(channel);
            }
            drain();
        }
        if (trusted && sequence) {
            Request close;
            close.op=Op::Close;
            close.serial=ack+1;
            for (int i=0;i<3;++i) {
                channel.Write(AsBytes(close));
                if (action.serial) {auto again=close;again.serial++;channel.Write(AsBytes(again));}
                drain();
            }
        }
        return Link::Off;
    }
    void Run() {
        while (!stopping_) {
            try {LinkState(Serve());}
            catch (...) {LinkState(Link::Fault);}
            while (!stopping_ && !retry_.exchange(false)) Sleep(25);
        }
    }
public:
    Client(const char* ip,unsigned port,const Name& name,const wchar_t* profile):
        ip_(ip),port_(port),name_(name),profile_(profile?profile:L"") {
        state_.link=Link::Connecting;
        thread_=std::thread(&Client::Run,this);
    }
    ~Client() {stopping_=true;thread_.join();}
    bool Submit(const Request& request) {
        std::lock_guard lock(mutex_);
        if (state_.pending || state_.link!=Link::Online || request.op==Op::Poll ||
            request.op==Op::Close || request.op>Op::Change) return false;
        queue_=request;
        queue_.serial=state_.view.reply+1;
        if (!Valid(queue_.name)) queue_.name=name_;
        state_.pending=true;
        return true;
    }
    void Snapshot(ClientState& state) {
        std::lock_guard lock(mutex_);
        state=state_;
    }
    bool Retry() {
        std::lock_guard lock(mutex_);
        if (state_.link==Link::Online || state_.link==Link::Connecting) return false;
        state_.link=Link::Connecting;
        retry_=true;
        return true;
    }
};
const ClientAPI api{
    sizeof(ClientAPI),ClientInterfaceVersion,sizeof(Request),sizeof(ClientState),
    [](const char* ip,unsigned port,const Name* name,const wchar_t* profile)->void* {
        if (!ip || !name || !Valid(*name) || !Utf8(Read(*name)) || !port || port>65535) return nullptr;
        try {return new Client(ip,port,*name,profile);} catch (...) {return nullptr;}
    },
    [](void* c){delete static_cast<Client*>(c);},
    [](void* c,const Request* q){return c && q && static_cast<Client*>(c)->Submit(*q);},
    [](void* c,ClientState* s){if(c && s) static_cast<Client*>(c)->Snapshot(*s);},
    [](void* c){return c && static_cast<Client*>(c)->Retry();}
};
}
}
extern "C" __declspec(dllexport) const bing::rooms::ClientAPI* __cdecl BingSangRoomLink() {
    return &bing::rooms::api;
}
