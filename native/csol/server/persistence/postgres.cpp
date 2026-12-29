// SPDX-License-Identifier: GPL-3.0-or-later
#include "store.hpp"
#include "runtime_config.hpp"
#include "scenario_fields.hpp"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <libpq-fe.h>
#include <array>
#include <charconv>
#include <thread>

namespace csol::persistence {
namespace {
using Clock=std::chrono::steady_clock;
constexpr char Query[]="SELECT outcome,coins,item_count,revision,replayed FROM goldcraft_inventory.apply($1::uuid,$2::uuid,$3::bigint,$4::smallint,$5::text,$6::bigint,$7::uuid)";
constexpr char CoinQuery[]="SELECT outcome,coins,item_count,revision,replayed FROM goldcraft_inventory.scenario_apply($1::uuid,$2::uuid,$3::bigint,$4::smallint,$5::text,$6::bigint,$7::uuid)";
// The migration is operator-owned. Probe a catalog entry without table
// privileges or attempting a mutation on an older, still playable ledger.
constexpr char DebitCapability[] =
    "SELECT to_regclass('goldcraft_inventory.one_coin_refund_per_debit') IS NOT NULL";
class Postgres final:public Store {
public:
    explicit Postgres(PgOptions options):options_(std::move(options)){}
    ~Postgres()override{Disconnect();}
    std::optional<Outcome> Check(std::stop_token stop) override {
        if (!Connect(stop)) return Outcome::Unavailable;
        return Prepare(stop);
    }
    bool SupportsCoinDebit() const override { return prepared_ && coinDebit_; }
    Reply Execute(const Request& request,std::stop_token stop)override{
        if(!request.Valid()||request.ledger!=options_.ledger)return{Outcome::Invalid};
        if(!Connect(stop))return{Outcome::Unavailable};
        if(!prepared_){
            const auto ready=Prepare(stop);
            // No operation was sent. Keep the durable event pending. Check()
            // classifies a persistent schema error on the next worker probe.
            if(ready!=Outcome::Applied)return{ready==Outcome::Invalid?Outcome::Unavailable:ready};
        }
        // A restored older database must not reject and consume a pending
        // debit/refund or a previously accepted >1000 enhanced box.
        if (!coinDebit_ && (request.operation == Operation::DebitCoins ||
            request.operation == Operation::RefundCoinDebit ||
            (request.operation == Operation::CreditCoins && request.amount > 1000 &&
                (!request.asset.empty() || !options_.localPort.empty()))))
            return {Outcome::Unavailable};
        const std::array values{request.ledger.Text(),request.event.Text(),std::to_string(request.account),
            std::to_string(unsigned(request.operation)),request.asset,std::to_string(request.amount),request.reference.Text()};
        std::array<const char*,7> parameters{};for(std::size_t i=0;i<values.size();++i)parameters[i]=values[i].c_str();
        if(!request.reference.Valid())parameters[6]=nullptr;
        return QueryStore(options_.localPort.empty()?Query:CoinQuery,7,parameters.data(),nullptr,stop);
    }
private:
    Outcome Prepare(std::stop_token stop){
        prepared_ = coinDebit_ = false;
        if (!options_.localPort.empty()) {
            const auto id=options_.ledger.Text();
            const char* values[]{id.c_str(),ScenarioFields,"true"};
            bool verified{};
            const auto result=QueryStore(VerifyFields,3,values,&verified,stop).outcome;
            if (result!=Outcome::Applied) return result;
            if (!verified) return Outcome::WrongLedger;
        }
        const auto capability=QueryStore(DebitCapability,0,nullptr,&coinDebit_,stop).outcome;
        if (capability!=Outcome::Applied) return capability;
        prepared_=true;
        return Outcome::Applied;
    }
    Reply QueryStore(const char* sql,int count,const char* const* parameters,bool* check,std::stop_token stop) {
        if(!PQsendQueryParams(connection_,sql,count,nullptr,parameters,nullptr,nullptr,0)){Disconnect();return{Outcome::Unavailable,0,0,0,false,true};}
        const auto deadline=Clock::now()+options_.queryTimeout;Reply response{Outcome::Unavailable};
        bool valid=false,error=false;unsigned results=0;
        while(!stop.stop_requested()&&Clock::now()<deadline){
            const int flushing=PQflush(connection_);if(flushing<0||!PQconsumeInput(connection_))break;
            if(PQisBusy(connection_)||flushing){Pause();continue;}
            PGresult* result=PQgetResult(connection_);
            if(!result){
                if(results==1&&(valid||error))return response;
                Disconnect();return{Outcome::Unavailable,0,0,0,false,true};
            }
            ++results;
            if(PQresultStatus(result)==PGRES_TUPLES_OK){
                if(check){
                    if(PQntuples(result)==1 && PQnfields(result)==1 && !PQgetisnull(result,0,0)){
                        const std::string_view match=PQgetvalue(result,0,0);
                        valid=match=="t" || match=="f";
                        *check=match=="t";
                        response.outcome=Outcome::Applied;
                    }
                } else valid=Parse(result,response);
                if(!valid){error=true;response.outcome=Outcome::Invalid;}
            }
            else{
                // Raw PQerrorMessage/result text may contain host, user or
                // credentials. Neither logs nor replies expose those strings.
                const char* state=PQresultErrorField(result,PG_DIAG_SQLSTATE);
                error=true;
                if(state&&(std::string_view(state)=="42883"||std::string_view(state)=="42501"||
                    (check&&std::string_view(state)=="GC001")))response.outcome=Outcome::Invalid;
            }
            PQclear(result);
        }
        Disconnect();return{Outcome::Unavailable,0,0,0,false,true};
    }
    static void Pause(){std::this_thread::sleep_for(std::chrono::milliseconds(10));}
    static void IgnoreNotice(void*,const char*){}
    void Disconnect(){if(connection_)PQfinish(connection_);connection_=nullptr;prepared_=false;}
    bool Connect(std::stop_token stop){
        if(connection_&&PQstatus(connection_)==CONNECTION_OK)return true;Disconnect();
        IN6_ADDR address{};
        if(!ValidAsset(options_.service)||!options_.ledger.Valid()||options_.connectTimeout.count()<100||
            options_.queryTimeout.count()<100||PQlibVersion()<180000||
            (InetPtonA(AF_INET,options_.hostAddress.c_str(),&address)!=1&&InetPtonA(AF_INET6,options_.hostAddress.c_str(),&address)!=1))return false;
        // Service values cannot expand into a conninfo string. The private
        // service/passfile supplies hostaddr (avoids blocking DNS), dbname,
        // role and TLS policy; no service override comes from a client/cvar.
        const char* keys[]{"service","hostaddr","application_name","options",nullptr};
        const char* values[]{options_.service.c_str(),options_.hostAddress.c_str(),"GoldCraftInventory","-c statement_timeout=3500 -c lock_timeout=1500 -c search_path=pg_catalog",nullptr};
        if(options_.localPort.empty()){
            connection_=PQconnectStartParams(keys,values,0);
        }else{
            // A local account is never redirected by host lookup or a default
            // profile. Do not mutate the process environment used by plugins.
            const char* localKeys[]{"host","hostaddr","port","dbname","user","passfile",
                "sslmode","gssencmode","require_auth","application_name","options",nullptr};
            const char* localValues[]{"127.0.0.1","127.0.0.1",options_.localPort.c_str(),
                CoinDatabase,CoinUser,options_.localPassfile.c_str(),"disable","disable",
                "scram-sha-256",values[2],values[3],nullptr};
            connection_=PQconnectStartParams(localKeys,localValues,0);
        }
        if(!connection_)return false;
        PQsetNoticeProcessor(connection_,IgnoreNotice,nullptr);
        const auto deadline=Clock::now()+options_.connectTimeout;
        while(!stop.stop_requested()&&Clock::now()<deadline){
            const auto state=PQconnectPoll(connection_);
            if(state==PGRES_POLLING_OK){
                if(PQserverVersion(connection_)<180000||PQsetnonblocking(connection_,1)!=0){Disconnect();return false;}
                return true;
            }
            if(state==PGRES_POLLING_FAILED)break;Pause();
        }Disconnect();return false;
    }
    static bool Number(PGresult* result,int column,std::int64_t& value){
        if(PQgetisnull(result,0,column))return false;const char* text=PQgetvalue(result,0,column);
        const auto end=text+PQgetlength(result,0,column);const auto parsed=std::from_chars(text,end,value);
        return parsed.ec==std::errc{}&&parsed.ptr==end&&value>=0;
    }
    static bool Parse(PGresult* result,Reply& reply){
        if(PQntuples(result)!=1||PQnfields(result)!=5||PQgetisnull(result,0,0)||PQgetisnull(result,0,4))return false;
        const std::string_view outcome=PQgetvalue(result,0,0),replayed=PQgetvalue(result,0,4);
        if(outcome=="applied")reply.outcome=Outcome::Applied;
        else if(outcome=="insufficient")reply.outcome=Outcome::Insufficient;
        else if(outcome=="conflict")reply.outcome=Outcome::Conflict;
        else if(outcome=="invalid")reply.outcome=Outcome::Invalid;
        else if(outcome=="wrong_ledger")reply.outcome=Outcome::WrongLedger;
        else return false;
        if(replayed!="t"&&replayed!="f")return false;reply.replayed=replayed=="t";
        return Number(result,1,reply.coins)&&Number(result,2,reply.itemCount)&&Number(result,3,reply.revision)&&
            reply.coins<=MaximumBalance&&reply.itemCount<=MaximumBalance;
    }
    PgOptions options_;PGconn* connection_{};bool prepared_{}, coinDebit_{};
};
}
std::unique_ptr<Store> MakePostgresStore(PgOptions options){return std::make_unique<Postgres>(std::move(options));}
}
