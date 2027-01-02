// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "protocol.hpp"
#include <utility>

namespace bing::rooms {
using Tick=std::uint64_t;
struct Member {
    Player player{};
    Id room{},last{},sequence{};
    Result result{};
    Tick nextJoin{};
    unsigned failures{};
    bool classicChallenges{},trapgate{};
    Byte lastMap{},lastGrade{};
};
struct Room {
    Listing info{};
    Password password{};
    std::array<Member*,MaxMembers> people{};
    Tick since{};
    bool Active() const {return info.phase>=Phase::Waiting && info.phase<=Phase::Playing;}
    bool Add(Member& m) {
        if (!Active() || m.room || info.count>=info.limit) return false;
        if (!info.count) info.leader=m.player.id;
        people[info.count++]=&m;
        m.room=info.id;
        m.lastMap=info.map;
        m.lastGrade=info.grade;
        m.player.ready=0;
        return true;
    }
    Member* Find(Id id) const {
        for (unsigned i=0;i<info.count;++i) if (people[i]->player.id==id) return people[i];
        return nullptr;
    }
    void Remove(Member& m) {
        auto end=people.begin()+info.count;
        auto found=std::find(people.begin(),end,&m);
        if (found==end) return;
        std::move(found+1,end,found);
        people[--info.count]=nullptr;
        m.room=0;
        m.player.ready=0;
        if (!info.count) {
            if (info.phase==Phase::Waiting) *this={};
            else { info.phase=Phase::Closing;password={}; }
        } else if (m.player.id==info.leader) {
            info.leader=people[0]->player.id;
            people[0]->player.ready=0;
        }
    }
    void End(Result reason) {
        while (info.count) {
            auto& member=*people[info.count-1];
            member.result=reason;
            Remove(member);
        }
    }
    bool CanStart() const {
        if (info.phase!=Phase::Waiting || !info.count) return false;
        for (unsigned i=0;i<info.count;++i) {
            const auto& p=people[i]->player;
            if (p.id!=info.leader && !p.ready) return false;
        }
        return true;
    }
};
class Lobby {
    Id nextRoom_{},nextPlayer_{};
    Grades grades_;
    MapMask classicMaps_;
    Byte capacity_;
    std::array<Room,MaxRooms> rooms_{};
    MapMask Installed(const Member& m) const {
        const auto installed=m.classicChallenges ? classicMaps_ : classicMaps_ & ~ChallengeMask;
        return m.trapgate ? installed : installed & ~(MapMask{1}<<TrapgateIndex);
    }
    bool Settings(const Member& m,const Request& q) const {
        return (m.trapgate || q.map!=TrapgateIndex) && q.limit>=1 && q.limit<=MaxMembers &&
            ValidSelection(grades_,Installed(m),q.map,q.grade,q.classic) &&
            Valid(q.title) && Valid(q.password,true);
    }
    Result Apply(Member& m,const Request& q,Tick now) {
        if (q.op==Op::Close || q.op==Op::Leave) {
            if (q.room && q.room!=m.room) return Result::Gone;
            Drop(m);
            return Result::Ok;
        }
        if (q.op==Op::Create || q.op==Op::Join) {
            if (m.room || !Valid(q.name)) return Result::Invalid;
            m.player.name=q.name;
        }
        if (q.op==Op::Create) {
            if (!Settings(m,q) || q.room) return Result::Invalid;
            for (unsigned i=0;i<capacity_;++i) {
                auto& r=rooms_[i];
                if (r.info.phase!=Phase::Empty) continue;
                do { ++nextRoom_; } while (!nextRoom_ || Find(nextRoom_));
                r.info={nextRoom_,m.player.id,q.title,Byte(i+1),q.map,q.grade,q.limit,0,
                        Byte(!Read(q.password).empty()),Phase::Waiting,q.classic};
                r.password=q.password;
                r.since=now;
                r.Add(m);
                return Result::Ok;
            }
            return Result::Full;
        }
        auto* room=Find(q.room);
        if (!room) return Result::Gone;
        auto& r=*room;
        auto& info=r.info;
        if (q.op==Op::Join) {
            if ((!m.trapgate && info.map==TrapgateIndex) ||
                (info.classic && !Available(Installed(m),info.map))) return Result::Gone;
            if (now<m.nextJoin) return Result::RateLimit;
            if (info.phase==Phase::Starting) return Result::Busy;
            if (!Valid(q.password,true)) return Result::Invalid;
            if (info.locked && r.password!=q.password) {
                m.nextJoin=now+(std::min)(++m.failures,6u)*1000;
                return Result::WrongPassword;
            }
            if (!r.Add(m)) return Result::Full;
            m.failures=0;
            r.since=now;
            return Result::Ok;
        }
        if (m.room!=info.id || r.Find(m.player.id)!=&m) return Result::Denied;
        const bool leader=info.leader==m.player.id;
        if (q.op==Op::Ready && !leader && q.ready<=1 && info.phase==Phase::Waiting) {
            m.player.ready=q.ready;
            r.since=now;
            return Result::Ok;
        }
        if (!leader) return Result::Denied;
        if (q.op==Op::Transfer || q.op==Op::Kick) {
            auto* target=r.Find(q.target);
            if (!target || target==&m) return Result::Invalid;
            if (q.op==Op::Kick) {
                target->result=Result::Kicked;
                r.Remove(*target);
            } else {
                info.leader=target->player.id;
                target->player.ready=0;
            }
            r.since=now;
            return Result::Ok;
        }
        if (info.phase!=Phase::Waiting) return Result::Busy;
        if (q.op==Op::Change) {
            if (!Settings(m,q) || q.limit<info.count || q.unlock>1 ||
                (q.unlock && !Read(q.password).empty())) return Result::Invalid;
            if (q.map==TrapgateIndex)
                for (unsigned i=0;i<info.count;++i)
                    if (!r.people[i]->trapgate) return Result::Invalid;
            if (q.classic && FixedGrade(q.map))
                for (unsigned i=0;i<info.count;++i)
                    if (!r.people[i]->classicChallenges) return Result::Invalid;
            info.map=q.map;
            info.title=q.title;
            info.grade=q.grade;
            info.classic=q.classic;
            info.limit=q.limit;
            if (q.unlock) {r.password={};info.locked=0;}
            else if (!Read(q.password).empty()) {r.password=q.password;info.locked=1;}
            for (unsigned i=0;i<info.count;++i) r.people[i]->player.ready=0;
            r.since=now;
            return Result::Ok;
        }
        if (q.op!=Op::Start) return Result::Invalid;
        if (!r.CanStart()) return Result::NotReady;
        info.phase=Phase::Starting;
        r.since=now;
        return Result::Ok;
    }
public:
    Lobby(Grades grades,Byte capacity,MapMask classicMaps=0):
        grades_(grades),classicMaps_(classicMaps),capacity_(std::clamp<Byte>(capacity,1,MaxRooms)){}
    std::span<Room> Rooms() { return {rooms_.data(),capacity_}; }
    Room* Find(Id id) {
        if (id) for (auto& r:Rooms()) if (r.info.id==id && r.Active()) return &r;
        return nullptr;
    }
    void Drop(Member& m) { if (auto* r=Find(m.room)) r->Remove(m); }
    bool Dispatch(Member& m,const Request& q,Tick now) {
        if (q.type!=Type::Request || q.version!=Version || q.op>Op::Change) return false;
        if (!m.player.id) {
            if (q.op!=Op::Poll || !Valid(q.name)) return false;
            if (!++nextPlayer_) ++nextPlayer_;
            m.player.id=nextPlayer_;
            m.player.name=q.name;
            m.classicChallenges=(q.capabilities & ClassicChallenges)!=0;
            m.trapgate=(q.capabilities & TrapgateCatalog)!=0;
        }
        if (q.op==Op::Poll) return true;
        if (!q.serial) return false;
        if (q.serial<=m.last) return true; // A retry must never repeat a mutation.
        if (q.serial!=m.last+1) return false;
        m.last=q.serial;
        m.result=Apply(m,q,now);
        return true;
    }
    View Snapshot(Member& m) {
        View v;
        v.reply=m.last;
        v.result=m.result;
        v.sequence=++m.sequence;
        v.self=m.player.id;
        v.grades=grades_;
        if (!m.trapgate) v.grades[TrapgateIndex]=0;
        v.classicMaps=Installed(m);
        v.capacity=capacity_;
        if (auto* r=Find(m.room)) {
            v.current=r->info;
            // A vote can change a running room after a legacy peer joined.
            // Its old lobby can only represent the installed source ticket.
            // Never rewrite the authoritative room or its in-game ballot.
            if (v.current.classic && !Available(v.classicMaps,v.current.map)) {
                const auto* active=csol::scenario::FindClassicMap(Maps[v.current.map].ticket);
                for (unsigned i=0;i<std::size(Maps);++i) {
                    if (!Available(v.classicMaps,i)) continue;
                    const auto* source=csol::scenario::FindClassicMap(Maps[i].ticket);
                    if (active && source && std::string_view(active->stem)==source->stem) {
                        v.current.map=Byte(i);
                        break;
                    }
                }
            }
            // Legacy members already relaying a match keep the last
            // representable selection across a vote to the new BSP. No
            // new joins or authoritative changes use that local view.
            if (!m.trapgate && v.current.map==TrapgateIndex) {
                v.current.map=m.lastMap;
                v.current.grade=m.lastGrade;
            } else {
                m.lastMap=v.current.map;
                m.lastGrade=v.current.grade;
            }
            v.count=r->info.count;
            for (unsigned i=0;i<v.count;++i) v.players[i]=r->people[i]->player;
        } else {
            for (auto& r:Rooms())
                if (r.Active() && (m.trapgate || r.info.map!=TrapgateIndex) &&
                    (!r.info.classic || Available(v.classicMaps,r.info.map)))
                    v.list[v.count++]=r.info;
        }
        return v;
    }
};
}
