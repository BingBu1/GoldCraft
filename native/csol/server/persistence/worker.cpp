// SPDX-License-Identifier: GPL-3.0-or-later
#include "worker.hpp"
#include <algorithm>

namespace csol::persistence {
Worker::Worker(std::filesystem::path outbox,EventId ledger,std::unique_ptr<Store> store):
    ledger_(ledger),journal_(std::move(outbox),ledger),store_(std::move(store)),thread_([this](std::stop_token stop){Run(stop);}){}
Worker::~Worker(){RequestStop();if(thread_.joinable())thread_.join();}
void Worker::RequestStop(){thread_.request_stop();wake_.notify_all();}
Submission Worker::Submit(Request request){
    if(!request.Valid()||request.ledger!=ledger_||request.owner.account!=request.account||
        !request.owner.slot||request.owner.slot>32||request.owner.userid<=0||!request.owner.connection)return Submission::Invalid;
    if(thread_.get_stop_token().stop_requested())return Submission::Stopped;
    if(state_!=WorkerState::Ready)return Submission::NotReady;
    const auto last=lastOutcome_.load();
    if(last==Outcome::WrongLedger || last==Outcome::Invalid)return Submission::NotReady;
    std::unique_lock lock(mutex_,std::try_to_lock);if(!lock.owns_lock()||requests_.size()>=QueueLimit)return Submission::Busy;
    if(thread_.get_stop_token().stop_requested())return Submission::Stopped;
    try{requests_.push_back(std::move(request));}catch(...){return Submission::Busy;}
    wake_.notify_all();return Submission::Queued;
}
std::optional<Notice> Worker::Poll(){
    std::unique_lock lock(mutex_,std::try_to_lock);if(!lock.owns_lock()||notices_.empty())return{};
    Notice notice=std::move(notices_.front());notices_.pop_front();wake_.notify_all();return notice;
}
bool Worker::Acknowledge(const EventId& event){
    if(!event.Valid())return false;std::unique_lock lock(mutex_,std::try_to_lock);
    if(!lock.owns_lock()||thread_.get_stop_token().stop_requested()||acknowledgements_.size()>=QueueLimit)return false;
    try{acknowledgements_.push_back(event);}catch(...){return false;}
    wake_.notify_all();return true;
}
void Worker::Publish(Notice notice,std::stop_token stop){
    std::unique_lock lock(mutex_);
    if(!wake_.wait(lock,stop,[&]{return notices_.size()<QueueLimit;}))return;
    notices_.push_back(std::move(notice));
}
void Worker::RetireAcknowledged(const std::deque<EventId>& acknowledged){
    for(const auto& id:acknowledged){
        const auto it=pending_.find(id);
        if(it!=pending_.end()&&it->second.finished&&journal_.Erase(id))pending_.erase(it);
    }
}
// The gameplay owner can finish a debit while another request is blocked.
// Drain accepted acknowledgements on the worker even when stop wins the
// wakeup. Leave every unacknowledged debit in the journal for reconciliation.
// Persist queued rewards without waiting for a DB or another game frame.
void Worker::FinishQueuedWork(){
    std::deque<Request> remaining;
    std::deque<EventId> acknowledged;
    {
        std::unique_lock lock(mutex_);
        remaining.swap(requests_);
        acknowledged.swap(acknowledgements_);
    }
    RetireAcknowledged(acknowledged);
    for(const auto& request:remaining){
        if(!request.Reward() || pending_.contains(request.event))continue;
        if(pending_.size()>=PendingLimit || !journal_.Put(request)){
            state_=WorkerState::StorageFailed;
            continue;
        }
        pending_.emplace(request.event,Work{request});
    }
}
void Worker::Run(std::stop_token stop){
    struct Finish {std::atomic<WorkerState>& state;~Finish(){if(state!=WorkerState::StorageFailed)state=WorkerState::Stopped;}}finish{state_};
    try{
        std::vector<Request> recovered;
        if(!store_||!journal_.Open()||!journal_.Load(recovered)){state_=WorkerState::StorageFailed;return;}
        for(auto& request:recovered)pending_.emplace(request.event,Work{std::move(request),{},true});
        pendingCount_=pending_.size();
        // A known wrong ledger must never consume a box, including during
        // startup. A genuine outage can still spool to this ledger's outbox.
        bool retryCheck=false;
        auto nextAttempt=std::chrono::steady_clock::now();
        while(!stop.stop_requested()){
            std::deque<Request> incoming;std::deque<EventId> acknowledged;
            {std::unique_lock lock(mutex_);incoming.swap(requests_);acknowledged.swap(acknowledgements_);}
            RetireAcknowledged(acknowledged);
            for(auto& request:incoming){
                auto found=pending_.find(request.event);
                if(found!=pending_.end()){
                    if(!found->second.request.SameMutation(request)){
                        Publish({std::move(request),{Outcome::Conflict},NoticeKind::Finished},stop);
                    }else if(found->second.finished){
                        auto reply=found->second.reply;reply.replayed=true;
                        Publish({request,reply,NoticeKind::Finished,found->second.recovered,false},stop);
                    }continue;
                }
                if(pending_.size()>=PendingLimit||(request.operation!=Operation::Snapshot&&!journal_.Put(request))){
                    Publish({std::move(request),{Outcome::StorageFailure},NoticeKind::JournalFailed},stop);continue;
                }
                const auto id=request.event;auto [entry,inserted]=pending_.emplace(id,Work{std::move(request)});
                if(entry->second.request.operation!=Operation::Snapshot)Publish({entry->second.request,{},NoticeKind::Durable},stop);
            }
            pendingCount_=pending_.size();
            const bool requested=check_.exchange(false);
            if(requested || std::chrono::steady_clock::now()>=nextAttempt){
                bool outage=false;
                if(requested || retryCheck){
                    const auto probe=store_->Check(stop);
                    if(probe)lastOutcome_=*probe;
                    retryCheck=probe && *probe!=Outcome::Applied;
                    outage=retryCheck;
                    state_=WorkerState::Ready;
                }
                for(auto it=pending_.begin();it!=pending_.end()&&!stop.stop_requested()&&!outage;){
                    auto& work=it->second;if(work.finished){++it;continue;}
                    work.reply=store_->Execute(work.request,stop);
                    if(stop.stop_requested())break;
                    lastOutcome_=work.reply.outcome;
                    if(work.reply.outcome==Outcome::WrongLedger){
                        // A reconnect may have reached a replacement database.
                        // Keep the original durable mutation pending until the
                        // configured ledger is restored and rechecked.
                        retryCheck=true;outage=true;break;
                    }
                    if(work.reply.outcome==Outcome::Unavailable){
                        if(!work.failedNotice){Publish({work.request,work.reply,NoticeKind::Finished,work.recovered,false},stop);work.failedNotice=true;}
                        retryCheck=true;outage=true;break;
                    }
                    work.finished=true;
                    // A replay in the same worker can resolve a lost DB ACK.
                    // A process-recovered debit is never a gameplay permit.
                    const bool effect=work.request.operation==Operation::DebitItem&&work.reply.outcome==Outcome::Applied&&!work.recovered;
                    Publish({work.request,work.reply,NoticeKind::Finished,work.recovered,effect},stop);
                    if(work.request.operation==Operation::Snapshot||
                        (work.request.operation!=Operation::DebitItem&&work.reply.outcome==Outcome::Applied&&journal_.Erase(work.request.event)))it=pending_.erase(it);
                    else ++it;
                }
                pendingCount_=pending_.size();
                nextAttempt=std::chrono::steady_clock::now()+(outage?std::chrono::seconds(2):std::chrono::milliseconds(100));
            }
            std::unique_lock lock(mutex_);wake_.wait_until(lock,stop,nextAttempt,[&]{return !requests_.empty()||!acknowledgements_.empty()||check_.load();});
        }
        FinishQueuedWork();
        pendingCount_=pending_.size();
    }catch(...){state_=WorkerState::StorageFailed;}
}
}
