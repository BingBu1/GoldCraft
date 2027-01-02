// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../csol/scenario/core/classic_maps.hpp"
#include "../csol/scenario/core/classic_survival.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <span>
#include <string_view>
#include <type_traits>

namespace bing::rooms {
using Byte=std::uint8_t;
using Id=std::uint32_t;
using Bytes=std::span<const Byte>;
constexpr unsigned MaxRooms=12, MaxMembers=32, ControlLimit=1152, WireLimit=1100;
// v3 appends nine catalog slots to View. All v2 indices remain stable.
constexpr std::uint16_t Version=3;

struct Map { int ticket; const char* bsp; const wchar_t* title; };
// Protocol indices are stable. Variant tickets use their full base BSP.
inline constexpr Map Maps[]={
    {76,"zs_trap",L"地狱围栏 · 5 关"}, {85,"zs_chaos",L"生化魔方"},
    {74,"zs_lostcity",L"失落之城 · 5 关"}, {75,"zs_2gate",L"黑暗之门 · 5 关"},
    {77,"zs_lastclue",L"异乱之战"}, {98,"zs_deadend",L"穷途末路"},
    {101,"zs_nightmare",L"噩梦之末 · 原版"}, {106,"zs_trace",L"剧毒之伤"},
    {113,"zs_decoy",L"致命陷阱"}, {146,"zs_evacuate1",L"灾难先兆"},
    {255,"at_attack",L"进击的巨人"}, {16074,"zs_lostcity",L"失落之城 · 50 关"},
    {16075,"zs_2gate",L"黑暗之门 · 20 关"}, {16076,"zs_trap",L"地狱围栏 · 50 关"},
    {16086,"zs_lostcity",L"失落之城 · 入门"}, {16079,"zs_lostcity",L"失落之城 · 噩梦"},
    {16087,"zs_2gate",L"黑暗之门 · 入门"}, {16080,"zs_2gate",L"黑暗之门 · 噩梦"},
    {60101,"zs_nightmare_event",L"噩梦之末 · 泰迪熊"}, {60102,"zs_nightmare_lightzombie",L"噩梦之末 · 僵尸少女"},
    {60201,"zs_lostcity",L"失落之城 · 深渊"}, {60202,"zs_lostcity",L"失落之城 · 黑暗深渊"},
    {60203,"zs_2gate",L"黑暗之门 · 噩梦再临"}, {60204,"zs_trap",L"地狱围栏 · 噩梦"},
    {60205,"zs_trap",L"地狱围栏 · 深渊"}, {60206,"zs_lastclue",L"异乱之战 · 噩梦MAX"},
    {60207,"zs_chaos",L"生化魔方 · 噩梦MAX"}, {60208,"zs_deadend",L"穷途末路 · 噩梦MAX"},
    {117,"zs_angra",L"母巢之战 · 原版"},
    {60209,"zs_trapgate",L"灾厄之章Ⅲ(终章)"}
};
using Grades=std::array<Byte,std::size(Maps)>;
using MapMask=std::uint32_t;
static_assert(std::size(Maps)<32);
constexpr bool Available(MapMask mask,unsigned map) {
    return map<std::size(Maps) && (mask & (MapMask{1}<<map))!=0;
}
constexpr unsigned FixedGrade(unsigned map) {
    return map<std::size(Maps) ? csol::scenario::TicketGrade(Maps[map].ticket,0) : 0;
}
constexpr unsigned SelectGrade(const Grades& grades,unsigned map,unsigned grade) {
    if (map>=grades.size() || !grades[map]) return 0;
    const auto fixed=FixedGrade(map);
    if (fixed) return fixed<=grades[map] ? fixed : 0;
    return std::clamp(grade,1u,unsigned(grades[map]));
}
constexpr bool ValidSelection(const Grades& grades,MapMask installed,unsigned map,unsigned grade,unsigned classic) {
    if (map>=grades.size() || !grade || classic>1) return false;
    // The two catalogs use independent table files on the same physical map.
    return classic ? grade==1 && Available(installed,map) && csol::scenario::FindClassicMap(Maps[map].ticket) :
        grade==SelectGrade(grades,map,grade);
}
// Older v3 peers reject the entire view if a fixed-grade ticket is in
// classicMaps. Negotiate that capability in the existing spare request byte.
constexpr Byte ClassicChallenges=1, TrapgateCatalog=2;
constexpr unsigned TrapgateIndex=29;
static_assert(std::size(Maps)==TrapgateIndex+1 && Maps[TrapgateIndex].ticket==60209);
inline constexpr MapMask ChallengeMask=[] {
    MapMask mask{};
    for (unsigned i=0;i<std::size(Maps);++i)
        if (FixedGrade(i)) mask|=MapMask{1}<<i;
    return mask;
}();
enum class Type:Byte { Request=1,View,Payload };
enum class Op:Byte { Poll,Create,Join,Ready,Start,Leave,Transfer,Kick,Close,Change };
enum class Phase:Byte { Empty,Waiting,Starting,Playing,Closing };
enum class Result:Byte { Ok,Gone,Full,Denied,WrongPassword,Invalid,Busy,NotReady,
    StartFailed,Kicked,Idle,Stopped,RateLimit,Count };
enum class Link:Byte { Off,Connecting,Online,Unreachable,ServerChanged,Fault };
template<std::size_t N> using Text=std::array<char,N>;
using Name=Text<24>;
using Title=Text<40>;
using Password=Text<33>;
template<std::size_t N> std::string_view Read(const Text<N>& s) {
    return {s.data(),std::size_t(std::find(s.begin(),s.end(),'\0')-s.begin())};
}
template<std::size_t N> bool Set(Text<N>& s,std::string_view text) {
    if (text.size()>=N || text.find('\0')!=text.npos) return false;
    s.fill(0);
    std::copy(text.begin(),text.end(),s.begin());
    return true;
}
template<std::size_t N> bool Valid(const Text<N>& s,bool empty=false) {
    const auto text=Read(s);
    if (text.size()>=N || (!empty && text.find_first_not_of(' ')==text.npos)) return false;
    if (!std::all_of(s.begin()+text.size(),s.end(),[](char c){return c==0;})) return false;
    for (unsigned char c:text) if (c<32 || c==127) return false;
    return true;
}
struct Request {
    Type type{Type::Request};
    Op op{};
    std::uint16_t version{Version};
    Id serial{},room{},target{};
    Byte map{},grade{},limit{},ready{};
    Name name{};
    Title title{};
    Password password{};
    Byte unlock{},classic{},capabilities{ClassicChallenges|TrapgateCatalog};
};
struct Listing {
    Id id{},leader{};
    Title title{};
    Byte number{},map{},grade{},limit{},count{},locked{};
    Phase phase{};
    Byte classic{};
};
struct Player { Id id{}; Name name{}; Byte ready{},reserved[3]{}; };
struct View {
    Type type{Type::View};
    Result result{};
    std::uint16_t version{Version};
    Id reply{},self{},sequence{};
    Grades grades{};
    Byte count{},capacity{},reserved[4]{};
    MapMask classicMaps{};
    Listing current{};
    std::array<Player,MaxMembers> players{};
    std::array<Listing,MaxRooms> list{};
};
struct ClientState { View view{}; std::uint16_t proxyPort{}; Link link{}; bool pending{}; };
// Little-endian, explicit padding. Neither pointers nor variable ABI types
// cross the network or the DLL boundary.
static_assert(std::endian::native==std::endian::little);
static_assert(sizeof(Request)==120 && sizeof(Listing)==56 && sizeof(Player)==32);
static_assert(offsetof(View,players)==112 && std::is_trivially_copyable_v<View>);
static_assert(offsetof(View,players)+MaxMembers*sizeof(Player)<=ControlLimit);
static_assert(offsetof(View,players)+MaxRooms*sizeof(Listing)<=ControlLimit);
template<class T> Bytes AsBytes(const T& v) {
    static_assert(std::is_trivially_copyable_v<T>);
    return {reinterpret_cast<const Byte*>(&v),sizeof(v)};
}
// The v3 wire prefix has 29 grades, count, capacity and five spare
// bytes. Keep the first 29 slots and both counts exactly in place. A
// supporting peer gets the extra grade in byte 47, previously zero.
constexpr unsigned WireCount=offsetof(View,grades)+TrapgateIndex;
static_assert(WireCount==45 && offsetof(View,classicMaps)==52);
inline std::size_t Encode(const View& v,std::array<Byte,ControlLimit>& out) {
    constexpr auto fixed=offsetof(View,players);
    std::memcpy(out.data(),&v,fixed);
    out[WireCount]=v.count;
    out[WireCount+1]=v.capacity;
    out[WireCount+2]=v.grades[TrapgateIndex];
    const bool inside=v.current.id!=0;
    if (v.count>(inside?MaxMembers:MaxRooms)) return 0;
    const auto n=(inside?sizeof(Player):sizeof(Listing))*v.count;
    if (inside) std::memcpy(out.data()+fixed,v.players.data(),n);
    else std::memcpy(out.data()+fixed,v.list.data(),n);
    return fixed+n;
}
inline bool Decode(Bytes raw,View& out) {
    constexpr auto fixed=offsetof(View,players);
    if (raw.size()<fixed || raw.size()>ControlLimit) return false;
    View v;
    std::memcpy(&v,raw.data(),fixed);
    v.grades[TrapgateIndex]=raw[WireCount+2];
    v.count=raw[WireCount];
    v.capacity=raw[WireCount+1];
    if (v.type!=Type::View || v.version!=Version || v.result>=Result::Count ||
        !v.self || !v.sequence || !v.capacity || v.capacity>MaxRooms) return false;
    if (v.classicMaps>>v.grades.size()) return false;
    for (unsigned i=0;i<v.grades.size();++i)
        if (v.grades[i]>7 || (v.grades[i] && v.grades[i]<FixedGrade(i)) ||
            (Available(v.classicMaps,i) && (!csol::scenario::FindClassicMap(Maps[i].ticket) ||
                (!v.grades[i] && !FixedGrade(i) && i!=TrapgateIndex)))) return false;
    const auto good=[&](const Listing& r) {
        return r.id && r.leader && r.number && r.number<=v.capacity &&
            r.count && r.count<=r.limit && r.limit<=MaxMembers &&
            r.locked<=1 && ValidSelection(v.grades,v.classicMaps,r.map,r.grade,r.classic) &&
            r.phase>=Phase::Waiting && r.phase<=Phase::Playing && Valid(r.title);
    };
    if (v.current.id) {
        if (!good(v.current) || v.current.count!=v.count || raw.size()!=fixed+v.count*sizeof(Player)) return false;
        std::memcpy(v.players.data(),raw.data()+fixed,raw.size()-fixed);
        bool leader=false,self=false;
        for (unsigned i=0;i<v.count;++i) {
            const auto& p=v.players[i];
            if (!p.id || !Valid(p.name) || p.ready>1) return false;
            for (unsigned j=0;j<i;++j) if (v.players[j].id==p.id) return false;
            leader|=p.id==v.current.leader;
            self|=p.id==v.self;
        }
        if (!leader || !self) return false;
    } else {
        if (v.count>v.capacity || raw.size()!=fixed+v.count*sizeof(Listing)) return false;
        std::memcpy(v.list.data(),raw.data()+fixed,raw.size()-fixed);
        for (unsigned i=0;i<v.count;++i) if (!good(v.list[i])) return false;
    }
    out=v;
    return true;
}
struct Payload { Type type{Type::Payload}; Byte index{}; std::uint16_t total{}; Id room{},datagram{}; };
constexpr unsigned Fragment=WireLimit-sizeof(Payload),PacketLimit=8192;
static_assert(sizeof(Payload)==12 && (PacketLimit+Fragment-1)/Fragment<=8);
class Tunnel {
    struct Partial {
        Id number{};
        unsigned size{},mask{};
        std::array<Byte,PacketLimit> buffer;
    };
    std::array<Partial,4> frames_{};
    Id next_{};
public:
    template<class F> void Send(Id room,Bytes bytes,F emit) {
        if (!room || bytes.empty() || bytes.size()>PacketLimit) return;
        if (++next_==0) ++next_;
        std::array<Byte,WireLimit> buffer;
        for (unsigned i=0;i*Fragment<bytes.size();++i) {
            Payload p{Type::Payload,Byte(i),std::uint16_t(bytes.size()),room,next_};
            auto n=(std::min)(bytes.size()-i*Fragment,std::size_t(Fragment));
            std::memcpy(buffer.data(),&p,sizeof(p));
            std::memcpy(buffer.data()+sizeof(p),bytes.data()+i*Fragment,n);
            emit(Bytes{buffer.data(),n+sizeof(p)});
        }
    }
    template<class F> void Receive(Id room,Bytes raw,F deliver) {
        if (!room || raw.size()<=sizeof(Payload) || raw.size()>WireLimit) return;
        Payload p;
        std::memcpy(&p,raw.data(),sizeof(p));
        const unsigned offset=p.index*Fragment;
        if (p.type!=Type::Payload || p.room!=room || !p.datagram || !p.total ||
            p.total>PacketLimit || offset>=p.total ||
            raw.size()-sizeof(p)!=(std::min)(Fragment,p.total-offset)) return;
        auto data=raw.subspan(sizeof(p));
        if (p.total<=Fragment) { deliver(data); return; }
        auto& f=frames_[p.datagram%frames_.size()];
        if (f.number!=p.datagram) { f.number=p.datagram;f.size=p.total;f.mask=0; }
        if (f.size!=p.total || (f.mask&(1u<<p.index))) return;
        std::memcpy(f.buffer.data()+offset,data.data(),data.size());
        f.mask|=1u<<p.index;
        if (f.mask==((1u<<((p.total+Fragment-1)/Fragment))-1))
            deliver(Bytes{f.buffer.data(),f.size});
    }
};
}
