// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "journal.hpp"
#include "store.hpp"
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_map>

namespace csol::persistence {
enum class Submission {Queued,Busy,Invalid,NotReady,Stopped};
enum class WorkerState {Starting,Ready,StorageFailed,Stopped};
class Worker final {
public:
    Worker(std::filesystem::path outbox,EventId ledger,std::unique_ptr<Store>);
    ~Worker();
    Worker(const Worker&)=delete;
    Worker& operator=(const Worker&)=delete;
    Submission Submit(Request);
    std::optional<Notice> Poll();
    // After a confirmed debit the gameplay owner must first claim and apply
    // exactly once, or commit a RefundDebit referencing that debit. Ack only
    // after one of those dispositions. Pending debit records survive restart.
    bool Acknowledge(const EventId&);
    // Convert a concluded, applied debit to its idempotent compensation on
    // this worker. The original durable record stays until the refund is
    // confirmed and the gameplay owner acknowledges the debit's event ID.
    bool RefundCoinDebit(const EventId&);
    bool SupportsCoinDebit() const {
        const auto last=lastOutcome_.load();
        return coinDebit_.load() && last!=Outcome::WrongLedger &&
            last!=Outcome::Invalid && last!=Outcome::Unavailable;
    }
    // The last verified schema remains the authority for durable reward
    // amounts during a temporary outage. Spending still requires a live DB.
    bool SupportsEnhancedPickup() const { return coinDebit_.load(); }
    bool NeedsCoinDebitUpgrade() const {
        const auto last = lastOutcome_.load();
        return (last == Outcome::Applied || last == Outcome::Insufficient) && !coinDebit_.load();
    }
    WorkerState State()const{return state_.load();}
    void RequestStop();
    Outcome LastOutcome() const { return lastOutcome_.load(); }
    std::size_t Pending() const { return pendingCount_.load(); }
    void CheckNow() { check_.store(true); wake_.notify_all(); }
    // Destruction joins: only process shutdown may destroy the worker, never
    // a frame, map reload, disconnect, character change or respawn callback.
private:
    struct Work {Request request;Reply reply{};bool recovered{},finished{},failedNotice{},refunding{};};
    struct Disposition { EventId event; bool refund; };
    bool Resolve(Disposition);
    void ReleaseCoinWaiters(std::stop_token);
    void Run(std::stop_token);
    void RetireAcknowledged(const std::deque<Disposition>&);
    void FinishQueuedWork();
    void Publish(Notice,std::stop_token);
    static constexpr std::size_t QueueLimit=256,PendingLimit=10000;
    EventId ledger_;
    Journal journal_;
    std::unique_ptr<Store> store_;
    std::atomic<WorkerState> state_{WorkerState::Starting};
    std::atomic<Outcome> lastOutcome_{Outcome::Cancelled};
    std::atomic<std::size_t> pendingCount_{};
    std::atomic<bool> check_{true}, coinDebit_{};
    std::mutex mutex_;
    std::condition_variable_any wake_;
    std::deque<Request> requests_;
    std::deque<Disposition> acknowledgements_;
    std::deque<Notice> notices_;
    std::unordered_map<EventId,Work,EventHash> pending_;
    std::jthread thread_;
};
}
