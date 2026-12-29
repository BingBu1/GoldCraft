// SPDX-License-Identifier: GPL-3.0-or-later
// No database connection. Tests actual journal, identity and worker code;
// controlled Store boundary is not proof of PostgreSQL transaction behavior.
#include "types.hpp"
#include "journal.hpp"
#include "worker.hpp"
#include <atomic>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>
#include <thread>

using namespace csol::persistence;
using Clock=std::chrono::steady_clock;
unsigned checks{};
void Check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
EventId Id(unsigned value){EventId id;id.bytes[0]=std::uint8_t(value);id.bytes[1]=std::uint8_t(value>>8);return id;}
constexpr std::uint64_t Account=76561197960265729ULL;
Owner User(unsigned slot=1){return {Account,10,20,30,std::uint8_t(slot)};}
Request Mutation(unsigned id,Operation operation=Operation::CreditItem){
    Request request;request.ledger=Id(1000);request.event=Id(id);request.account=Account;
    request.operation=operation;request.asset="fixture_item";request.amount=1;request.owner=User();return request;
}
struct Memory {
    std::atomic<bool> online{true},lostReply{},entered{},hold{};
    std::atomic<unsigned> calls{};
    bool coinDebit{true};
    std::int64_t quantity{},coins{},revision{};
    std::map<std::string,std::pair<Request,Reply>> events;
};
class FakeStore final:public Store {
public:
    explicit FakeStore(std::shared_ptr<Memory> memory):memory_(std::move(memory)){}
    bool SupportsCoinDebit() const override {return memory_->coinDebit && memory_->online;}
    Reply Execute(const Request& request,std::stop_token stop)override{
        ++memory_->calls;memory_->entered=true;
        while(memory_->hold&&!stop.stop_requested())std::this_thread::sleep_for(std::chrono::milliseconds(1));
        if(!memory_->online||stop.stop_requested())return {Outcome::Unavailable};
        const auto found=memory_->events.find(request.event.Text());
        if(found!=memory_->events.end()){
            if(!request.SameMutation(found->second.first))return {Outcome::Conflict};
            auto replay=found->second.second;replay.replayed=true;return replay;
        }
        Reply reply{Outcome::Applied};
        if(request.operation==Operation::CreditCoins)memory_->coins+=request.amount;
        else if(request.operation==Operation::DebitCoins){
            if(memory_->coins<request.amount)reply.outcome=Outcome::Insufficient;
            else memory_->coins-=request.amount;
        }
        else if(request.operation==Operation::RefundCoinDebit){
            const auto source=memory_->events.find(request.reference.Text());
            if(source==memory_->events.end() || source->second.second.outcome!=Outcome::Applied ||
                !source->second.first.CoinRefund().SameMutation(request))reply.outcome=Outcome::Invalid;
            else memory_->coins+=request.amount;
        }
        else if(request.operation==Operation::CreditItem)memory_->quantity+=request.amount;
        else if(request.operation==Operation::DebitItem){
            if(memory_->quantity<request.amount)reply.outcome=Outcome::Insufficient;
            else memory_->quantity-=request.amount;
        }
        if(reply.outcome==Outcome::Applied)++memory_->revision;
        reply.coins=memory_->coins;reply.itemCount=memory_->quantity;reply.revision=memory_->revision;
        memory_->events.emplace(request.event.Text(),std::pair{request,reply});
        if(memory_->lostReply.exchange(false))return {Outcome::Unavailable,0,0,0,false,true};
        return reply;
    }
private:std::shared_ptr<Memory> memory_;
};
template<class Predicate>void Until(Predicate predicate,const char* label){
    const auto deadline=Clock::now()+std::chrono::seconds(6);
    while(!predicate()){if(Clock::now()>deadline)throw std::runtime_error(label);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
}
Notice Receive(Worker& worker,NoticeKind kind,Outcome outcome){
    std::optional<Notice> found;
    Until([&]{auto next=worker.Poll();if(next&&next->kind==kind&&(kind==NoticeKind::Durable||next->reply.outcome==outcome)){found=std::move(next);return true;}return false;},"expected worker receipt timed out");
    return std::move(*found);
}
void IdentitiesAndClaims(){
    Check(ValidSteamAccount(Account)&&!ValidSteamAccount(0)&&!ValidSteamAccount(1),"individual Steam account format");
    Check(!ValidSteamAccount((Account&~(15ULL<<52))|(2ULL<<52))&&!ValidSteamAccount(76561197960265728ULL),"nonindividual and zero account rejected");
    Identities identities;
    Check(!identities.Approve(1,30,10,Account,true,false,false),"LAN identity rejected");
    Check(!identities.Approve(1,30,10,Account,false,true,false),"bot identity rejected");
    Check(!identities.Approve(1,30,10,Account,false,false,true),"proxy identity rejected");
    Check(!identities.Approve(33,30,10,Account,false,false,false)&&!identities.Approve(1,0,10,Account,false,false,false),"invalid slot and userid rejected");
    Check(identities.Approve(1,30,10,Account,false,false,false)&&identities.Life(1,30,10,20),"trusted approved identity bound to life");
    Check(identities.Current(User()),"current owner matches all generations");
    auto debit=Mutation(1,Operation::DebitItem);Notice notice{debit,{Outcome::Applied},NoticeKind::Finished,false,true};EffectClaims claims;
    Check(claims.Claim(notice,identities)==ClaimResult::Granted&&claims.Claim(notice,identities)==ClaimResult::Duplicate,"one debit cannot revive twice");
    notice.request.event=Id(2);identities.Life(1,30,10,21);
    Check(claims.Claim(notice,identities)==ClaimResult::Stale,"old-life receipt cannot affect respawn");
    notice.request.event=Id(1);notice.effectEligible=false;
    Check(claims.Claim(notice,identities)==ClaimResult::Duplicate,"late used-item receipt cannot become a stale refund after respawn");
    notice.request.event=Id(2);notice.effectEligible=true;
    identities.Disconnect(1,30,9);Check(identities.Get(1).has_value(),"old disconnect cannot clear new connection");
    identities.Disconnect(1,30,10);Check(!identities.Get(1),"current disconnect retires identity");
    identities.Approve(1,31,11,Account,false,false,false);identities.Life(1,31,11,20);
    Check(claims.Claim(notice,identities)==ClaimResult::Stale,"same SteamID reconnect cannot accept old result");
    notice.request.owner=*identities.Get(1);notice.recovered=true;
    Check(claims.Claim(notice,identities)==ClaimResult::Invalid,"disk-recovered debit never starts a gameplay effect");
    notice.recovered=false;notice.reply.outcome=Outcome::Unavailable;
    Check(claims.Claim(notice,identities)==ClaimResult::Invalid,"DB unavailable never authorizes revival");
    const auto random=EventId::Generate();Check(random&&EventId::Parse(random->Text())==random,"server RNG event UUID roundtrip");
    for(auto text:{"", "00000000-0000-0000-0000-000000000000","1234","00000000-0000-0000-0000-00000000000Z"})Check(!EventId::Parse(text),"malformed event rejected");
    auto coins=Mutation(2,Operation::CreditCoins);Check(!coins.Valid(),"coins cannot carry item identifier");coins.asset.clear();Check(coins.Valid(),"coin pickup request");
    coins.amount=-1;Check(!coins.Valid(),"negative coin mutation rejected");
}
void JournalCases(const std::filesystem::path& root){
    const auto request=Mutation(3);const auto directory=root/"journal";
    {Journal first(directory,request.ledger);Check(first.Open(),"private journal created");
        Journal second(directory,request.ledger);Check(!second.Open(),"concurrent journal owner rejected");
        Check(first.Put(request)&&first.Put(request),"same event write is idempotent");
        auto conflict=request;conflict.amount=2;Check(!first.Put(conflict),"different payload cannot replace an event");
        std::vector<Request> loaded;Check(first.Load(loaded)&&loaded.size()==1&&loaded[0].SameMutation(request),"actual disk journal roundtrip");
    }
    {Journal recovered(directory,request.ledger);std::vector<Request> loaded;
        Check(recovered.Open()&&recovered.Load(loaded)&&loaded.size()==1,"journal survives worker lifecycle");
        Check(recovered.Erase(request.event)&&recovered.Erase(request.event),"ack removal idempotent");}
    {Journal wrong(directory,Id(1001));Check(wrong.Open(),"empty directory can use new isolated ledger");
        auto foreign=request;foreign.ledger=Id(1001);Check(wrong.Put(foreign),"foreign ledger fixture stored");}
    {Journal expected(directory,request.ledger);std::vector<Request> loaded;Check(expected.Open()&&!expected.Load(loaded),"foreign database outbox refuses replay");}
    const auto corrupted=root/"corrupt";std::filesystem::create_directory(corrupted);
    std::ofstream(corrupted/(Id(9).Text()+".pending"),std::ios::binary)<<"truncated";
    Journal journal(corrupted,request.ledger);std::vector<Request> loaded;Check(journal.Open()&&!journal.Load(loaded),"corrupt durable record fails closed instead of being discarded");
}
struct ProbedStore final : Store {
    std::atomic<bool> entered{}, holding{true};
    std::atomic<Outcome> ledger{Outcome::WrongLedger};
    std::atomic<unsigned> calls{};
    bool failConnection{};
    std::optional<Outcome> Check(std::stop_token stop) override {
        entered=true;
        while(holding && !stop.stop_requested())std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return ledger.load();
    }
    Reply Execute(const Request&,std::stop_token) override {
        if(++calls==1){
            if(failConnection){ledger=Outcome::Invalid;return {Outcome::Unavailable};}
            ledger=Outcome::WrongLedger;return {Outcome::WrongLedger};
        }
        return {Outcome::Applied};
    }
};
void LedgerCases(const std::filesystem::path& root){
    auto store=std::make_unique<ProbedStore>();
    auto* db=store.get();
    auto request=Mutation(11,Operation::CreditCoins);request.asset.clear();
    Worker worker(root/"gate",request.ledger,std::move(store));
    Until([&]{return db->entered.load();},"initial ledger probe");
    Check(worker.Submit(request)==Submission::NotReady,"wait for initial ledger check");
    db->holding=false;
    Until([&]{return worker.State()==WorkerState::Ready;},"initial check completed");
    Check(worker.Submit(request)==Submission::NotReady && !db->calls,"wrong ledger cannot consume a pickup");
    db->ledger=Outcome::Applied;worker.CheckNow();
    Until([&]{return worker.LastOutcome()==Outcome::Applied;},"correct ledger restored");
    Until([&]{return worker.Submit(request)==Submission::Queued;},"credit after restored ledger");
    Receive(worker,NoticeKind::Durable,Outcome::Applied);
    Until([&]{return worker.LastOutcome()==Outcome::WrongLedger;},"wrong ledger while executing");
    const auto pending=root/"gate"/(request.event.Text()+".pending");
    Check(std::filesystem::exists(pending) && worker.Pending()==1,"replacement database keeps the original outbox record");
    Check(worker.Submit(Mutation(12))==Submission::NotReady,"reject additional work on wrong ledger");
    db->ledger=Outcome::Applied;worker.CheckNow();
    auto reply=Receive(worker,NoticeKind::Finished,Outcome::Applied);
    Until([&]{return !worker.Pending();},"reconciled ledger is drained");
    Check(db->calls==2 && reply.request.SameMutation(request) && !std::filesystem::exists(pending),
        "recheck reconciles the original event exactly once");
}
void ReconnectCases(const std::filesystem::path& root){
    auto store=std::make_unique<ProbedStore>();
    auto* db=store.get();
    db->holding=false;db->ledger=Outcome::Applied;db->failConnection=true;
    auto request=Mutation(19,Operation::CreditCoins);request.asset.clear();
    Worker worker(root/"reconnect",request.ledger,std::move(store));
    Until([&]{return worker.Submit(request)==Submission::Queued;},"credit before disconnect");
    Receive(worker,NoticeKind::Durable,Outcome::Applied);
    Receive(worker,NoticeKind::Finished,Outcome::Unavailable);
    // No CheckNow: the retry itself must probe the replacement database first.
    Until([&]{return worker.LastOutcome()==Outcome::Invalid;},"schema check before automatic replay");
    const auto pending=root/"reconnect"/(request.event.Text()+".pending");
    Check(worker.Pending()==1 && db->calls==1 && std::filesystem::exists(pending),
        "incompatible replacement keeps the original credit pending");
    Check(worker.Submit(Mutation(20))==Submission::NotReady,"no new work on incompatible schema");
    db->ledger=Outcome::Applied;worker.CheckNow();
    auto reply=Receive(worker,NoticeKind::Finished,Outcome::Applied);
    Until([&]{return !worker.Pending();},"recovered ledger is drained");
    Check(db->calls==2 && reply.request.SameMutation(request) && !std::filesystem::exists(pending),
        "restored schema drains one original event");
}
void WorkerCases(const std::filesystem::path& root){
    const auto memory=std::make_shared<Memory>();memory->online=false;const auto request=Mutation(5);
    {Worker worker(root/"worker",request.ledger,std::make_unique<FakeStore>(memory));
        Until([&]{return worker.State()==WorkerState::Ready;},"worker journal startup");
        Check(worker.Submit(request)==Submission::Queued,"reward queued without DB access on caller");
        const auto durable=Receive(worker,NoticeKind::Durable,Outcome::Applied);
        Check(durable.request.SameMutation(request)&&std::filesystem::exists(root/"worker"/(request.event.Text()+".pending")),"pickup may be removed only after durable receipt");
        const auto outage=Receive(worker,NoticeKind::Finished,Outcome::Unavailable);Check(!outage.effectEligible,"outage provides no effect");
    }
    memory->online=true;
    {Worker worker(root/"worker",request.ledger,std::make_unique<FakeStore>(memory));
        const auto recovered=Receive(worker,NoticeKind::Finished,Outcome::Applied);
        Check(recovered.recovered&&recovered.reply.itemCount==1,"offline reward survives restart and credits once");
        auto debit=Mutation(6,Operation::DebitItem);memory->lostReply=true;
        Check(worker.Submit(debit)==Submission::Queued,"debit queued");Receive(worker,NoticeKind::Durable,Outcome::Applied);
        const auto uncertain=Receive(worker,NoticeKind::Finished,Outcome::Unavailable);Check(uncertain.reply.commitUnknown&&!uncertain.effectEligible,"lost DB reply grants no free effect");
        const auto committed=Receive(worker,NoticeKind::Finished,Outcome::Applied);
        Check(committed.reply.replayed&&committed.reply.itemCount==0&&committed.effectEligible,"retry resolves same committed debit without double spend");
        Check(worker.Submit(debit)==Submission::Queued,"duplicate debit request accepted for reconciliation");
        const auto duplicate=Receive(worker,NoticeKind::Finished,Outcome::Applied);Check(!duplicate.effectEligible,"already delivered result cannot authorize second effect");
        Check(worker.Submit(Mutation(7,Operation::DebitItem))==Submission::Queued,"distinct second debit queued");
        Receive(worker,NoticeKind::Durable,Outcome::Applied);
        const auto empty=Receive(worker,NoticeKind::Finished,Outcome::Insufficient);
        Check(empty.reply.itemCount==0&&!empty.effectEligible,"insufficient balance never authorizes gameplay");
        Check(worker.Acknowledge(empty.request.event),"insufficient attempt acknowledgement queued");
        // Do not acknowledge: simulate process ending before gameplay disposition.
    }
    {Worker worker(root/"worker",request.ledger,std::make_unique<FakeStore>(memory));
        const auto debit=Receive(worker,NoticeKind::Finished,Outcome::Applied);
        Check(debit.recovered&&!debit.effectEligible&&debit.reply.itemCount==0,"unacknowledged spent item is retained for reconciliation, not replayed in new life");
        Check(worker.Acknowledge(debit.request.event),"explicit disposition enqueued");
    }
    // Stop with an acknowledged effect queued behind a blocked store call.
    // The worker must release precisely the confirmed debit. No new effect
    // or refund can be inferred for the other debit on process recovery.
    const auto closing=std::make_shared<Memory>();closing->quantity=2;
    {
        Worker worker(root/"closing",request.ledger,std::make_unique<FakeStore>(closing));
        Until([&]{return worker.State()==WorkerState::Ready;},"closing worker startup");
        for(unsigned n:{11u,12u}){
            Until([&]{return worker.Submit(Mutation(n,Operation::DebitItem))==Submission::Queued;},"debit submission");
            const auto spent=Receive(worker,NoticeKind::Finished,Outcome::Applied);
            Check(spent.effectEligible&&spent.request.event==Id(n),"live debit reached the game before stop");
        }
        closing->entered=false;
        closing->hold=true;
        Until([&]{return worker.Submit(Mutation(13))==Submission::Queued;},"block store after two debits");
        Until([&]{return closing->entered.load();},"closing worker reached blocked store");
        Check(worker.Acknowledge(Id(11)),"one confirmed effect enqueued before stop");
        worker.RequestStop();
    }
    {
        Journal retained(root/"closing",request.ledger);
        std::vector<Request> restored;
        Check(retained.Open()&&retained.Load(restored),"reopen after acknowledged effect and immediate stop");
        Check(restored.size()==2&&restored[0].event!=restored[1].event&&
            (restored[0].event==Id(12)||restored[0].event==Id(13))&&
            (restored[1].event==Id(12)||restored[1].event==Id(13)),
            "shutdown retires acknowledged debit only and preserves unclear debit plus credit");
    }
    const auto blocked=std::make_shared<Memory>();blocked->hold=true;
    {Worker worker(root/"nonblocking",request.ledger,std::make_unique<FakeStore>(blocked));
        Until([&]{return worker.State()==WorkerState::Ready;},"second worker startup");
        worker.Submit(Mutation(8));Until([&]{return blocked->entered.load();},"worker entered database boundary");
        const auto before=Clock::now();Check(worker.Submit(Mutation(9))==Submission::Queued,"main thread can queue while worker blocked");
        auto notice=worker.Poll();Check(Clock::now()-before<std::chrono::milliseconds(100),"submit/poll never waits for database operation");
        // Request 9 is still behind a blocked database call. Shutting down
        // must persist its credit without executing anything on this thread.
        worker.RequestStop();
    }
    {
        Journal retained(root/"nonblocking",request.ledger);
        std::vector<Request> restored;
        Check(retained.Open()&&retained.Load(restored)&&restored.size()==2,"orderly shutdown retains in-flight and queued rewards");
        Check(restored[0].event!=restored[1].event&&
            (restored[0].event==Id(8)||restored[0].event==Id(9))&&
            (restored[1].event==Id(8)||restored[1].event==Id(9)),"shutdown retains original event identities");
    }
}
void CoinCases(const std::filesystem::path& root){
    const auto path=root/"coins";
    auto debit=Mutation(200,Operation::DebitCoins);debit.amount=40;
    Check(!debit.Valid(),"coin debit rejects an item");
    debit.asset.clear();debit.event=*EventId::Generate();
    Check(debit.Valid()&&debit.Debit()&&!debit.Reward(),"coin debit shares gameplay disposition contract");
    const auto refund=debit.CoinRefund();
    Check(refund.Valid()&&!refund.Debit()&&!refund.Reward()&&refund.operation==Operation::RefundCoinDebit&&
        refund.event!=debit.event&&refund.reference==debit.event&&refund.SameMutation(debit.CoinRefund())&&
        refund.owner==debit.owner&&refund.event.bytes[6]>>4==8,"stable refund id and original identity");
    auto bad=debit;bad.reference=refund.event;
    Check(!bad.Valid()&&!bad.CoinRefund().Valid(),"debit cannot reference another event");
    bad=refund;bad.asset="csol_item_260";Check(!bad.Valid(),"refund rejects an item");
    bad=refund;bad.reference={};Check(!bad.Valid(),"refund requires the original debit");
    bad=refund;bad.reference=refund.event;Check(!bad.Valid(),"no self compensation");
    bad=debit;bad.amount=0;Check(!bad.Valid(),"price must be positive");
    bad=debit;bad.amount=MaximumBalance+1;Check(!bad.Valid(),"out of range price");
    {
        Journal journal(root/"pair",debit.ledger);
        std::vector<Request> records;
        Check(journal.Open()&&journal.Put(debit)&&journal.Put(refund)&&journal.Load(records)&&records.size()==2,
            "both operations survive the original on-disk format");
        for(const auto& stored:records)Check(stored.owner==Owner{}&&
            stored.SameMutation(stored.Debit()?debit:refund),"journal persists no gameplay identity");
    }
    const auto memory=std::make_shared<Memory>();memory->coins=100;memory->coinDebit=false;
    {
        Worker legacy(path,debit.ledger,std::make_unique<FakeStore>(memory));
        Until([&]{return legacy.State()==WorkerState::Ready;},"legacy check");
        Check(!legacy.SupportsCoinDebit()&&legacy.Submit(debit)==Submission::NotReady&&!memory->calls,
            "non-migrated store never receives coin debits");
    }
    memory->coinDebit=true;
    {
        Worker worker(path,debit.ledger,std::make_unique<FakeStore>(memory));
        Until([&]{return worker.State()==WorkerState::Ready;},"coin wallet startup");
        bad=debit;bad.owner.life=0;Check(worker.Submit(bad)==Submission::NotReady,"life required");
        bad=debit;bad.ledger=Id(66);Check(worker.Submit(bad)==Submission::Invalid,"wrong ledger rejected");
        Until([&]{return worker.Submit(debit)==Submission::Queued;},"first coin debit");
        const auto spent=Receive(worker,NoticeKind::Finished,Outcome::Applied);
        Check(spent.effectEligible&&!spent.reply.replayed&&spent.reply.coins==60,"one fresh gameplay permit");
        Identities ids;EffectClaims claims;
        Check(ids.Approve(1,30,10,Account,false,false,false)&&ids.Life(1,30,10,20),"verified buyer");
        ids.Disconnect(1,30,10);
        Check(claims.Claim(spent,ids)==ClaimResult::Stale,"disconnected buyer never receives order");
        Until([&]{return worker.RefundCoinDebit(debit.event);},"compensate stale order");
        const auto paid=Receive(worker,NoticeKind::Finished,Outcome::Applied);
        Check(!paid.effectEligible&&paid.request.SameMutation(refund)&&paid.reply.coins==100,
            "refund restores the exact price and carries no permit");
        Until([&]{return worker.Submit(debit)==Submission::Queued;},"duplicate while awaiting refund ack");
        const auto duplicate=Receive(worker,NoticeKind::Finished,Outcome::Applied);
        Check(!duplicate.effectEligible&&duplicate.request.SameMutation(refund)&&duplicate.reply.replayed,
            "a refund receipt cannot be reclassified as a second debit");
        // Lose the final acknowledgement. The original debit stays durable.
    }
    {
        Worker worker(path,debit.ledger,std::make_unique<FakeStore>(memory));
        const auto original=Receive(worker,NoticeKind::Finished,Outcome::Applied);
        Check(original.recovered&&!original.effectEligible&&original.reply.replayed&&
            original.request.owner==Owner{}&&original.request.SameMutation(debit),"unclaimed order survives restart");
        Until([&]{return worker.RefundCoinDebit(original.request.event);},"reconcile after restart");
        const auto replay=Receive(worker,NoticeKind::Finished,Outcome::Applied);
        Check(replay.recovered&&!replay.effectEligible&&replay.reply.replayed&&replay.reply.coins==100&&
            replay.request.SameMutation(refund),"restart reuses one compensation key");
        Until([&]{return worker.Acknowledge(debit.event);},"acknowledge recovered debit");
        Until([&]{return !worker.Pending();},"refund retired");
        Check(memory->coins==100&&memory->events.size()==2,"two events and zero net spend");
        auto unknown=debit;unknown.event=*EventId::Generate();memory->lostReply=true;
        Until([&]{return worker.Submit(unknown)==Submission::Queued;},"transaction with lost reply");
        const auto failed=Receive(worker,NoticeKind::Finished,Outcome::Unavailable);
        Check(failed.reply.commitUnknown&&!failed.effectEligible,"failed purchase releases the game lock");
        const auto event=path/(unknown.event.Text()+".pending");
        Check(std::filesystem::exists(event),"unknown commit held for replay");
        worker.CheckNow();
        const auto recovered=Receive(worker,NoticeKind::Finished,Outcome::Applied);
        Check(recovered.reply.replayed&&!recovered.effectEligible&&!recovered.recovered,
            "lost reply cannot subsequently grant the failed order");
        memory->lostReply=true;
        Until([&]{return worker.RefundCoinDebit(unknown.event);},"refund after lost debit reply");
        const auto suspense=Receive(worker,NoticeKind::Finished,Outcome::Unavailable);
        Check(suspense.request.SameMutation(unknown.CoinRefund())&&suspense.reply.commitUnknown&&
            std::filesystem::exists(event),"lost refund reply retains debit journal");
        worker.CheckNow();
        const auto settled=Receive(worker,NoticeKind::Finished,Outcome::Applied);
        Check(settled.reply.replayed&&settled.request.SameMutation(unknown.CoinRefund())&&
            settled.reply.coins==100,"lost refund reply resolves exactly once");
        Until([&]{return worker.Acknowledge(unknown.event);},"acknowledge compensated lost response");
        Until([&]{return !worker.Pending();},"lost response retired");
        Check(memory->coins==100&&memory->events.size()==4&&!std::filesystem::exists(event),
            "no double refund after loss in both directions");
        auto expensive=debit;expensive.event=*EventId::Generate();expensive.amount=101;
        Until([&]{return worker.Submit(expensive)==Submission::Queued;},"overdraft submitted");
        const auto denied=Receive(worker,NoticeKind::Finished,Outcome::Insufficient);
        Check(!denied.effectEligible&&denied.reply.coins==100,"insufficient purchase has no permit or debit");
        Until([&]{return worker.Acknowledge(expensive.event);},"acknowledge insufficient");
        Until([&]{return !worker.Pending();},"insufficient retired");
        auto offline=debit;offline.event=*EventId::Generate();memory->online=false;
        Until([&]{return worker.Submit(offline)==Submission::Queued;},"lost connection before execution");
        const auto unsent=Receive(worker,NoticeKind::Finished,Outcome::Unavailable);
        Check(!unsent.reply.commitUnknown&&!unsent.effectEligible,"known unexecuted order fails closed");
        Check(worker.SupportsEnhancedPickup()&&!worker.SupportsCoinDebit(),
            "outage blocks spending but preserves the verified enhanced pickup limit");
        Until([&]{return !worker.Pending();},"unexecuted order retired");
        Check(memory->coins==100&&memory->events.size()==5,"unexecuted order never charged");
    }
    memory->online=true;
    {
        Worker worker(path,debit.ledger,std::make_unique<FakeStore>(memory));
        Identities ids;EffectClaims claims;
        Check(ids.Approve(1,30,10,Account,false,false,false)&&ids.Life(1,30,10,20),"approved rebuyer");
        auto order=debit;order.event=*EventId::Generate();
        for(const bool first:{true,false}){
            Until([&]{return worker.Submit(order)==Submission::Queued;},"replayed delivered charge");
            const auto notice=Receive(worker,NoticeKind::Finished,Outcome::Applied);
            Check(notice.reply.coins==60&&notice.effectEligible==first&&notice.reply.replayed!=first,
                "replayed delivered charge cannot create a second gameplay permit");
            Check(claims.Claim(notice,ids)==(first?ClaimResult::Granted:ClaimResult::Duplicate),
                "previously claimed charge identified across acknowledgement");
            Until([&]{return worker.Acknowledge(order.event);},"retire delivered order");
            Until([&]{return !worker.Pending();},"delivered order leaves no durable replay");
        }
        Check(memory->coins==60&&memory->events.size()==6,"delivery replay cannot undo a grant");
    }
}
int wmain(int argc,wchar_t** argv){
    try{if(argc!=2)throw std::runtime_error("Provide a NEW workspace test-output directory");
        const auto root=std::filesystem::absolute(argv[1]);if(std::filesystem::exists(root))throw std::runtime_error("Refuse existing output");
        std::filesystem::create_directories(root);IdentitiesAndClaims();JournalCases(root);LedgerCases(root);
        ReconnectCases(root);WorkerCases(root);CoinCases(root);
        std::cout<<"persistence controlled-boundary tests: "<<checks<<" passed\n";return 0;
    }catch(const std::exception& error){std::cerr<<"FAIL "<<checks<<": "<<error.what()<<'\n';return 1;}
}
